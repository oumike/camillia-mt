// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Simplified Chinese text rendering (issue #187).
//
// Every generated text face (src/fonts/latin/, src/fonts/eink/) ends its
// fallback chain at a const per-size proxy face, camillia_cjk_fallback_<N>,
// defined in cjk_font.cpp. The proxy answers only for CJK ideographs, CJK
// punctuation and fullwidth forms (src/cjk_ranges.h). On first need it creates
// an lv_tiny_ttf instance of its size over the Noto Sans SC subset in
// src/fonts/cjk_font.h and delegates to it, so a size that never shows Chinese
// never spends LVGL pool. Where CJK_FONT_ENABLED (src/config.h) is 0 the
// proxies still exist, answer nothing, and the font data is not linked.

// Logs whether the Chinese font is linked on this board. Call once at boot.
void cjkFontInit();
