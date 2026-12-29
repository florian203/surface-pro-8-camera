// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <algorithm>
#include <cmath>

namespace surface_camr {
// C1 interpolation of the shading grid. Round only the bends of
// the old linear ramps. At the optical axis use a flat tangent, with the
// calibrated centre value pinned. No interpolation between image pixels.
inline float hinge(float d, float radius = .24f) {
    if (d >= radius)
        return d;
    if (d <= -radius)
        return 0.f;
    d += radius;
    return d * d / (4.f * radius);
}
inline float axis(float d) {
    const float t = std::min(d / .28f, 1.f);
    return d * t * (2.f - t);
}
inline float horizontal(const float *g, float dx) {
    const float u = 3.f - axis(std::abs(dx) * .01f);
    const float a = hinge(u, .2f), b = hinge(u - 1.f), c = hinge(u - 2.f);
    return (1.f - a + b) * g[0] + (a - 2.f * b + c) * g[1] + (b - 2.f * c) * g[2] + c * g[3];
}
struct Vertical {
    float a, b, c;
    explicit Vertical(float dy) {
        const float u = 2.f - axis(std::abs(dy) / 80.f);
        const float k = hinge(u);
        c = hinge(u - 1.f);
        a = 1.f - k + c;
        b = k - 2.f * c;
    }
    template <class T> T operator()(T top, T mid, T inner) const { return a * top + b * mid + c * inner; }
};
}
