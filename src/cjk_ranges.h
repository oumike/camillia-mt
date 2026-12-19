// SPDX-License-Identifier: GPL-3.0-or-later
// Which code points the Chinese fallback font (src/cjk_font.cpp) answers for,
// and how many glyphs its cache holds. Kept free of LVGL so the host tests
// can check it.
#pragma once
#include <stddef.h>
#include <stdint.h>

// CJK Unified Ideographs, CJK Symbols and Punctuation, and fullwidth ASCII
// forms. Dashes, curly quotes, ellipsis and the middle dot stay with the
// Latin faces, which already draw them.
inline bool cjkProxyClaims(uint32_t cp) {
    return (cp >= 0x4E00 && cp <= 0x9FFF) ||
           (cp >= 0x3000 && cp <= 0x303F) ||
           (cp >= 0xFF01 && cp <= 0xFF5E);
}

// Glyphs per tiny_ttf cache: an A8 bitmap is about px*px bytes, plus ~110
// bytes of cache entry overhead. Never fewer than 4, so a line still renders.
inline uint32_t cjkCacheGlyphs(int32_t px, size_t budgetBytes) {
    const size_t per = (size_t)px * (size_t)px + 110;
    const size_t n = budgetBytes / per;
    return n < 4 ? 4u : (uint32_t)n;
}
