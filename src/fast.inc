// SPDX-License-Identifier: LGPL-2.1-or-later
// Apply the three exact libcamera tables to 64 samples at once. The lookup
// indices stay in registers, including gamma, and signed columns are added
// before clipping. All pack/unpack pairs operate in the same lane order.
inline I lookup8(const uint8_t *t, I x) {
    I l = _mm512_permutex2var_epi8(_mm512_loadu_si512(t), x, _mm512_loadu_si512(t + 64));
    I h = _mm512_permutex2var_epi8(_mm512_loadu_si512(t + 128), x, _mm512_loadu_si512(t + 192));
    return _mm512_mask_blend_epi8(_mm512_movepi8_mask(x), l, h);
}
inline I component(const Tables &t, I a, I b, I c, int k) {
    auto &m = t.split[k];
    I al = lookup8(m[0][0], a), ah = lookup8(m[0][1], a);
    I bl = lookup8(m[1][0], b), bh = lookup8(m[1][1], b);
    I cl = lookup8(m[2][0], c), ch = lookup8(m[2][1], c);
    auto sum = [](I x, I y, I z) { return _mm512_add_epi16(_mm512_add_epi16(x, y), z); };
    I l = sum(_mm512_unpacklo_epi8(al, ah), _mm512_unpacklo_epi8(bl, bh), _mm512_unpacklo_epi8(cl, ch));
    I h = sum(_mm512_unpackhi_epi8(al, ah), _mm512_unpackhi_epi8(bl, bh), _mm512_unpackhi_epi8(cl, ch));
    return lookup8(t.gam, _mm512_packus_epi16(l, h));
}
inline void translate(const Tables &t, I a, I b, I c, bool rgb, uint8_t *dest) {
    I r = component(t, a, b, c, rgb ? 0 : 2), g = component(t, a, b, c, 1),
      v = component(t, a, b, c, rgb ? 2 : 0);
    I rg0 = _mm512_unpacklo_epi8(r, g), rg1 = _mm512_unpackhi_epi8(r, g);
    I bx0 = _mm512_unpacklo_epi8(v, idx(0)), bx1 = _mm512_unpackhi_epi8(v, idx(0));
    _mm512_storeu_si512(dest, _mm512_unpacklo_epi16(rg0, bx0));
    _mm512_storeu_si512(dest + 64, _mm512_unpackhi_epi16(rg0, bx0));
    _mm512_storeu_si512(dest + 128, _mm512_unpacklo_epi16(rg1, bx1));
    _mm512_storeu_si512(dest + 192, _mm512_unpackhi_epi16(rg1, bx1));
}
inline vec3 rgbBytes(I q) {
    auto cvt = [](I a) -> F { return _mm512_cvtepi32_ps(a & idx(255)); };
    return vec3(cvt(q), cvt(_mm512_srli_epi32(q, 8)), cvt(_mm512_srli_epi32(q, 16)));
}
inline I average4(const uint8_t *p, int stride) {
    I a = _mm512_loadu_si512(p), b = _mm512_loadu_si512(p + 64);
    I c = _mm512_loadu_si512(p + stride), d = _mm512_loadu_si512(p + stride + 64);
    auto half = [](I a, I b) {
        I mask = idx(0x00ff00ff);
        I lo = (a & mask) + (b & mask);
        I hi = (_mm512_srli_epi32(a, 8) & idx(255)) + (_mm512_srli_epi32(b, 8) & idx(255));
        return (lo & idx(511)) | _mm512_slli_epi32(hi, 10) | _mm512_slli_epi32(_mm512_srli_epi32(lo, 16), 20);
    };
    I ac = half(a, c), bd = half(b, d);
    I ix = _mm512_setr_epi32(0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30);
    I t = _mm512_permutex2var_epi32(ac, ix, bd) + _mm512_permutex2var_epi32(ac, ix + idx(1), bd);
    t = _mm512_srli_epi32(t + idx(2 + (2 << 10) + (2 << 20)), 2);
    return (t & idx(255)) | (_mm512_srli_epi32(t, 2) & idx(0xff00)) |
           (_mm512_srli_epi32(t, 4) & idx(0xff0000));
}
inline F shading(const float *col, int w, const Vertical &weights) {
    return weights(F(_mm512_loadu_ps(col)), F(_mm512_loadu_ps(col + w)), F(_mm512_loadu_ps(col + 2 * w)));
}
inline void developRow(const Inputs &ref, const uint8_t *src, int i, uint8_t *fav, uint8_t *app) {
    const int w = ref.width, step = ref.bytes;
    const uint8_t *p = src + size_t(i) * ref.stride;
    for (int x = 0; x < w; x += 64, p += step * 64) {
        auto get = [&](int n) {
            return step == 4 ? _mm512_loadu_si512(p + 64 * n)
                             : _mm512_maskz_expandloadu_epi8(0x7777777777777777ull, p + 48 * n);
        };
        I a = get(0), b = get(1), c = get(2), d = get(3);
        auto plane = [&](int s) {
            auto pair = [&](I q) { return _mm512_srli_epi32(q, s) & idx(255); };
            return _mm512_packus_epi16(_mm512_packus_epi32(pair(a), pair(b)),
                                       _mm512_packus_epi32(pair(c), pair(d)));
        };
        I l = plane(0), m = plane(8), r = plane(16);
        if (fav)
            translate(ref.favorite, l, m, r, ref.rgb, fav + 4 * x);
        if (app)
            translate(ref.app, l, m, r, ref.rgb, app + 4 * x);
    }
}
}
void prepareRows(Inputs &ref, const uint8_t *src, int begin, int end) {
    const int w = ref.width;
    for (int y = begin; y < end; y += 2) {
        const auto use = ref.meterRows[y / 2];
        if (!use)
            continue;
        for (int i = y; i < y + 2; i++) {
            const size_t at = 4u * i * w;
            developRow(ref, src, i, (use & Inputs::FavoriteRows) ? ref.fullFav.data() + at : nullptr,
                       (use & Inputs::PaperRows) ? ref.fullApp.data() + at : nullptr);
        }
        float dy = 360.f * (y + .5f) / ref.height - 180.f;
        const Vertical weights(dy);
        const F ratio = .46f * (1.f - 6.f * dy / 9000);
        const float *col = ref.evenCols.data();
        for (int x = 0; x < w / 2; x += 16) {
            F shade = shading(col + x, w / 2, weights);
            auto sample = [&](const std::vector<uint8_t> &full, std::vector<uint8_t> &small) {
                I avg = average4(full.data() + 4 * (y * w + 2 * x), 4 * w);
                auto q = corrected(rgbBytes(avg), shade, ratio);
                _mm512_storeu_si512(small.data() + y * w + 4 * x, packed(q, true));
            };
            if (use & Inputs::FavoriteRows)
                sample(ref.fullFav, ref.smallFav);
            if (use & Inputs::PaperRows)
                sample(ref.fullApp, ref.smallApp);
        }
    }
}
namespace {
