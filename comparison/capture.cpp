// SPDX-License-Identifier: LGPL-2.1-or-later
// Short-lived libcamera client. The parent starts one process per profile.
// stdout contains exactly one RGB frame, all diagnostics go to stderr.
#include <libcamera/libcamera.h>
#include <libcamera/formats.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <sys/mman.h>
#include <vector>

using namespace libcamera;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<unsigned char>;

static void check(int result, const char *what)
{
    if (result < 0) {
        if (result == -EBUSY)
            throw std::runtime_error("Camera in use. Close other camera apps and try again.");
        throw std::runtime_error(std::string(what) + " (" + std::strerror(-result) + ")");
    }
}

// libcamera names its RGB formats by bit significance, not byte order.
static Bytes rgb(const unsigned char *src, size_t length, const StreamConfiguration &cfg)
{
    auto fmt = cfg.pixelFormat;
    bool reverse = fmt == formats::RGB888 || fmt == formats::ARGB8888 || fmt == formats::XRGB8888;
    unsigned step = fmt == formats::BGR888 || fmt == formats::RGB888 ? 3 : 4;
    unsigned w = cfg.size.width, h = cfg.size.height;
    if (cfg.stride < w * step || length < size_t(h - 1) * cfg.stride + w * step)
        throw std::runtime_error("Incomplete frame buffer.");
    Bytes out(size_t(w) * h * 3);
    for (unsigned y = 0; y < h; ++y) {
        auto *p = src + size_t(y) * cfg.stride;
        auto *q = out.data() + size_t(y) * w * 3;
        if (step == 3 && !reverse) {
            std::memcpy(q, p, w * 3);
            continue;
        }
        for (unsigned x = 0; x < w; ++x, p += step, q += 3) {
            q[0] = p[reverse ? 2 : 0];
            q[1] = p[1];
            q[2] = p[reverse ? 0 : 2];
        }
    }
    return out;
}

static Bytes copyFrame(FrameBuffer *buffer, const StreamConfiguration &cfg)
{
    if (buffer->planes().size() != 1)
        throw std::runtime_error("Unexpected frame format.");
    const auto &plane = buffer->planes()[0];
    const size_t length = size_t(plane.offset) + plane.length;
    void *base = mmap(nullptr, length, PROT_READ, MAP_SHARED, plane.fd.get(), 0);
    if (base == MAP_FAILED)
        throw std::runtime_error("Cannot read the camera buffer.");
    auto unmap = [length](void *p) { munmap(p, length); };
    std::unique_ptr<void, decltype(unmap)> mapping(base, unmap);
    return rgb(static_cast<unsigned char *>(base) + plane.offset, plane.length, cfg);
}

struct Completed {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Request *> queue;
    void push(Request *req) {
        std::lock_guard lock(mutex);
        queue.push_back(req);
        changed.notify_one();
    }
    Request *next(Clock::time_point deadline) {
        std::unique_lock lock(mutex);
        if (!changed.wait_until(lock, deadline, [&]{ return !queue.empty(); }))
            throw std::runtime_error("Timed out waiting for camera frames.");
        auto *req = queue.front();
        queue.pop_front();
        return req;
    }
};

static Bytes photograph(const std::shared_ptr<Camera> &camera, Size size)
{
    std::unique_ptr<CameraConfiguration> config;
    for (const auto &fmt : {formats::ABGR8888, formats::BGR888, formats::ARGB8888,
                            formats::RGB888, formats::XBGR8888, formats::XRGB8888}) {
        auto trial = camera->generateConfiguration({StreamRole::Viewfinder});
        if (!trial || trial->empty())
            continue;
        auto &stream = trial->at(0);
        stream.size = size;
        stream.pixelFormat = fmt;
        if (trial->validate() != CameraConfiguration::Invalid &&
            trial->at(0).size == size && trial->at(0).pixelFormat == fmt) {
            config = std::move(trial);
            break;
        }
    }
    if (!config)
        throw std::runtime_error("No compatible RGB format at " + size.toString() + ".");
    check(camera->configure(config.get()), "Could not configure the camera");
    const auto &cfg = config->at(0);
    std::cerr << camera->id() << " " << cfg.toString() << " stride " << cfg.stride << "\n";
    auto *stream = cfg.stream();
    FrameBufferAllocator allocator(camera);
    check(allocator.allocate(stream), "Could not allocate frame buffers");
    std::vector<std::unique_ptr<Request>> requests;
    for (const auto &buf : allocator.buffers(stream)) {
        auto req = camera->createRequest();
        if (!req)
            throw std::runtime_error("Could not create a capture request.");
        check(req->addBuffer(stream, buf.get()), "Could not attach a frame buffer");
        requests.push_back(std::move(req));
    }
    if (requests.empty())
        throw std::runtime_error("No frame buffers available.");
    Completed done;
    camera->requestCompleted.connect(&done, &Completed::push);
    struct Stop {
        Camera *cam;
        Completed *done;
        bool started = false;
        ~Stop() {
            if (started) cam->stop();
            cam->requestCompleted.disconnect(done);
        }
    } guard{camera.get(), &done};
    check(camera->start(), "Could not start the camera");
    guard.started = true;
    for (auto &req : requests)
        check(camera->queueRequest(req.get()), "Could not queue the first frames");
    const auto deadline = Clock::now() + 25s;
    Clock::time_point first;
    unsigned count = 0;
    while (Clock::now() < deadline) {
        auto *req = done.next(deadline);
        if (req->status() != Request::RequestComplete)
            throw std::runtime_error("The camera cancelled the capture.");
        auto *buffer = req->findBuffer(stream);
        if (buffer && buffer->metadata().status == FrameMetadata::FrameSuccess) {
            if (++count == 1) first = Clock::now();
            if (count >= 24 && Clock::now() - first >= 3500ms)
                return copyFrame(buffer, cfg);
        }
        req->reuse(Request::ReuseBuffers);
        check(camera->queueRequest(req), "Could not queue the next frame");
    }
    throw std::runtime_error("Too few valid frames. Received " + std::to_string(count));
}

static Bytes run(std::string id, Size size)
{
    CameraManager manager;
    check(manager.start(), "Could not start libcamera");
    auto camera = manager.get(id);
    if (!camera)
        throw std::runtime_error("Camera " + id + " was not found.");
    check(camera->acquire(), "Could not open the camera");
    struct Release { Camera *cam; ~Release() { cam->release(); } } guard{camera.get()};
    return photograph(camera, size);
}

static Bytes test(Size size, bool red)
{
    StreamConfiguration cfg;
    cfg.size = size;
    cfg.pixelFormat = red ? formats::ABGR8888 : formats::RGB888;
    unsigned step = red ? 4 : 3;
    cfg.stride = size.width * step + 16;
    Bytes padded(size_t(cfg.stride) * size.height);
    for (unsigned y = 0; y < size.height; ++y)
        for (unsigned x = 0; x < size.width; ++x)
            padded[y * cfg.stride + x * step] = 255;
    return rgb(padded.data(), padded.size(), cfg);
}

int main(int argc, char **argv)
try {
    if (argc != 6) return 2;
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line) && !line.ends_with(argv[4])) {}
    if (!maps) throw std::runtime_error("Unexpected libcamera library loaded.");
    Size size(std::stoul(argv[2]), std::stoul(argv[3]));
    std::string mode(argv[5]);
    auto frame = mode == "capture" ? run(argv[1], size) : test(size, mode == "red");
    std::cout.write(reinterpret_cast<const char *>(frame.data()), frame.size());
    return std::cout ? 0 : 1;
} catch (const std::exception &e) {
    std::cerr << "CAPTURE:" << e.what() << "\n";
    return 1;
}
