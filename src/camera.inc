// SPDX-License-Identifier: LGPL-2.1-or-later
#include <atomic>
#include "common.hpp"
#include "../ipa/libipa/colours.h"
#include "../ipa/libipa/interpolator.h"
#include <vector>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <chrono>
namespace SurfaceMeter {
// A small render of the approved colour pipeline. No pixels are retained.
struct EdgeBalance {
    static constexpr int W = 144, H = 108;
    using Grid = std::array<std::uint8_t, W * H * 4>;
    using Reading = std::array<float, 10>; // R-G and B-G: upper, middle, lower, vertical and asymmetry
    using Clock = std::chrono::steady_clock;
    Clock::time_point last{};
    Reading current{};
    bool initialized = false;
    static float soft(float a, float b, float x) {
        float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
        return t * t * (3 - 2 * t);
    }
    static float pairBias(float a, float b, float center, float innerA, float innerB) {
        // Only accept a gradient seen on both sides. The weaker side
        // controls confidence. Ignore a uniform cast across the entire frame.
        float u = a - center, v = b - center;
        if (u * v <= 0.f)
            return 0.f;
        float dir = u < 0.f ? -1.f : 1.f;
        float weak = std::min(std::abs(u), std::abs(v));
        float mean = .5f * std::abs(u + v);
        float extent = std::min(.64f * mean + .36f * weak, std::max(0.f, dir * .5f * (a + b) + 3.f));
        float trend = dir * (.5f * (innerA + innerB) - center);
        float shape = .25f + .75f * soft(-.18f, .34f, trend / std::max(mean, 1.f));
        return dir * extent * soft(1.f, 10.f, weak) * shape;
    }
    static Reading measure(const Grid &pixels, bool bottomUp = true) {
        // 18 x 12 blocks average out fine colour noise and isolated lights.
        constexpr int nx = 18, ny = 12;
        float colors[ny][nx][2]{};
        float weight[ny][nx]{};
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const auto *p = pixels.data() + 4 * ((bottomUp ? H - 1 - y : y) * W + x);
                int i = x / 8, j = y / 9;
                float a = float(p[0]) - p[1], b = float(p[2]) - p[1];
                float l = p[1] + .2126f * a + .0722f * b;
                float w = soft(8, 35, l) * (1 - soft(183, 225, l)) *
                          (1 - soft(68, 109, std::max({std::abs(a), std::abs(b), std::abs(a - b)})));
                colors[j][i][0] += a * w;
                colors[j][i][1] += b * w;
                weight[j][i] += w;
            }
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++)
                for (float &v : colors[j][i])
                    v /= std::max(12.f, weight[j][i]);
        Reading res{};
        for (int k = 0; k < 2; k++) {
            float side[ny]{};
            float skewSum = 0.f, skewWeight = 0.f;
            for (int j = 0; j < ny; j++) {
                auto avg = [&](int i) { return .5f * (colors[j][i][k] + colors[j][i + 1][k]); };
                side[j] = pairBias(avg(0), avg(16), .5f * (avg(7) + avg(9)), avg(2), avg(14));
                // Uneven light can make one side considerably stronger.
                // Only trust asymmetry when both edges share the colour drift.
                const float a = avg(0), b = avg(16);
                if (a * b > 0 && a * side[j] > 0) {
                    const float support = std::abs(side[j]) * soft(3, 14, std::min(std::abs(a), std::abs(b)));
                    skewSum += support * (std::abs(b) - std::abs(a)) / (std::abs(b) + std::abs(a));
                    skewWeight += support;
                }
            }
            // Store in percentage points so jitter filtering is effective.
            res[8 + k] = std::clamp(100.f * skewSum / (35.f + skewWeight), -25.f, 25.f);
            // Overlapping bands prevent local objects from setting the colour
            // of a whole corner. Interpolate the three estimates in the colour kernel.
            float limit = k == 0 ? 21.f : 56.f;
            for (int r = 0; r < 3; r++) {
                float sum = 0.f, weightSum = 0.f;
                for (int j = 0; j < ny; j++) {
                    float d = (j + .5f - (1.f + r * 5.f)) / 2.05f;
                    float w = std::exp(-.5f * d * d);
                    sum += w * std::clamp(side[j], -limit, limit);
                    weightSum += w;
                }
                res[2 * r + k] = sum / weightSum;
            }
            float vertical = 0.f;
            for (int i = 4; i < 14; i++) {
                auto avg = [&](int j) { return .5f * (colors[j][i][k] + colors[j + 1][i][k]); };
                vertical += std::clamp(pairBias(avg(0), avg(10), avg(5), avg(2), avg(8)), -limit, limit);
            }
            res[6 + k] = std::clamp(vertical * .1f, -.45f * limit, .45f * limit);
        }
        return res;
    }
    void filter(const Reading &value, float dt) {
        if (!initialized || dt > 1.f) {
            current = value;
            initialized = true;
            return;
        }
        // Reject one-frame outliers and bound motion in chroma units per second,
        // including the left/right asymmetry estimate, regardless of frame rate.
        dt = std::clamp(dt, 0.f, .2f);
        const float amount = -std::expm1(-dt / .34f);
        for (int i = 0; i < 10; i++) {
            const float delta = value[i] - current[i];
            if (std::abs(delta) < .6f)
                continue;
            const float limit = (i >= 8 ? 24.f : 39.f) * dt;
            current[i] += std::clamp(amount * delta, -limit, limit);
        }
    }
    void update(const Grid &pixels) {
        auto now = Clock::now();
        filter(measure(pixels), std::chrono::duration<float>(now - last).count());
        last = now;
    }
};
}
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <chrono>

namespace SurfaceMeter {
inline float curve01(float low, float high, float value) {
    float a = std::clamp((value - low) / (high - low), 0.f, 1.f);
    return a * a * (3.f - 2.f * a);
}

// A small grid covers only the camera buffer, independent of the window,
// black bars and choice of preview. Use the same luma as variant().
// Sampling time does not depend on camera resolution.
struct Lighting {
    float mix = -1.f;
    float target = -1.f;
    using Clock = std::chrono::steady_clock;
    Clock::time_point last;
    void update(float wanted, float seconds) {
        if (mix < 0.f || seconds > 2.f) {
            mix = target = wanted;
            return;
        }
        if (wanted == 0.f || wanted == 1.f || std::abs(wanted - target) > .025f)
            target = wanted;
        // Adapt quickly to strong lighting and more gently to shadows.
        const float tau = target > mix ? .15f : .45f;
        const float amount = 1.f - std::exp(-std::clamp(seconds, 0.f, 1.f) / tau);
        mix += (target - mix) * amount;
        if (std::abs(mix - target) < .006f)
            mix = target;
    }
    static float measure(const std::uint8_t *ptr, std::size_t length, int width, int height, int stride,
                         int bytes, bool bgr, bool calibrated = false) {
        if (!ptr || width < 2 || height < 2 || (bytes != 3 && bytes != 4) || stride <= 0 ||
            std::size_t(stride) < std::size_t(width) * bytes ||
            length < std::size_t(stride) * (height - 1) + std::size_t(width) * bytes)
            return 1.f;
        constexpr int nx = 80, ny = 60, total = nx * ny;
        std::array<int, 256> histogram{};
        int bright = 0;
        for (int j = 0; j < ny; ++j) {
            int y = std::min(height - 2, ((2 * j + 1) * height) / (2 * ny));
            float dy = (2.f * y + 2.f) / height - 1.f;
            const auto *row = ptr + std::size_t(y) * stride;
            for (int i = 0; i < nx; ++i) {
                int x = std::min(width - 2, ((2 * i + 1) * width) / (2 * nx));
                const auto *p = row + x * bytes;
                auto mean = [&](int c) {
                    return (p[c] + p[c + bytes] + p[c + stride] + p[c + stride + bytes]) * .25f;
                };
                float value = .2126f * mean(bgr ? 2 : 0) + .7152f * mean(1) + .0722f * mean(bgr ? 0 : 2);
                if (!calibrated) {
                    float Y = value / 255.f;
                    float dx = (2.f * x + 2.f) / width - 1.f;
                    Y += (.37f / .24f) * Y * (1.f - Y) * (Y - .4f);
                    float edge = curve01(.025f, 1.f, .64f * dx * dx + .36f * dy * dy);
                    value = 255.f * Y * (1.f + .17f * edge * (1.f - curve01(.35f, 1.f, Y)));
                }
                ++histogram[std::clamp(int(value + .5f), 0, 255)];
                bright += value > 170.f;
            }
        }
        // A trimmed middle and a broad band of upper midtones.
        auto band = [&](int lo, int hi) {
            int sum = 0, n = 0;
            for (int i = 0; i < 256 && n < hi; ++i) {
                int next = n + histogram[i];
                sum += i * std::max(0, std::min(next, hi) - std::max(n, lo));
                n = next;
            }
            return float(sum) / (hi - lo);
        };
        float mid = band(total / 5, total * 4 / 5), upper = band(total * 3 / 4, total * 19 / 20);
        float scene = curve01(97.f, 134.f, .65f * mid + .35f * upper);
        float highlights = curve01(.012f, .135f, float(bright) / total);
        return std::max(scene, .88f * highlights);
    }
    void frame(const std::uint8_t *ptr, std::size_t len, int w, int h, int stride, int bytes, bool bgr) {
        auto now = Clock::now();
        float seconds = std::chrono::duration<float>(now - last).count();
        last = now;
        update(measure(ptr, len, w, h, stride, bytes, bgr), seconds);
    }
};
// Look for a broad light sheet and repeated fine dark strokes. We use only
// the app pane, before resizing for display, and never analyse the UI.
struct Paper {
    using Clock = std::chrono::steady_clock;
    using Coeff = std::array<float, 12>;
    struct Sample {
        float u, v, rg, bg, weight;
    };
    struct Estimate {
        Coeff field{};
        float sheet = 0, strokes = 0, confidence = 0;
    };
    float mix = 0.f;
    Coeff field{};
    Clock::time_point last{};
    static constexpr int nx = 128, ny = 96;
    static Estimate measure(const std::uint8_t *ptr, std::size_t length, int width, int height, int stride,
                            int bytes, bool bgr) {
        Estimate e;
        if (!ptr || width < nx || height < ny || (bytes != 3 && bytes != 4) || stride < width * bytes ||
            length < std::size_t(stride) * (height - 1) + std::size_t(width) * bytes)
            return e;
        constexpr int tilesX = nx / 8, tilesY = ny / 8;
        std::array<Sample, nx * ny> samples;
        float support[tilesY][tilesX]{}, ink[tilesY][tilesX]{};
        float area = 0, possible = 0;
        int rx = std::max(2, width / 210), ry = std::max(2, height / 158);
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++) {
                int x = std::clamp((2 * i + 1) * width / (2 * nx), rx, width - 2 - rx);
                int y = std::clamp((2 * j + 1) * height / (2 * ny), ry, height - 2 - ry);
                auto px = ptr + std::size_t(y) * stride + x * bytes;
                auto mean = [=](const uint8_t *p) {
                    return .25f * (p[0] + p[bytes] + p[stride] + p[stride + bytes]);
                };
                float g = mean(px + 1), r = mean(px + (bgr ? 2 : 0)), b = mean(px + (bgr ? 0 : 2));
                float l = .2126f * r + .7152f * g + .0722f * b;
                float range = std::max({r, g, b}) - std::min({r, g, b});
                float neutral = 1.f - curve01(30, 53, range);
                float light = curve01(116, 163, l) * neutral * (1.f - curve01(242, 255, l));
                float u = (2.f * i + 1) / nx - 1.f, v = (2.f * j + 1) / ny - 1.f;
                float center = 1.f - .7f * curve01(.48f, 1.f, std::max(std::abs(u), std::abs(v)));
                area += light * center;
                possible += center;
                support[j / 8][i / 8] += light;
                // Seek dark strokes with brighter paper on BOTH sides. Ignore
                // isolated edges of furniture, flat walls and point lights.
                float h = std::min(mean(px + 1 - rx * bytes), mean(px + 1 + rx * bytes));
                float z = std::min(mean(px + 1 - ry * stride), mean(px + 1 + ry * stride));
                float bg = std::max(h, z);
                ink[j / 8][i / 8] += curve01(9, 24, bg - g) * curve01(120, 158, bg);
                samples[j * nx + i] = {u, v, r - g, b - g,
                                       neutral * curve01(105, 159, l) * (1.f - curve01(228, 253, l))};
            }
        e.sheet = area / possible;
        for (int j = 0; j < tilesY; j++)
            for (int i = 0; i < tilesX; i++)
                e.strokes += curve01(12, 34, support[j][i]) * std::min(1.f, ink[j][i] * .7f);
        e.confidence = curve01(.17f, .36f, e.sheet) * curve01(27, 46, e.strokes);
        if (e.confidence <= 0)
            return e;
        // Fit a smooth colour cast to the light, near-neutral paper. The
        // second pass rejects ink and coloured objects. Never fit luminance.
        for (int pass = 0; pass < 2; pass++) {
            double a[6][8]{};
            for (const auto &s : samples) {
                if (s.weight < .001f)
                    continue;
                double u = s.u, v = s.v, t[6] = {1, u, v, u * u, u * v, v * v};
                double weight = s.weight;
                if (pass) {
                    float dr = s.rg, db = s.bg;
                    for (int k = 0; k < 6; k++) {
                        dr -= t[k] * e.field[k * 2];
                        db -= t[k] * e.field[k * 2 + 1];
                    }
                    weight *= 1. / (1. + (dr * dr + db * db) / 75.);
                }
                for (int k = 0; k < 6; k++) {
                    double w = t[k] * weight;
                    for (int m = 0; m < 6; m++)
                        a[k][m] += w * t[m];
                    a[k][6] += w * s.rg;
                    a[k][7] += w * s.bg;
                }
            }
            for (int k = 0; k < 6; k++)
                a[k][k] += k == 0 ? 1. : k < 3 ? 5. : 12.;
            for (int k = 0; k < 6; k++) {
                double den = a[k][k];
                for (int m = k; m < 8; m++)
                    a[k][m] /= den;
                for (int j = 0; j < 6; j++)
                    if (j != k) {
                        double f = a[j][k];
                        for (int m = k; m < 8; m++)
                            a[j][m] -= f * a[k][m];
                    }
            }
            for (int k = 0; k < 6; k++)
                for (int c = 0; c < 2; c++)
                    e.field[2 * k + c] = float(a[k][6 + c]);
        }
        return e;
    }
    void smooth(const Estimate &e, float elapsed, float brightness) {
        float target = e.confidence * curve01(.16f, .80f, brightness);
        bool jump = elapsed > 1.f;
        float amount = jump ? 1.f : 1.f - std::exp(-std::clamp(elapsed, .0f, .6f) / .22f);
        if (target > .01f)
            for (int k = 0; k < 12; k++)
                field[k] += (e.field[k] - field[k]) * (mix < .01f ? 1.f : amount);
        // Dark frames return to the favourite immediately, including when
        // moving the camera from the lit desk straight into a dark room.
        if (e.sheet < .055f || brightness <= .16f)
            mix = 0;
        else
            mix += (target - mix) * amount;
        if (mix < .012f)
            mix = 0;
        if (mix > .988f)
            mix = 1;
    }
    void frame(const std::uint8_t *ptr, std::size_t length, int w, int h, int stride, int bytes, bool bgr,
               float brightness) {
        auto now = Clock::now();
        auto e = measure(ptr, length, w, h, stride, bytes, bgr);
        smooth(e, std::chrono::duration<float>(now - last).count(), brightness);
        last = now;
    }
};

}

namespace libcamera {
namespace {
using CMat = Matrix<float, 3, 3>;
struct RearProfile : surface_camr::Inputs {
    unsigned lastTemp = 0;
    bool started = false;
    ipa::Interpolator<CMat> calibration{std::map<unsigned, CMat>{
        {2197u, CMat(std::array<float, 9>{{1.6028f, -0.3195f, -0.2833f, -0.4908f, 1.7476f, -0.2568f, -0.7464f,
                                           -1.5517f, 3.2981f}})},
        {2451u, CMat(std::array<float, 9>{
                    {1.6139f, -0.3663f, -0.2476f, -0.4001f, 1.645f, -0.2448f, -0.3496f, -1.3184f, 2.668f}})},
        {2865u, CMat(std::array<float, 9>{{1.5946f, -0.4133f, -0.1813f, -0.3484f, 1.6155f, -0.2671f, -0.2268f,
                                           -1.0524f, 2.2792f}})},
        {2994u, CMat(std::array<float, 9>{{1.6625f, -0.5332f, -0.1294f, -0.4004f, 1.5706f, -0.1701f, -0.1725f,
                                           -0.8874f, 2.0599f}})},
        {3360u, CMat(std::array<float, 9>{{1.7545f, -0.6199f, -0.1346f, -0.3901f, 1.6313f, -0.2412f, -0.1567f,
                                           -0.7861f, 1.9429f}})},
        {3759u, CMat(std::array<float, 9>{
                    {1.7652f, -0.6488f, -0.1164f, -0.3478f, 1.6054f, -0.2576f, -0.1283f, -0.6836f, 1.812f}})},
        {3845u, CMat(std::array<float, 9>{
                    {1.6726f, -0.6096f, -0.063f, -0.3176f, 1.5958f, -0.2782f, -0.0948f, -0.7426f, 1.8375f}})},
        {4523u, CMat(std::array<float, 9>{
                    {1.5542f, -0.4332f, -0.121f, -0.2224f, 1.5075f, -0.2851f, -0.0942f, -0.5742f, 1.6684f}})},
        {6014u, CMat(std::array<float, 9>{{1.6683f, -0.546f, -0.1222f, -0.2109f, 1.5799f, -0.369f, -0.0689f,
                                           -0.4748f, 1.5437f}})}}};
    CMat chosen = CMat::identity();
    DebayerParams second(const DebayerParams &p, bool) {
        // This build's grey-world AWB is independent of the tuning file.
        // Match the native AWB calculation and Ccm::prepare's 100 K hysteresis.
        auto gains = p.gains;
        unsigned ct = 0;
        if (gains.r() > 0 && gains.b() > 0 && (gains.r() != 1.f || gains.b() != 1.f || p.gamma < .40f)) {
            RGB<double> scene{{1 / gains.r(), 1 / gains.g(), 1 / gains.b()}};
            ct = ipa::estimateCCT(scene);
        }
        if (!started || (ct > lastTemp ? ct - lastTemp : lastTemp - ct) >= 100u) {
            chosen = calibration.getInterpolated(ct);
            lastTemp = ct;
            started = true;
        }
        auto q = p;
        q.combinedMatrix = chosen;
        return q;
    }
    using Clock = std::chrono::steady_clock;
    Clock::time_point lastWB{};
    DebayerParams smoothed[2];
    bool haveWB = false;
    // Keep both colour matrices in sync while the sensor's per-frame
    // grey-world gains fluctuate. Don't filter exposure, gamma or pixels.
    float whiteBalanceStep(const DebayerParams &raw, Clock::time_point now) {
        float dt = std::chrono::duration<float>(now - lastWB).count();
        lastWB = now;
        const bool valid = video && (raw.gains.r() != 1.f || raw.gains.b() != 1.f || raw.gamma < .40f);
        const bool reset = !haveWB || !valid || dt > .45f;
        haveWB = valid;
        return reset ? 1.f : -std::expm1(-std::max(0.f, dt) / .090f);
    }
    const DebayerParams &filtered(int index, const DebayerParams &raw, float amount) {
        auto &state = smoothed[index];
        auto lerp = [amount](float a, float b) {
            return std::abs(a - b) < .00015f ? b : a + amount * (b - a);
        };
        if (amount >= 1.f)
            return state = raw;
        auto next = raw;
        for (int k = 0; k < 3; k++) {
            next.gains[k] = lerp(state.gains[k], raw.gains[k]);
            for (int j = 0; j < 3; j++)
                next.combinedMatrix[k][j] = lerp(state.combinedMatrix[k][j], raw.combinedMatrix[k][j]);
        }
        return state = next;
    }
    std::vector<uint8_t> work, small;
    SurfaceMeter::Lighting light;
    SurfaceMeter::EdgeBalance edges;
    SurfaceMeter::Paper paper;
    std::atomic<int> nextRow{0};
    int pitch = 0;
    void configure(int w, int h, int step, int line, bool isRgb, const float *shading) {
        width = w;
        height = h;
        bytes = step;
        stride = line;
        rgb = isRgb;
        cols = shading;
        pitch = w / 2 * 3;
        work.resize(size_t(h) * line);
        small.resize(size_t(h / 2) * pitch);
        video = w <= 2560 && h <= 1600 && w % 64 == 0;
        if (video) {
            // Mark exactly the pairs of rows read by the three meters.
            // Every output row is still developed in full resolution.
            const int half = h / 2;
            meterRows.assign(half, 0);
            auto mark = [&](int y, int use) {
                meterRows[y] |= use;
                meterRows[y + 1] |= use;
            };
            for (int j = 0; j < 60; j++)
                mark(std::min(half - 2, (2 * j + 1) * half / 120), FavoriteRows);
            constexpr int rows = SurfaceMeter::EdgeBalance::H;
            for (int j = 0; j < rows; j++)
                mark(std::clamp(int((j + .5f) * half / rows - .5f), 0, half - 2), FavoriteRows);
            constexpr int ny = SurfaceMeter::Paper::ny;
            int ry = std::max(2, half / 158);
            for (int j = 0; j < ny; j++) {
                int y = std::clamp((2 * j + 1) * half / (2 * ny), ry, half - 2 - ry);
                for (int offset : {-ry, 0, ry})
                    mark(y + offset, PaperRows);
            }
            columns.resize(w * 3);
            evenCols.resize(w * 3 / 2);
            for (int j = 0; j < 3; j++)
                for (int x = 0; x < w; x++) {
                    columns[j * w + x] = cols[x * 3 + j];
                    if (!(x % 2))
                        evenCols[(j * w + x) / 2] = cols[x * 3 + j];
                }
            fullFav.resize(4 * w * h);
            fullApp.resize(4 * w * h);
            smallFav.resize(w * h);
            smallApp.resize(w * h);
        }
    }
    // Only calculate the locations used by the preview meters. The final
    // output is calculated at the original sensor resolution, with no tiles.
    inline uint8_t *sample(const surface_camr::Tables &t, int x, int y) {
        auto dst = small.data() + size_t(y) * pitch + x * 3;
        const auto p = work.data() + size_t(y * 2) * stride + x * 2 * bytes;
        int total[3]{};
        t.add(p, total);
        t.add(p + bytes, total);
        t.add(p + stride, total);
        t.add(p + stride + bytes, total);
        for (int i = 0; i < 3; i++)
            dst[i] = uint8_t((total[i] + 2) >> 2);
        if (!rgb)
            std::swap(dst[0], dst[2]);
        float dy = 360.f * (y * 2 + .5f) / height - 180.f;
        auto col = cols + 6 * x;
        float k = surface_camr::Vertical(dy)(col[0], col[1], col[2]);
        float m = std::max({dst[0], dst[1], dst[2]});
        float over = k * m - 225;
        if (over > 0)
            k = std::max(1.f, (225 + 30 * over / (30 + over)) / m);
        k = 1 + (k - 1) * (46.f * (1 - 6.f * dy / 9000) / 100);
        float a = std::max(0.f, 1 - m * k / 255);
        k *= 1 - 50.f * a * a / 100;
        auto correct = [k](float v, float gain) {
            return uint8_t(std::clamp(v * k * gain / 100 + .5f, 0.f, 255.f));
        };
        dst[0] = correct(dst[0], 94);
        dst[1] = correct(dst[1], 97);
        dst[2] = correct(dst[2], 98);
        return dst;
    }
    void block(const surface_camr::Tables &t, int x, int y) {
        sample(t, x, y);
        sample(t, x + 1, y);
        sample(t, x, y + 1);
        sample(t, x + 1, y + 1);
    }
    void measure() {
        const int w = width / 2, h = height / 2;
        if (fast) {
            light.frame(smallFav.data(), smallFav.size(), w, h, 4 * w, 4, false);
        } else {
            for (int j = 0; j < 60; j++)
                for (int i = 0; i < 80; i++)
                    block(favorite, std::min(w - 2, (2 * i + 1) * w / 160),
                          std::min(h - 2, (2 * j + 1) * h / 120));
            light.frame(small.data(), small.size(), w, h, pitch, 3, false);
        }
        bright = std::clamp(light.mix, 0.f, 1.f);
        using Edge = SurfaceMeter::EdgeBalance;
        Edge::Grid grid{};
        for (int j = 0; j < Edge::H; j++) {
            float v = (j + .5f) * h / Edge::H - .5f;
            int y = std::clamp(int(v), 0, h - 2);
            float fy = std::clamp(v - y, 0.f, 1.f);
            float row[3 * Edge::W];
            for (int i = 0; i < Edge::W; i++) {
                float u = (i + .5f) * w / Edge::W - .5f;
                int x = std::clamp(int(u), 0, w - 2);
                float fx = std::clamp(u - x, 0.f, 1.f);
                auto get = [&](int col, int iy) {
                    return fast ? smallFav.data() + 4 * (iy * w + col) : sample(favorite, col, iy);
                };
                auto a = get(x, y), b = get(x + 1, y);
                auto c = get(x, y + 1), d = get(x + 1, y + 1);
                for (int k = 0; k < 3; k++) {
                    float q = (1 - fy) * ((1 - fx) * a[k] + fx * b[k]) + fy * ((1 - fx) * c[k] + fx * d[k]);
                    row[i + k * Edge::W] = q / 255.f;
                }
            }
            surface_camr::meterRow(*this, row, grid.data() + 4 * (Edge::H - 1 - j) * Edge::W, j);
        }
        edges.update(grid);
        cast = edges.current;
        if (bright <= .16f) {
            paper.mix = 0.f;
            blend = 0.f;
            return;
        }
        if (fast) {
            paper.frame(smallApp.data(), smallApp.size(), w, h, 4 * w, 4, false, bright);
        } else {
            using P = SurfaceMeter::Paper;
            int rx = std::max(2, w / 210), ry = std::max(2, h / 158);
            for (int j = 0; j < P::ny; j++)
                for (int i = 0; i < P::nx; i++) {
                    int x = std::clamp((2 * i + 1) * w / (2 * P::nx), rx, w - 2 - rx);
                    int y = std::clamp((2 * j + 1) * h / (2 * P::ny), ry, h - 2 - ry);
                    block(app, x, y);
                    block(app, x - rx, y);
                    block(app, x + rx, y);
                    block(app, x, y - ry);
                    block(app, x, y + ry);
                }
            paper.frame(small.data(), small.size(), w, h, pitch, 3, false, bright);
        }
        blend = paper.mix;
        paperField = paper.field;
    }
};
}
}
