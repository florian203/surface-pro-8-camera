// SPDX-License-Identifier: LGPL-2.1-or-later
// Surface Pro 8 (Tiger Lake), with the original processing path retained
// on machines without AVX-512. Only this translation unit uses AVX-512.
#include "common.hpp"
#include <immintrin.h>
#include <cstring>
namespace surface_camr {
namespace {
struct F {
    __m512 v;
    F() = default;
    F(float x) : v(_mm512_set1_ps(x)) {}
    F(__m512 x) : v(x) {}
    friend F operator+(F a, F b) { return _mm512_add_ps(a.v, b.v); }
    friend F operator-(F a, F b) { return _mm512_sub_ps(a.v, b.v); }
    friend F operator-(F a) { return F(0.f) - a; }
    friend F operator*(F a, F b) { return _mm512_mul_ps(a.v, b.v); }
    friend F operator/(F a, F b) { return _mm512_div_ps(a.v, b.v); }
    void operator+=(F a) { *this = *this + a; }
    void operator-=(F a) { *this = *this - a; }
    void operator*=(F a) { *this = *this * a; }
};
inline bool anyPositive(F a) { return _mm512_cmp_ps_mask(a.v, _mm512_setzero_ps(), _CMP_GT_OQ) != 0; }
inline F min(F a, F b) { return _mm512_min_ps(a.v, b.v); }
inline F max(F a, F b) { return _mm512_max_ps(a.v, b.v); }
inline F abs(F a) { return _mm512_abs_ps(a.v); }
inline F clamp(F a, F b, F c) { return min(max(a, b), c); }
inline F selectLT(F a, F b, F yes, F no) {
    return _mm512_mask_blend_ps(_mm512_cmp_ps_mask(a.v, b.v, _CMP_LT_OQ), no.v, yes.v);
}
inline F step(F a, F x) { return selectLT(x, a, 0.f, 1.f); }
inline F sign(F a) { return step(0.f, a) - step(a, 0.f); }
inline F fold(F x) { return _mm512_roundscale_ps(x.v, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC); }
// Gaussian terms only use nonpositive exponents. Range reduction to
// +/- ln(2)/2 keeps the 6th-order series accurate to single precision.
inline F exp(F x) {
    x = clamp(x, -85.f, 0.f);
    F k = fold(x * 1.442695040889f), u = (x - k * .693145751953125f) - k * 1.42860676533e-6f;
    F a = 1.f + u * (1.f + u * (.5f + u * (1.f / 6 + u * (1.f / 24 + u * (1.f / 120 + u * (1.f / 720))))));
    return _mm512_scalef_ps(a.v, k.v);
}
// Negative exponents from colour residuals only. Approximate 2^x on
// [-0.5, 0.5], then reinsert the integral exponent by scaling.
inline F fastPower(F x) {
    x = max(-120.f, x);
    F k = fold(x), u = x - k;
    F poly = 1.f + u * (.69312727f + u * (.24022108f + u * (.05586951f + u * .00967078f)));
    return _mm512_scalef_ps(poly.v, k.v);
}
inline F smoothstep(F a, F b, F t) {
    F u = clamp((t - a) / (b - a), 0.f, 1.f);
    return u * u * (3.f - 2.f * u);
}
inline F mix(F a, F b, F t) { return a + (b - a) * t; }
struct vec2 {
    F x, y;
    vec2() = default;
    explicit vec2(F c) : x(c), y(c) {}
    vec2(F a, F b) : x(a), y(b) {}
    friend vec2 operator+(vec2 a, vec2 b) { return {a.x + b.x, a.y + b.y}; }
    friend vec2 operator-(vec2 a, vec2 b) { return {a.x - b.x, a.y - b.y}; }
    friend vec2 operator-(vec2 a, F b) { return a - vec2(b); }
    friend vec2 operator+(F a, vec2 b) { return vec2(a) + b; }
    friend vec2 operator*(vec2 a, vec2 b) { return {a.x * b.x, a.y * b.y}; }
    friend vec2 operator*(F a, vec2 b) { return vec2(a) * b; }
    friend vec2 operator*(vec2 a, F b) { return a * vec2(b); }
    friend vec2 operator/(vec2 a, vec2 b) { return {a.x / b.x, a.y / b.y}; }
    void operator*=(F b) { *this = *this * b; }
    void operator*=(vec2 b) { *this = *this * b; }
};
inline F dot(vec2 a, vec2 b) { return a.x * b.x + a.y * b.y; }
inline vec2 abs(vec2 a) { return {abs(a.x), abs(a.y)}; }
inline vec2 min(vec2 a, vec2 b) { return {min(a.x, b.x), min(a.y, b.y)}; }
inline vec2 max(vec2 a, vec2 b) { return {max(a.x, b.x), max(a.y, b.y)}; }
inline vec2 clamp(vec2 a, vec2 b, vec2 c) { return min(max(a, b), c); }
inline vec2 sign(vec2 a) { return {sign(a.x), sign(a.y)}; }
inline vec2 mix(vec2 a, vec2 b, F t) { return a + (b - a) * t; }
struct vec3 {
    F r, g, b;
    vec3() = default;
    explicit vec3(F a) : r(a), g(a), b(a) {}
    vec3(F x, F y, F z) : r(x), g(y), b(z) {}
    friend vec3 operator+(vec3 a, vec3 b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
    friend vec3 operator-(vec3 a, vec3 b) { return {a.r - b.r, a.g - b.g, a.b - b.b}; }
    friend vec3 operator*(vec3 a, vec3 b) { return {a.r * b.r, a.g * b.g, a.b * b.b}; }
    friend vec3 operator*(F a, vec3 b) { return vec3(a) * b; }
    friend vec3 operator*(vec3 a, F b) { return a * vec3(b); }
    friend vec3 operator/(vec3 a, vec3 b) { return {a.r / b.r, a.g / b.g, a.b / b.b}; }
    friend vec3 operator/(vec3 a, F b) { return a / vec3(b); }
    void operator*=(F b) { *this = *this * b; }
    void operator+=(vec3 b) { *this = *this + b; }
    void operator-=(vec3 b) { *this = *this - b; }
};
inline F dot(vec3 a, vec3 b) { return a.r * b.r + a.g * b.g + a.b * b.b; }
inline vec3 min(vec3 a, vec3 b) { return {min(a.r, b.r), min(a.g, b.g), min(a.b, b.b)}; }
inline vec3 max(vec3 a, vec3 b) { return {max(a.r, b.r), max(a.g, b.g), max(a.b, b.b)}; }
inline vec3 clamp(vec3 a, F b, F c) { return min(max(a, vec3(b)), vec3(c)); }
inline vec3 abs(vec3 a) { return {abs(a.r), abs(a.g), abs(a.b)}; }
inline vec3 step(vec3 a, vec3 b) { return {step(a.r, b.r), step(a.g, b.g), step(a.b, b.b)}; }
inline vec3 mix(vec3 a, vec3 b, F t) { return a + (b - a) * t; }
inline vec3 mix(vec3 a, vec3 b, vec3 t) { return a + (b - a) * t; }
struct Profile {
    const Inputs &data;
    F highlightStrength = .80f, edgeAmount = .90f, paperStrength = .85f;
    vec2 pair(int i) const { return {data.cast[i], data.cast[i + 1]}; }
    vec2 paper(int i) const { return {data.paperField[i], data.paperField[i + 1]}; }
    // Round off the corners of spatial and chroma limits. Only the small
    // transition region changes, and correction can never exceed the drift.
    static inline F roundedMin(F a, F b, F width) {
        F gap = max(0.f, width - abs(a - b));
        return min(a, b) - .25f * gap * gap / width;
    }
    static inline vec2 limitCast(vec2 a, vec2 b) {
        auto cap = [](F shift, F available) {
            const F band = max(.30f * shift, .0001f);
            return max(0.f, roundedMin(shift, available, band));
        };
        return vec2(cap(a.x, b.x), cap(a.y, b.y));
    }
    const vec3 tuning = vec3(0.37f, 0.50f, 0.0f);
    const vec3 correction = vec3(0.57f, 0.17f, 0.10f);
    const vec3 adjustment = vec3(1.0f, 0.0f, 0.0f);

    const vec3 lum = vec3(0.2126f, 0.7152f, 0.0722f);

    F curve(F y, F amount) { return y + (amount / 0.24f) * y * (1.0f - y) * (y - 0.40f); }

    vec3 variant(vec3 c, vec2 uv) {
        F y = dot(c, lum);
        // Each stage stays monotonic, including at the upper end of the slider.
        F newY = curve(y, min(0.38f, tuning.r));
        newY = curve(newY, max(tuning.r - 0.38f, 0.0f) / 1.38f);
        F peak = max(c.r, max(c.g, c.b));
        F span = peak - min(c.r, min(c.g, c.b));
        F cyan = max(0.0f, min(c.g, c.b) - c.r);
        F mask = smoothstep(0.012f, 0.095f, cyan) * smoothstep(0.20f, 0.80f, cyan / max(span, 0.001f));
        F extra = tuning.g * (1.0f - smoothstep(0.25f, 0.68f, span));

        // Correct only the component shared by green and blue. Keep G-B intact.
        F redMask = smoothstep(0.004f, 0.035f, cyan) * smoothstep(0.12f, 0.64f, cyan / max(span, 0.001f));
        // Keep vivid cyan objects distinct and correct light neutral surfaces more.
        F vivid = smoothstep(0.55f, 0.90f, span / max(peak, 0.001f));
        F redStrength = correction.r * (1.0f + (1.0f - correction.r) * smoothstep(0.54f, 0.84f, y));
        F addRed = redStrength * cyan * redMask * (1.0f - 0.85f * vivid);
        vec3 d = c - vec3(y);
        d += addRed * (vec3(1.0f, 0.0f, 0.0f) - vec3(lum.r));
        d *= (1.0f + extra * (1.0f - mask)) * (1.0f - mask * tuning.b);

        // Independent spatial adjustment per camera image, with an untouched centre.
        vec2 p = uv * 2.0f - vec2(1.0f);
        F r2 = dot(p * p, vec2(0.64f, 0.36f));
        F edge = smoothstep(0.025f, 1.0f, r2);
        F rolloff = 1.0f - smoothstep(0.35f, 1.0f, newY);
        F gain = 1.0f + correction.g * edge * rolloff;
        d *= gain;
        newY *= gain;
        // Shift red against blue at the edge while preserving luminance.
        const vec3 warm = vec3(1.0f, -0.1963087f, -1.0f);
        d += warm * (newY * correction.b * edge * rolloff);

        // Reduce chroma only if necessary to fit the result in the RGB gamut.
        F hi = max(max(d.r, d.g), d.b);
        F lo = min(min(d.r, d.g), d.b);
        F scale = min(1.0f, min((1.0f - newY) / max(hi, 0.00001f), newY / max(-lo, 0.00001f)));
        return clamp(vec3(newY) + d * scale, 0.0f, 1.0f);
    }

    // Residual correction fitted to corresponding colour samples, in display RGB.
    // No frame reprojection or reference image is used at run time.
    F bump(vec3 p, vec3 centre, vec3 inverseWidth) {
        vec3 d = (p - centre) * inverseWidth;
        return fastPower(-.72134752044f * dot(d, d));
    }
    vec3 matchFront(vec3 c, vec2 uv) {
        vec3 rgb = c * 255.0f;
        F y = dot(rgb, lum);
        vec3 key = vec3(y, rgb.r - rgb.g, rgb.b - rgb.g);
        vec3 offset = vec3(0.0f);
        offset += bump(key, vec3(65.000000000f, 0.000000000f, 14.000000000f),
                       vec3(0.030303030f, 0.041666667f, 0.047619048f)) *
                  vec3(-1.126402832f, 1.401722007f, -0.179058452f);
        offset += bump(key, vec3(91.000000000f, 10.000000000f, 7.000000000f),
                       vec3(0.027777778f, 0.041666667f, 0.045454545f)) *
                  vec3(18.080208338f, 5.420328989f, 0.045478197f);
        offset += bump(key, vec3(111.000000000f, 24.000000000f, 3.000000000f),
                       vec3(0.023255814f, 0.038461538f, 0.045454545f)) *
                  vec3(9.995524389f, 2.525280588f, -0.671094040f);
        offset += bump(key, vec3(110.000000000f, 42.000000000f, 15.000000000f),
                       vec3(0.024390244f, 0.045454545f, 0.043478261f)) *
                  vec3(26.082006942f, 14.210487547f, -2.585604877f);
        offset += bump(key, vec3(121.000000000f, 8.000000000f, -23.000000000f),
                       vec3(0.025000000f, 0.035714286f, 0.038461538f)) *
                  vec3(-2.198525651f, -1.107570036f, -1.364715149f);
        offset += bump(key, vec3(139.000000000f, 25.000000000f, -44.000000000f),
                       vec3(0.020408163f, 0.033333333f, 0.033333333f)) *
                  vec3(-17.105685906f, -6.111695565f, -0.289521144f);
        offset += bump(key, vec3(141.000000000f, -12.000000000f, -38.000000000f),
                       vec3(0.025000000f, 0.038461538f, 0.045454545f)) *
                  vec3(26.004549578f, -6.273269655f, -5.337213245f);
        offset += bump(key, vec3(141.000000000f, 14.000000000f, -38.000000000f),
                       vec3(0.027777778f, 0.050000000f, 0.050000000f)) *
                  vec3(-5.046033674f, -3.074245169f, -2.692784508f);
        offset += bump(key, vec3(111.000000000f, 13.000000000f, -15.000000000f),
                       vec3(0.033333333f, 0.047619048f, 0.058823529f)) *
                  vec3(-9.515721483f, -0.913098094f, 1.012892797f);
        offset += bump(key, vec3(115.000000000f, -13.000000000f, -10.000000000f),
                       vec3(0.017241379f, 0.035714286f, 0.035714286f)) *
                  vec3(10.465886066f, 5.424314685f, 4.424582996f);
        offset += bump(key, vec3(215.000000000f, -26.000000000f, -7.000000000f),
                       vec3(0.016393443f, 0.023255814f, 0.027027027f)) *
                  vec3(-24.614688752f, -4.539153462f, -8.501574771f);
        offset += bump(key, vec3(86.000000000f, -15.000000000f, 31.000000000f),
                       vec3(0.022727273f, 0.041666667f, 0.033333333f)) *
                  vec3(1.784766252f, 2.733246772f, 1.724617450f);
        offset += bump(key, vec3(135.000000000f, -72.000000000f, 63.000000000f),
                       vec3(0.014925373f, 0.016666667f, 0.022727273f)) *
                  vec3(-25.915704024f, -3.014155625f, -21.779467542f);
        offset += bump(key, vec3(186.000000000f, -118.000000000f, 48.000000000f),
                       vec3(0.013698630f, 0.012048193f, 0.020000000f)) *
                  vec3(-1.565262972f, -12.477404615f, 7.488077744f);
        vec2 p = uv * 2.0f - vec2(1.0f);
        F spatial = roundedMin(0.79f, p.x * p.x + 0.14f * p.y * p.y, .145f);
        F sel = smoothstep(-21.0f, 9.0f, key.b) * (1.0f - smoothstep(24.0f, 62.0f, key.b));
        F edge = spatial * smoothstep(0.0f, 79.0f, y) * (1.0f - 0.9f * smoothstep(107.0f, 230.0f, y)) *
                 (0.33f + 0.67f * sel);
        vec3 adjusted = vec3(0.637f * y) + 0.84f * (rgb - vec3(y));
        adjusted += smoothstep(2.0f, 56.0f, y) * offset;
        adjusted += edge * vec3(-36.994082480f, -20.826105728f, -22.227253335f);
        vec3 result = mix(c, clamp(adjusted / 255.0f, 0.0f, 1.0f), adjustment.r);
        result *= 1.0f + adjustment.g;
        result *= 1.0f + adjustment.b * smoothstep(0.04f, 0.98f, dot(p * p, vec2(0.64f, 0.36f)));
        return clamp(result, 0.0f, 1.0f);
    }
    // Night calibration uses the original 8-bit view as its input.

    F sqr(F v) { return v * v; }
    F basis(vec3 diff, vec2 pos) {
        vec3 n = diff / vec3(21.0f, 11.0f, 17.0f);
        vec2 p = pos / vec2(0.36f, 0.56f);
        return 13.0f * exp(-0.5f * (dot(n, n) + dot(p, p)));
    }

    vec3 abend(vec3 inputColor, vec2 uv) {
        // Match round-to-even conversion at half-integer channel values.
        vec3 raw = inputColor * 255.0f;
        vec3 c = vec3(fold(raw.r), fold(raw.g), fold(raw.b));
        F Y = dot(c, lum);
        F R = c.r - c.g, B = c.b - c.g;
        vec2 xy = uv * 2.0f - 1.0f;
        F r2 = min(0.95f, dot(xy * xy, vec2(0.64f, 0.36f)));
        F h = 1.84f * Y - 43.0f;
        h = selectLT(h, 32.f, 32.f * exp((h - 32.f) / 32.f), h);
        h = selectLT(192.f, h, 255.f - 63.f * exp((192.f - h) / 63.f), h);
        h = mix(h, 255.0f, smoothstep(180.0f, 240.0f, Y));
        F sat = 1.0f - smoothstep(138.0f, 208.0f, Y);
        F fade = smoothstep(4.0f, 48.0f, Y) * (1.0f - smoothstep(128.0f, 176.0f, Y));
        vec3 t = vec3(h, sat * (1.22f * R + 3.0f - 6.0f * r2), sat * (0.70f * B + 3.0f - 15.0f * r2));
        if (anyPositive(fade)) {
            F l = (Y - 81.0f) / 31.0f, a = clamp(R / 12.0f, -2.0f, 2.0f), b = clamp(B / 22.0f, -2.0f, 2.0f);
            F s = r2 - 0.33f, z = xy.y;
            vec3 col = vec3(Y, R, B);

            const F yy = Y - 90.f;
            F dist = -.72134752044f *
                     (sqr(yy / 21.f) + sqr(R / 11.f) + sqr(B / 17.f) + sqr(r2 / .36f) + sqr(z / .56f));
            auto centre = [&](vec3 c, vec2 p) {
                F x = c.r - 90.f;
                F e = dist +
                      1.44269504089f * (yy * (x / (21.f * 21.f)) + R * (c.g / 121.f) + B * (c.b / 289.f) +
                                        r2 * (p.x / (.36f * .36f)) + z * (p.y / (.56f * .56f)));
                F base = -.72134752044f * (sqr(x / 21.f) + sqr(c.g / 11.f) + sqr(c.b / 17.f) +
                                           sqr(p.x / .36f) + sqr(p.y / .56f));
                return 13.f * fastPower(e + base);
            };

            vec3 delta = vec3(0.0f);
            delta += (12.0f) * vec3(-1.57384356596258f, -0.1397954238333958f, 1.088761017645775f);
            delta += (9.0f * l) * vec3(-0.1978147531575543f, -0.1752410976866998f, 0.4869898841273981f);
            delta += (3.0f * a) * vec3(-0.2207664926139885f, 0.8206621033858826f, -1.459033050971319f);
            delta += (4.0f * b) * vec3(0.07969471538498103f, -0.03800670668482194f, 0.4932888682130534f);
            delta += (21.0f * s) * vec3(-0.2245308716538676f, -0.4410717636406798f, -0.8855336081752168f);
            delta += (7.0f * z) * vec3(0.004319137684416577f, -0.4045219397137653f, 1.030580855685649f);
            delta += (5.0f * z * l) * vec3(-0.0289642781690052f, -0.1226607440521818f, 1.353621385879755f);
            delta += (5.0f * z * b) * vec3(1.799327745695661f, 0.1539071996497067f, -0.447715373544273f);
            delta += (6.0f * z * s) * vec3(0.849525576566086f, -0.1244436561460932f, 0.8601816295713111f);
            delta += (8.0f * l * s) * vec3(-0.45318787065139f, -0.5256120573406644f, 0.8376795899176245f);
            delta += (6.0f * a * s) * vec3(-0.3075506033987033f, -0.2411624651918148f, 0.4460205284093101f);
            delta += (6.0f * b * s) * vec3(-0.7060448890878368f, -0.2614576712060983f, 0.4286300121134483f);
            delta += (centre(vec3(59.0f, 0.0f, 9.0f), vec2(0.03f, 0.0f))) *
                     vec3(0.3657186510147907f, -0.3072092418114536f, -0.5533121746322184f);
            delta += (centre(vec3(66.0f, -4.0f, 4.0f), vec2(0.13f, -0.09f))) *
                     vec3(1.646828287906936f, -0.416417310906654f, -0.9397160951498807f);
            delta += (centre(vec3(70.0f, 0.0f, 13.0f), vec2(0.4f, -0.54f))) *
                     vec3(-0.7765602130095657f, -0.2272126290544615f, -0.2387632162467852f);
            delta += (centre(vec3(95.0f, 1.0f, -7.0f), vec2(0.6f, -0.52f))) *
                     vec3(0.3342915246779193f, 0.2573670860429523f, -1.592234477021309f);
            delta += (centre(vec3(100.0f, 0.0f, -6.0f), vec2(0.43f, -0.23f))) *
                     vec3(1.30009554258055f, 0.3461506718063445f, -1.74013758972285f);
            delta += (centre(vec3(79.0f, 3.0f, 2.0f), vec2(0.4f, 0.15f))) *
                     vec3(0.6577839547061696f, 1.218467194589673f, -1.441481096568588f);
            delta += (centre(vec3(80.0f, 6.0f, 0.0f), vec2(0.4f, 0.17f))) *
                     vec3(0.5203408396410103f, 1.240693052078423f, -1.547605920011735f);
            delta += (centre(vec3(89.0f, 0.0f, -15.0f), vec2(0.08f, 0.51f))) *
                     vec3(-2.278052338213636f, -1.16489528792456f, 0.06658127993712694f);
            delta += (centre(vec3(83.0f, -4.0f, -5.0f), vec2(0.28f, 0.36f))) *
                     vec3(0.5066975174883516f, 0.530833115922314f, -0.5161673436332167f);
            delta += (centre(vec3(120.0f, -11.0f, -24.0f), vec2(0.49f, 0.61f))) *
                     vec3(1.514051456399146f, -0.0157409596509574f, 0.2879145029907145f);
            delta += (centre(vec3(111.0f, -9.0f, -28.0f), vec2(0.03f, 0.24f))) *
                     vec3(-0.7415452208203054f, -0.9310245953287595f, 1.747389754029109f);
            delta += (centre(vec3(83.0f, -7.0f, -7.0f), vec2(0.1f, 0.26f))) *
                     vec3(0.2799702106189145f, -0.1691350297075807f, 0.4614946882782704f);
            delta += (centre(vec3(106.0f, 1.0f, -25.0f), vec2(0.32f, 0.56f))) *
                     vec3(0.5022037565971573f, 0.06970788233259445f, 0.00989007657820202f);
            delta += (centre(vec3(102.0f, -2.0f, -9.0f), vec2(0.59f, 0.22f))) *
                     vec3(1.336663715456212f, -0.1461027776177048f, -0.102402167173429f);
            delta += (centre(vec3(75.0f, 2.0f, -9.0f), vec2(0.04f, -0.15f))) *
                     vec3(0.6704585056622372f, 0.07261979136999645f, -0.1923829853031722f);
            delta += (centre(vec3(120.0f, 6.0f, -27.0f), vec2(0.27f, 0.54f))) *
                     vec3(1.320624337737401f, 1.041358074940967f, -0.8140516303318404f);
            delta += (centre(vec3(104.0f, 7.0f, -17.0f), vec2(0.25f, 0.68f))) *
                     vec3(0.4348389759839343f, 0.08750345505282367f, 0.08953413483383114f);
            delta += (centre(vec3(122.0f, -12.0f, -25.0f), vec2(0.41f, 0.42f))) *
                     vec3(1.586530571929324f, 0.09928599633735233f, -0.05003433382074114f);
            delta += (centre(vec3(107.0f, -13.0f, -18.0f), vec2(0.32f, 0.49f))) *
                     vec3(0.9394972179292254f, -0.3540386444453745f, 0.3726532147795608f);
            delta += (24.0f * smoothstep(-15.0f, 12.0f, R) * smoothstep(1.0f, 30.0f, -B) *
                      exp(-0.5f * sqr((Y - 115.0f) / 23.0f))) *
                     vec3(1.072491999093091f, 1.628937781214872f, -2.041782067368064f);
            delta += (14.0f * smoothstep(-13.0f, 15.0f, R) * smoothstep(2.0f, 27.0f, -B) *
                      exp(-0.5f * sqr((Y - 104.0f) / 16.0f))) *
                     vec3(0.9006056482277826f, 0.3125388783525424f, 0.109579511854472f);
            t += fade * delta;
        }
        F L = t.r;
        F d = (1.0f - smoothstep(46.0f, 77.0f, L)) * smoothstep(12.0f, 46.0f, L);
        F m = smoothstep(122.0f, 170.0f, L) * (1.0f - smoothstep(182.0f, 241.0f, L));
        F warm = smoothstep(8.0f, 41.0f, -t.b);
        F green = smoothstep(3.0f, 16.0f, -R);
        F gold = smoothstep(1.0f, 13.0f, t.g) * smoothstep(1.0f, 29.0f, -t.b);
        t.r += m * 5.0f - 6.0f * d + 0.6f * gold;
        t.b += 6.0f * d - 3.0f * warm + 0.5f * m;
        t.g += -0.9f * (1.0f - d) - 1.4f * warm + 1.2f * d + 1.2f * green + 1.5f * gold * m;
        F g = clamp(t.r, 0.0f, 255.0f) - 0.2126f * t.g - 0.0722f * t.b;
        return clamp(vec3(g + t.g, g, g + t.b) / 255.0f, 0.0f, 1.0f);
    }

    // The bright-light profile retains detail in
    // high values. Lift its midtones gently and keep the original hue in lights.
    vec3 brighterRoom(vec3 old, vec2 uv) {
        vec3 fitted = matchFront(old, uv);
        F Y = dot(old, lum);
        F y0 = dot(fitted, lum);
        F knee = smoothstep(.35f, .97f, Y);
        F y = mix(y0, Y, .31f + .255f * knee);
        vec3 d = mix(fitted - vec3(y0), old - vec3(Y), .24f + .25f * knee);
        // Reduce green casts only in nearly neutral highlights.
        F green = max(0.0f, d.g - max(d.r, d.b));
        F muted = 1.0f - smoothstep(.12f, .34f, max(d.r, max(d.g, d.b)) - min(d.r, min(d.g, d.b)));
        d -= green * knee * muted * .88f * (vec3(0.f, 1.f, 0.f) - vec3(lum.g));
        d *= 1.0f - .17f * knee;
        // Manual trim is restricted to this branch. Roll off before clipping.
        F gain = 1.f;
        F k = gain / (1.0f + max(0.0f, gain - 1.0f) * y);
        y *= k;
        d *= k;
        F hi = max(max(d.r, d.g), d.b);
        F lo = min(min(d.r, d.g), d.b);
        F f = min(1.f, min((1.f - y) / max(hi, .00001f), y / max(-lo, .00001f)));
        return clamp(vec3(y) + f * d, 0.f, 1.f);
    }

    // Integral of a rising linear ramp over [0, width]. Continuous slope at both ends.
    F shoulder(F x, F width) {
        F a = clamp(x, 0.0f, width);
        return max(0.0f, x - width) + a * a / (2.0f * width);
    }

    vec3 protectLights(vec3 c) {
        // All three panes share exactly the same automatic base colour and trim.
        F amount = highlightStrength;
        F y = 255.0f * dot(c, lum);
        if (!anyPositive(y - 120.f))
            return c;

        // The slope decreases gently over 120–144, then recovers over
        // 175–215 so differences in light surfaces and point lights survive.
        // Even at 100% the minimum slope is 0.125f. No hard white ceiling.
        F loss = shoulder(y - 120.0f, 24.0f) - shoulder(y - 175.0f, 40.0f);
        return c * (1.0f - 0.875f * amount * loss / max(y, 1.0f));
    }

    // The meter and the reference pane use exactly the same protected colour.
    // Limit the correction to the direction of the measured chroma drift.
    vec3 balanceEdges(vec3 c, vec2 uv) {

        F amount = edgeAmount;
        vec2 p = abs(2.0f * uv - 1.0f);
        F hor = smoothstep(.14f, 1.f, p.x);
        F vert = smoothstep(.24f, 1.0f, p.y);

        vec2 lateral = mix(pair(2), mix(pair(0), pair(4), step(.5f, uv.y)), smoothstep(.0f, .91f, p.y));
        lateral *= 1.0f + .01f * pair(8) * clamp((uv.x - .5f) * 3.0f, -1.0f, 1.0f);
        vec2 shift = hor * lateral + vert * (1.0f - .85f * hor) * pair(6);
        if (!anyPositive(max(abs(shift.x), abs(shift.y))))
            return c;
        vec2 chroma = 255.0f * (vec2(c.r - c.g, c.b - c.g));
        F span = max(max(abs(chroma.x), abs(chroma.y)), abs(chroma.x - chroma.y));
        F l = dot(c, lum);
        F mask = smoothstep(.03f, .14f, l) * (1.0f - smoothstep(82.0f, 133.0f, span));
        vec2 corr = sign(shift) * limitCast(1.16f * abs(shift), .90f * max(vec2(0.0f), sign(shift) * chroma));
        corr *= mask * amount / 255.0f;
        vec3 delta = vec3(corr.x, 0.0f, corr.y);
        delta -= vec3(dot(delta, lum));
        // Shorten the correction vector before any channel leaves gamut.
        vec3 room = mix(vec3(1.0f) - c, c, step(vec3(0.0f), delta));
        vec3 scale = room / max(abs(delta), vec3(.000001f));
        F f = min(1.0f, min(scale.r, min(scale.g, scale.b)));
        return c - f * delta;
    }

    // The paper branch takes all its luma, including fine strokes, from
    // the unmodified app. Correct only smooth chroma variations.
    vec3 paperColor(vec3 app, vec2 uv) {

        vec2 p = uv * 2.f - 1.f;
        vec2 biasField = paper(0) + p.x * paper(2) + p.y * paper(4) + p.x * p.x * paper(6) +
                         p.x * p.y * paper(8) + p.y * p.y * paper(10);
        biasField = clamp(biasField, vec2(-24.f, -42.f), vec2(24.f, 53.f));
        F y = dot(app, lum);
        vec2 c = (vec2(app.r - app.g, app.b - app.g)) * 255.f;
        // Dark colours near the page often belong to objects outside it.
        // Avoid imposing a negative estimate there and reduce the blue haze.
        F lit = smoothstep(.34f, .62f, y);
        vec2 safe = sign(biasField) * min(abs(biasField), max(vec2(0.f), sign(biasField) * c));
        vec2 adjust = mix(safe, biasField, lit * .96f);
        F edge = smoothstep(.14f, .94f, -roundedMin(-abs(p.x), -abs(p.y), .16f));
        F violet = smoothstep(8.f, 40.f, c.y) * smoothstep(-7.f, 8.f, c.x);
        F strength = mix(.28f, .80f, edge) * violet * (1.f - lit);
        adjust.y += strength * max(0.f, c.y - adjust.y);
        adjust.x += strength * .63f * max(0.f, c.x - adjust.x);
        // Keep blue handwriting and red print distinct from the paper.
        F span = max(abs(c.x - c.y), max(abs(c.x), abs(c.y)));
        adjust *= paperStrength * (1.f - .85f * smoothstep(63.f, 114.f, span)) * smoothstep(.035f, .18f, y);
        vec3 delta = vec3(adjust.x, 0.f, adjust.y) / 255.f;
        delta -= vec3(dot(delta, lum));
        vec3 room = mix(vec3(1.f) - app, app, step(vec3(0.f), delta));
        vec3 bound = room / max(abs(delta), vec3(.000001f));
        return app - delta * min(1.f, min(bound.r, min(bound.g, bound.b)));
    }

    vec3 protectedColor(vec3 fav, vec2 uv) {
        vec3 base = variant(fav, uv);
        if (data.bright <= 0.f)
            return protectLights(abend(base, uv));
        if (data.bright >= 1.f)
            return protectLights(brighterRoom(base, uv));
        return protectLights(mix(abend(base, uv), brighterRoom(base, uv), data.bright));
    }
    vec3 color(vec3 fav, vec3 app, vec2 uv) {
        if (data.blend >= 1.f)
            return paperColor(app, uv);
        vec3 result = balanceEdges(protectedColor(fav, uv), uv);
        if (data.blend <= 0.f)
            return result;
        return mix(result, paperColor(app, uv), data.blend);
    }
};
using I = __m512i;
inline I idx(int a) { return _mm512_set1_epi32(a); }
inline I readInt(const int *t, I indices) { return _mm512_i32gather_epi32(indices, t, 4); }
inline F lanes() {
    return _mm512_setr_ps(.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f, 8.5f, 9.5f, 10.5f, 11.5f, 12.5f,
                          13.5f, 14.5f, 15.5f);
}
inline I packed(vec3 c, bool rgb) {
    auto byte = [](F a) { return _mm512_cvtps_epi32((clamp(a, 0.f, 1.f) * 255.f).v); };
    if (!rgb)
        std::swap(c.r, c.b);
    return byte(c.r) | _mm512_slli_epi32(byte(c.g), 8) | _mm512_slli_epi32(byte(c.b), 16) | idx(0xff000000);
}
inline vec3 corrected(vec3 q, F shade, F ratio) {
    F top = max(q.r, max(q.g, q.b));
    F excess = max(0.f, shade * top - 225.f);
    F safe = max(1.f, (225.f + 30.f * excess / (30.f + excess)) / max(1.f, top));
    F k = 1.f + (selectLT(0.f, excess, safe, shade) - 1.f) * ratio;
    F dark = max(0.f, 1.f - top * k * (1.f / 255.f));
    k *= 1.f - .5f * dark * dark;
    auto finish = [&](F value, float gain) -> F {
        return F(_mm512_floor_ps(clamp(value * k * gain + .5f, 0.f, 255.f).v)) * (1.f / 255.f);
    };
    return vec3(finish(q.r, .94f), finish(q.g, .97f), finish(q.b, .98f));
}
inline vec3 calibrated(const Tables &t, I pixel, F shade, F ratio, bool rgb) {
    I a = pixel & idx(255), b = _mm512_srli_epi32(pixel, 8) & idx(255),
      c = _mm512_srli_epi32(pixel, 16) & idx(255);
    auto channel = [&](int k) -> F {
        I x = _mm512_add_epi32(_mm512_add_epi32(readInt(t.col[0][k], a), readInt(t.col[1][k], b)),
                               readInt(t.col[2][k], c));
        return _mm512_cvtepi32_ps(readInt(t.gamma, _mm512_max_epi32(idx(0), _mm512_min_epi32(x, idx(255)))));
    };
    vec3 q(channel(0), channel(1), channel(2));
    if (!rgb)
        std::swap(q.r, q.b);
    return corrected(q, shade, ratio);
}
#include "fast.inc"
}
#include "bayer.inc"
void meterRow(const Inputs &ref, const float *planar, uint8_t *dst, int y) {
    Profile profile{ref};
    constexpr int width = 144;
    for (int x = 0; x < width; x += 16) {
        vec2 uv((lanes() + float(x)) * (1.f / 144.f), (y + .5f) / 108.f);
        vec3 c(_mm512_loadu_ps(planar + x), _mm512_loadu_ps(planar + x + width),
               _mm512_loadu_ps(planar + x + 2 * width));
        _mm512_storeu_si512(dst + 4 * x, packed(profile.protectedColor(c, uv), true));
    }
}
void renderRows(const Inputs &ref, const uint8_t *in, uint8_t *out, int first, int last) {
    Profile profile{ref};
    const int stride = ref.stride, w = ref.width, h = ref.height, bytes = ref.bytes;
    const I colX = _mm512_setr_epi32(0, 3, 6, 9, 12, 15, 18, 21, 24, 27, 30, 33, 36, 39, 42, 45);
    constexpr unsigned long long maskRGB = 0x7777777777777777ull;
    // A row outside the meters needs only the tables actually used for the
    // current blend. Scratch space belongs to this worker and stays in L1.
    alignas(64) uint8_t lineFav[4 * 2560], lineApp[4 * 2560];
    for (int y = first; y < last; y++) {
        const uint8_t *favLine = nullptr, *appLine = nullptr;
        if (ref.fast) {
            const auto used = ref.meterRows[y / 2];
            const bool needFav = ref.blend < 1.f && !(used & Inputs::FavoriteRows);
            const bool needApp = ref.blend > 0.f && !(used & Inputs::PaperRows);
            if (needFav || needApp)
                developRow(ref, in, y, needFav ? lineFav : nullptr, needApp ? lineApp : nullptr);
            favLine = needFav ? lineFav : ref.fullFav.data() + 4 * y * w;
            appLine = needApp ? lineApp : ref.fullApp.data() + 4 * y * w;
        }
        float dy = 360.f * (y + .5f) / h - 180.f;
        const Vertical weights(dy);
        const F ratio = .46f * (1.f - 6.f * dy / 9000);
        const uint8_t *src = in + size_t(y) * stride;
        uint8_t *dst = out + size_t(y) * stride;
        for (int x = 0; x < w; x += 16, src += 16 * bytes, dst += 16 * bytes) {
            int n = std::min(16, w - x);
            __mmask16 mask = (1u << n) - 1;
            const auto part = maskRGB >> (4 * (16 - n));
            vec3 fav(0.f), app(0.f);
            if (ref.fast) {
                F shade = shading(ref.columns.data() + x, w, weights);
                auto pixel = [&](const uint8_t *src) {
                    return corrected(rgbBytes(_mm512_loadu_si512(src + 4 * x)), shade, ratio);
                };
                if (ref.blend < 1.f)
                    fav = pixel(favLine);
                if (ref.blend > 0.f)
                    app = pixel(appLine);
            } else {
                I raw = bytes == 4 ? _mm512_maskz_loadu_epi32(mask, src)
                                   : _mm512_maskz_expandloadu_epi8(part, src);
                const float *col = ref.cols + 3 * x;
                F lo(_mm512_mask_i32gather_ps(_mm512_setzero_ps(), mask, colX, col, 4));
                F hi(_mm512_mask_i32gather_ps(_mm512_setzero_ps(), mask, colX, col + 1, 4));
                F inner(_mm512_mask_i32gather_ps(_mm512_setzero_ps(), mask, colX, col + 2, 4));
                F shade = weights(lo, hi, inner);
                if (ref.blend < 1.f)
                    fav = calibrated(ref.favorite, raw, shade, ratio, ref.rgb);
                if (ref.blend > 0.f)
                    app = calibrated(ref.app, raw, shade, ratio, ref.rgb);
            }
            vec2 uv((lanes() + float(x)) * (1.f / w), (y + .5f) / h);
            auto ans = packed(profile.color(fav, app, uv), ref.rgb);
            if (bytes == 4)
                _mm512_mask_storeu_epi32(dst, mask, ans);
            else
                _mm512_mask_compressstoreu_epi8(dst, part, ans);
        }
    }
}
}
