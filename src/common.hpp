// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "smooth.hpp"
#include <cstdint>
#include <array>
#include <algorithm>
#include <cmath>
#include <vector>
namespace surface_camr {
struct Tables {
    uint8_t split[3][3][2][256]{}, gam[256]{};
    bool safe = true;
    int col[3][3][256]{};
    int gamma[256]{};
    template <class A, class B> void load(const A &inRed, const A &inGreen, const A &inBlue, const B &lut) {
        safe = true;
        for (int i = 0; i < 256; i++) {
            int in = 0;
            for (const auto &q : {inBlue[i], inGreen[i], inRed[i]}) {
                col[in][0][i] = q.b;
                col[in][1][i] = q.g;
                col[in][2][i] = q.r;
                in++;
            }
            gam[i] = gamma[i] = lut[i];
            for (int k = 0; k < 3; k++)
                for (int j = 0; j < 3; j++) {
                    int v = col[j][k][i];
                    if (v < -10922 || v > 10922)
                        safe = false;
                    split[k][j][0][i] = uint8_t(v);
                    split[k][j][1][i] = uint8_t(v >> 8);
                }
        }
    }
    void add(const uint8_t *p, int *total) const {
        for (int k = 0; k < 3; k++)
            total[k] += gamma[std::clamp(col[0][k][p[0]] + col[1][k][p[1]] + col[2][k][p[2]], 0, 255)];
    }
};
struct Inputs {
    Tables favorite, app;
    bool video = false, fast = false;
    std::vector<float> columns, evenCols;
    enum { FavoriteRows = 1, PaperRows = 2 };
    std::vector<uint8_t> meterRows;
    std::vector<uint8_t> fullFav, fullApp, smallFav, smallApp;
    int width = 0, height = 0, bytes = 0, stride = 0;
    bool rgb = false;
    const float *cols = nullptr;
    float blend = 0.f, bright = 0.f;
    std::array<float, 12> paperField{};
    std::array<float, 10> cast{};
};
__attribute__((visibility("hidden"))) void bayerRow10(uint8_t *, const uint16_t *, const uint16_t *,
                                                      const uint16_t *, int, bool, bool);
__attribute__((visibility("hidden"))) void prepareRows(Inputs &, const uint8_t *, int, int);
__attribute__((visibility("hidden"))) void renderRows(const Inputs &, const uint8_t *, uint8_t *, int, int);
__attribute__((visibility("hidden"))) void meterRow(const Inputs &, const float *, uint8_t *, int);
}
