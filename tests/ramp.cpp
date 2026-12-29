// SPDX-License-Identifier: LGPL-2.1-or-later
#include "debayer_cpu.h"
#include <libcamera/formats.h>
#include "camera.inc"
#include <cassert>
#include <cstdio>
using namespace libcamera;
int main() {
    using Edge = SurfaceMeter::EdgeBalance;
    // Neutral test wall, then blue cast at both edges and back.
    Edge::Grid grid{};
    for (int y = 0; y < Edge::H; y++)
        for (int x = 0; x < Edge::W; x++) {
            auto p = grid.data() + 4 * (y * Edge::W + x);
            float side = (x + .5f) * 2 / Edge::W - 1;
            p[0] = p[1] = 100;
            p[2] = 100 + int(48.f * side * side + .5f);
            p[3] = 255;
        }
    const auto cast = Edge::measure(grid);
    for (int hz : {15, 30, 60}) {
        Edge filter;
        filter.filter({}, 0);
        float jump = 0.f;
        for (int i = 0; i < 4 * hz; i++) {
            const auto prior = filter.current;
            filter.filter(cast, 1.f / hz);
            jump = std::max(jump, std::abs(filter.current[3] - prior[3]));
        }
        printf("%d fps  fixed target %.2f  settled %.2f  peak delta %.3f\n", hz, cast[3], filter.current[3],
               jump);
        assert(std::abs(filter.current[3] - cast[3]) < .61f);
        assert(jump <= 39.01f / hz);
        for (int i = 0; i < 4 * hz; i++)
            filter.filter({}, 1.f / hz);
        assert(std::abs(filter.current[3]) < .61f);
        filter.filter(cast, 2.f);
        assert(filter.current == cast);
    }
    // Changes in optical gain slopes at the former grid boundaries.
    const float g[] = {1.477f, 1.238f, 1.058f, 1.f};
    float oldBend = 0, newBend = 0;
    auto old = [&](float x) {
        float u = std::clamp((300.f - std::abs(x)) / 100, 0.f, 3.f);
        int i = std::min(int(u), 2);
        u -= i;
        return (1.f - u) * g[i] + u * g[i + 1];
    };
    float prev = 1.f;
    float last = 1.f;
    for (int x = 0; x < 320; x++) {
        auto v = [](int x) { return surface_camr::Vertical(x); };
        auto w = v(x);
        assert(std::abs(w.a + w.b + w.c - 1.f) < .00001f);
        assert(w.a >= -.00001f && w.b >= -.00001f && w.c >= -.00001f);
        auto now = [&](float z) { return surface_camr::horizontal(g, z); };
        assert(now(x) == now(-x));
        assert(now(x) >= prev - .000001f && now(x) < 1.478f);
        assert(w(1.218f, 1.04f, 1.f) >= last - .000001f);
        prev = now(x);
        last = w(1.218f, 1.04f, 1.f);
        oldBend = std::max(oldBend, std::abs(old(x - 1) - 2 * old(x) + old(x + 1)));
        newBend = std::max(newBend, std::abs(now(x - 1) - 2 * now(x) + now(x + 1)));
    }
    printf("Peak horizontal gain second difference %.7f -> %.7f\n", oldBend, newBend);
    assert(newBend < oldBend * .15f);
    RearProfile p;
    p.video = true;
    DebayerParams a, b;
    a.gains = {{1.05f, 1.f, 1.35f}};
    b.gains = {{1.05f, 1.f, 1.65f}};
    auto t = RearProfile::Clock::now();
    for (int i = 0; i <= 60; i++) {
        auto &target = i == 0 ? a : b;
        float mix = p.whiteBalanceStep(target, t + std::chrono::milliseconds(i * 33));
        const auto &s = p.filtered(0, target, mix);
        if (!i)
            assert(s.gains == a.gains);
        if (i == 1)
            assert(s.gains.b() < 1.45f && s.gains.b() > 1.35f);
        if (i == 60)
            assert(s.gains == b.gains);
    }
}
