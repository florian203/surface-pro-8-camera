// SPDX-License-Identifier: LGPL-2.1-or-later
#include "debayer_cpu.h"
#include <libcamera/formats.h>
#include "camera.inc"
#include <cassert>
#include <iostream>
using namespace libcamera;
int main() {
    constexpr int w = 1920, h = 1080;
    std::vector<float> col(w * 3, 1.f);
    for (const int step : {3, 4})
        for (bool isrgb : {true, false}) {
            RearProfile profile;
            profile.configure(w, h, step, w * step + 16, isrgb, col.data());
            for (auto t : {&profile.favorite, &profile.app})
                for (int i = 0; i < 256; i++) {
                    t->gamma[i] = i;
                    for (int j = 0; j < 3; j++)
                        t->col[j][j][i] = i;
                }
            profile.fast = profile.video;
            assert(profile.fast);
            for (auto t : {&profile.favorite, &profile.app})
                for (int i = 0; i < 256; i++) {
                    t->gam[i] = i;
                    for (int j = 0; j < 3; j++)
                        t->split[j][j][0][i] = i;
                }
            std::vector<uint8_t> out(profile.work.size(), 0x83);
            for (int scene : {0, 1, 2}) {
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) {
                        int v = scene == 0 ? 207 : scene == 1 ? 25 : 226;
                        if (scene != 2 && (y % 49 < 8 && x % 31 < 24))
                            v /= 5;
                        auto p = profile.work.data() + size_t(y) * profile.stride + x * step;
                        p[0] = p[1] = p[2] = v;
                    }
                surface_camr::prepareRows(profile, profile.work.data(), 0, h);
                profile.measure();
                std::cout << step << " " << isrgb << " " << scene << " light=" << profile.bright
                          << " page=" << profile.blend << std::endl;
                assert(profile.blend == (scene == 0 ? 1.f : 0.f));
                surface_camr::renderRows(profile, profile.work.data(), out.data(), 0, h);
                for (int y = 0; y < h; y++) {
                    const auto p = out.data() + size_t(y) * profile.stride;
                    for (int x = 0; x < w; x++)
                        if (step == 4)
                            assert(p[x * 4 + 3] == 0xff);
                    for (int x = w * step; x < profile.stride; x++)
                        assert(p[x] == 0x83);
                }
                if (scene == 0)
                    assert(out[1] < out[profile.stride * 42 + 1] - 80);
            }
        }
}
