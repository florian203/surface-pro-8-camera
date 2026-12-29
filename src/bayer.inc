// SPDX-License-Identifier: LGPL-2.1-or-later
// The same GRBG10 arithmetic as the scalar macros. Read the one-pixel
// margin supplied by the crop, in both orientations. Four 10-bit samples
// fit in a 16-bit lane. Convert to bytes only after the final division.
void bayerRow10(uint8_t *dst, const uint16_t *prev, const uint16_t *curr, const uint16_t *next, int width,
                bool flip, bool blueFirst) {
    const I reverse = _mm512_setr_epi32(15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0);
    for (int x = 0; x < width; x += 32) {
        auto load = [x](const uint16_t *row) { return _mm512_loadu_si512(row + x); };
        auto across = [&](const uint16_t *row) { return _mm512_add_epi16(load(row - 1), load(row + 1)); };
        const I h = across(curr), v = _mm512_add_epi16(load(prev), load(next));
        const I middle = _mm512_srli_epi16(load(curr), 2);
        const I plus = _mm512_srli_epi16(_mm512_add_epi16(h, v), 4);
        const I diag = _mm512_srli_epi16(_mm512_add_epi16(across(prev), across(next)), 4);
        const I up = _mm512_srli_epi16(v, 3), left = _mm512_srli_epi16(h, 3);
        auto alternate = [](I even, I odd) { return _mm512_mask_blend_epi16(0xaaaaaaaau, even, odd); };
        const I b = blueFirst ? alternate(middle, left) : alternate(up, diag);
        const I g = blueFirst ? alternate(plus, middle) : alternate(middle, plus);
        const I r = blueFirst ? alternate(diag, up) : alternate(left, middle);
        auto put = [&](int i, __m256i blue, __m256i green, __m256i red) {
            I pixels = _mm512_cvtepu16_epi32(blue) | _mm512_slli_epi32(_mm512_cvtepu16_epi32(green), 8) |
                       _mm512_slli_epi32(_mm512_cvtepu16_epi32(red), 16) | idx(0xff000000);
            if (flip) {
                i = width - i - 16;
                pixels = _mm512_permutexvar_epi32(reverse, pixels);
            }
            _mm512_storeu_si512(dst + 4 * i, pixels);
        };
        put(x, _mm512_castsi512_si256(b), _mm512_castsi512_si256(g), _mm512_castsi512_si256(r));
        put(x + 16, _mm512_extracti64x4_epi64(b, 1), _mm512_extracti64x4_epi64(g, 1),
            _mm512_extracti64x4_epi64(r, 1));
    }
}
