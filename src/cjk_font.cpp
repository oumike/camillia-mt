// SPDX-License-Identifier: GPL-3.0-or-later
// Chinese fallback faces (issue #187). See cjk_font.h for the design.
#include <Arduino.h>
#include <lvgl.h>
#include "cjk_font.h"
#include "cjk_ranges.h"
#include "config.h"

#if CJK_FONT_ENABLED && LV_USE_TINY_TTF
#define CJK_ACTIVE 1
#include "fonts/cjk_font.h"   // kCjkFontData / kCjkFontDataLen (flash)
#else
#define CJK_ACTIVE 0
#endif

namespace {

// Per-size state, reached only through the proxy's user_data, so it is the
// same whichever copy of a face (emojiFontInit() copies them) LVGL walks.
struct CjkSlot {
    int32_t px;
    lv_font_t *ttf;   // lazily created tiny_ttf instance, never freed
    bool failed;      // creation failed once: answer nothing from now on
};

// Glyph cache per instance, in bytes of LVGL pool: the smaller budget on the
// Heltec V4/R8's 512 KB pool, the emoji-scale one on the 2 MB pools.
#if defined(DEVICE_HELTEC_V4_EXPANSION)
constexpr size_t kCjkCacheBytes = 4096;
#else
constexpr size_t kCjkCacheBytes = 16384;
#endif

bool cjkGetGlyphDsc(const lv_font_t *font, lv_font_glyph_dsc_t *dsc,
                    uint32_t letter, uint32_t letter_next) {
    (void)letter_next;
#if CJK_ACTIVE
    if (!cjkProxyClaims(letter)) return false;
    CjkSlot *slot = (CjkSlot *)font->user_data;
    if (!slot || slot->failed) return false;
    if (!slot->ttf) {
        const uint32_t glyphs = cjkCacheGlyphs(slot->px, kCjkCacheBytes);
        slot->ttf = lv_tiny_ttf_create_data_ex((const void *)kCjkFontData,
                                               (size_t)kCjkFontDataLen,
                                               slot->px, LV_FONT_KERNING_NONE,
                                               glyphs);
        if (!slot->ttf) {
            slot->failed = true;
            Serial.printf("[cjk] px=%d tiny_ttf create FAILED "
                          "(LVGL pool exhausted?)\n", (int)slot->px);
            return false;
        }
        Serial.printf("[cjk] px=%d instance ready (cache %u glyphs, "
                      "~%u bytes of LVGL pool)\n", (int)slot->px,
                      (unsigned)glyphs,
                      (unsigned)(glyphs * ((size_t)slot->px * slot->px + 110)));
    }
    return slot->ttf->get_glyph_dsc(slot->ttf, dsc, letter, 0);
#else
    (void)font; (void)dsc; (void)letter;
    return false;
#endif
}

// LVGL hands back the descriptor with resolved_font = the proxy. tiny_ttf
// reads its own dsc and line height through resolved_font, so point that at
// the instance for the call and put it back after. The cache entry tiny_ttf
// stores in g_dsc stays: release needs it.
const void *cjkGetGlyphBitmap(lv_font_glyph_dsc_t *g_dsc, lv_draw_buf_t *buf) {
    const lv_font_t *proxy = g_dsc->resolved_font;
    CjkSlot *slot = proxy ? (CjkSlot *)proxy->user_data : nullptr;
    if (!slot || !slot->ttf) return nullptr;
    g_dsc->resolved_font = slot->ttf;
    const void *bmp = slot->ttf->get_glyph_bitmap(g_dsc, buf);
    g_dsc->resolved_font = proxy;
    return bmp;
}

void cjkReleaseGlyph(const lv_font_t *font, lv_font_glyph_dsc_t *g_dsc) {
    CjkSlot *slot = font ? (CjkSlot *)font->user_data : nullptr;
    if (slot && slot->ttf && slot->ttf->release_glyph)
        slot->ttf->release_glyph(slot->ttf, g_dsc);
}

}  // namespace

// One proxy per generated text size. line_height/base_line are Montserrat
// <N>'s (src/fonts/latin/); LVGL positions glyphs by the base face's metrics,
// so these only bound the glyph's area. Constant-initialized: the generated
// const faces point at them.
#define CJK_PROXY(N, LH, BL)                                               \
    static CjkSlot s_cjkSlot##N = { N, nullptr, false };                   \
    extern "C" const lv_font_t camillia_cjk_fallback_##N = {               \
        .get_glyph_dsc = cjkGetGlyphDsc,                                   \
        .get_glyph_bitmap = cjkGetGlyphBitmap,                             \
        .release_glyph = cjkReleaseGlyph,                                  \
        .line_height = LH,                                                 \
        .base_line = BL,                                                   \
        .subpx = LV_FONT_SUBPX_NONE,                                       \
        .kerning = LV_FONT_KERNING_NONE,                                   \
        .static_bitmap = 0,                                                \
        .underline_position = -1,                                          \
        .underline_thickness = 1,                                          \
        .dsc = nullptr,                                                    \
        .fallback = nullptr,                                               \
        .user_data = &s_cjkSlot##N,                                        \
    };

CJK_PROXY(8, 10, 2)
CJK_PROXY(10, 11, 2)
CJK_PROXY(12, 15, 3)
CJK_PROXY(14, 16, 3)
CJK_PROXY(16, 18, 3)
CJK_PROXY(18, 21, 4)
CJK_PROXY(20, 22, 4)
CJK_PROXY(24, 27, 5)
CJK_PROXY(28, 30, 5)
CJK_PROXY(32, 35, 6)
CJK_PROXY(36, 40, 7)
CJK_PROXY(40, 44, 8)
CJK_PROXY(48, 52, 9)

void cjkFontInit() {
#if CJK_ACTIVE
    Serial.printf("[cjk] font linked: %u bytes\n", (unsigned)kCjkFontDataLen);
#else
    Serial.println("[cjk] disabled on this board");
#endif
}
