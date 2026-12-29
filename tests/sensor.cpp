// SPDX-License-Identifier: LGPL-2.1-or-later
#include "debayer_cpu.h"
#include <libcamera/formats.h>
#include <libcamera/framebuffer.h>
#include <libcamera/base/shared_fd.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cassert>
#include <chrono>
#include <iostream>
#include <array>
#include <cmath>
using namespace libcamera;
struct Buffer {
    int fd;
    unsigned size;
    unsigned char *ptr;
    FrameBuffer frame;
    static int makefd(unsigned len) {
        int f = memfd_create("test", MFD_CLOEXEC);
        assert(f >= 0 && ftruncate(f, len) == 0);
        return f;
    }
    Buffer(unsigned n)
        : fd(makefd(n)), size(n),
          ptr((unsigned char *)mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)),
          frame(std::array<FrameBuffer::Plane, 1>{{{SharedFD(fd), 0, n}}}) {
        assert(ptr != MAP_FAILED);
    }
    ~Buffer() {
        munmap(ptr, size);
        close(fd);
    }
};
int main(int argc, char **argv) {
    CameraManager cm; // No start() and no camera access. Synthetic input only.
    std::string option = argc > 1 ? argv[1] : "rear";
    bool full = option == "full", hd = option == "hd", rear = option == "rear" || full;
    const unsigned w = hd ? 1920 : full ? 4216 : 648, h = hd ? 1080 : full ? 3136 : 480;
    for (auto fmt : {formats::ABGR8888, formats::ARGB8888, formats::RGB888, formats::BGR888}) {
        if (full && fmt != formats::RGB888)
            continue;
        for (int flip : {0, 1}) {
            if (full && flip == 0)
                continue;
            const int step = fmt == formats::ABGR8888 || fmt == formats::ARGB8888 ? 4 : 3;
            int red = fmt == formats::ABGR8888 || fmt == formats::BGR888 ? 0 : 2;
            DebayerCpu cpu(std::make_unique<SwStatsCpu>(cm), cm);
            cpu.rear46 = rear;
            cpu.frontHd = hd;
            cpu.flipY = cpu.flipX = flip;
            StreamConfiguration input, output;
            input.pixelFormat = formats::SRGGB10;
            input.size = hd ? Size(2592, 1944) : Size(w + 8, h + 4);
            input.stride = input.size.width * 2;
            output.pixelFormat = fmt;
            output.size = Size(w, h);
            std::tie(output.stride, output.frameSize) = cpu.strideAndFrameSize(fmt, output.size);
            assert(cpu.configure(input, {std::cref(output)}, true) == 0);
            Buffer src(input.stride * input.size.height), dst(output.frameSize);
            for (unsigned y = 0; y < input.size.height; y++)
                for (unsigned x = 0; x < input.size.width; x++) {
                    int value =
                        10 + (x >= input.size.width / 2 ? 30 : 0) + (y >= input.size.height / 2 ? 70 : 0);
                    int r = value, g = value, b = value * 2 / 3;
                    reinterpret_cast<uint16_t *>(src.ptr + y * input.stride)[x] =
                        4 * ((x % 2 == y % 2) ? (x % 2 ? b : r) : g);
                }
            DebayerParams p;
            p.gamma = 1 / 3.f;
            p.contrastExp = 1.2f;
            p.gains = {{1.10f, 1.f, 1.66f}};
            p.combinedMatrix = Matrix<float, 3, 3>(std::array<float, 9>{
                {1.7629f, -.5693f, -.1936f, -.4249f, 1.9627f, -.5378f, -.5866f, -1.9850f, 3.5715f}});
            assert(cpu.start() == 0);
            auto start = std::chrono::steady_clock::now();
            for (unsigned i = 0; i < 3; i++)
                cpu.process(100 + i, &src.frame, &dst.frame, p);
            std::cerr << fmt.toString() << " flip " << flip << " "
                      << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() / 3
                      << " s/frame" << std::endl;
            cpu.stop();
            auto at = [&](unsigned x, unsigned y) { return dst.ptr + size_t(output.stride) * y + step * x; };
            assert(dst.frame.metadata().planes()[0].bytesused == output.frameSize);
            uint64_t hash = 14695981039346656037ull;
            for (unsigned y = 0; y < h; y++)
                for (unsigned x = 0; x < w; x++) {
                    auto rgb = at(x, y);
                    for (int k : {red, 1, 2 - red})
                        hash = (hash ^ rgb[k]) * 1099511628211ull;
                    if (step == 4) {
                        if (rear)
                            assert(rgb[3] == 255);
                        hash = (hash ^ rgb[3]) * 1099511628211ull;
                    }
                }
            auto row = [&](int x, int y) { return int(at(flip ? w - 1 - x : x, flip ? h - 1 - y : y)[1]); };
            int a = row(w / 4, h / 4), b = row(w * 3 / 4, h / 4), c = row(w / 4, h * 3 / 4),
                d = row(w * 3 / 4, h * 3 / 4);
            std::cout << option << " " << fmt.toString() << " " << flip << " " << hash << " " << a << " " << b
                      << " " << c << " " << d << std::endl;
            if (rear)
                assert(a < b && a < c && b < d && c < d);
        }
    }
}
