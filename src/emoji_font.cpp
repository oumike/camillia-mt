#include <Arduino.h>
#include "emoji_font.h"
#include "config.h"
#include "fonts/emoji_font.h"   // kEmojiFontData / kEmojiFontDataLen (flash)
// lvgl.h pulls in src/libs/tiny_ttf/lv_tiny_ttf.h, which declares lv_tiny_ttf_*
// when LV_USE_TINY_TTF is set (see lv_conf.h). emoji_font.h already includes it.

// Text sizes that carry user content (messages, names, previews) and therefore
// need an emoji fallback. Titles/hints/splash faces are omitted deliberately —
// they don't render user text, and each extra instance costs LVGL-pool cache.
namespace {
struct EmojiSlot {
    const lv_font_t *base;     // built-in Montserrat face
    int32_t px;                // tiny_ttf render size to match it
    lv_font_t merged;          // mutable copy of base with fallback attached
    lv_font_t *emoji;          // tiny_ttf instance (owns glyph cache)
    bool ready;
    // Mutable copies of base's own fallback chain (the e-ink symbols face,
    // the Chinese proxy), so emoji can be appended after them.
    lv_font_t chain[2];
};

// The Montserrat sizes chat/DM/node text is actually drawn at (see main_lvgl
// scaledChatFont / kMainScreenFont / kChannelChatFont). montserrat_16 is here
// too because reply previews and some node rows use it.
EmojiSlot s_slots[] = {
#if UI_COORD_SCALE == 2
    // The Tanmatsu's native-resolution UI (src/ui_coord_shim.h): every size
    // main_lvgl.cpp names arrives here doubled (10 -> 20, 24 -> 48, ...), so
    // the slots are the doubled faces, each with its emoji at twice the px.
    { &lv_font_montserrat_16, 20, {}, nullptr, false },
    { &lv_font_montserrat_20, 24, {}, nullptr, false },
    { &lv_font_montserrat_24, 28, {}, nullptr, false },
    { &lv_font_montserrat_28, 32, {}, nullptr, false },
    { &lv_font_montserrat_32, 36, {}, nullptr, false },
    { &lv_font_montserrat_36, 40, {}, nullptr, false },
    { &lv_font_montserrat_40, 44, {}, nullptr, false },
    { &lv_font_montserrat_48, 52, {}, nullptr, false },
#else
#if !(UI_CARDPUTER_COMPACT || defined(DEVICE_TLORA_PAGER_TFT) \
      || defined(DEVICE_TDECK_PRO) || defined(DEVICE_TDISPLAY_P4))
    // Only relative 10 px bases and the CrowPanel draw Small at 8 px.
    { &lv_font_montserrat_8, 10, {}, nullptr, false },
#endif
    { &lv_font_montserrat_10, 12, {}, nullptr, false },
    { &lv_font_montserrat_12, 14, {}, nullptr, false },
    { &lv_font_montserrat_14, 16, {}, nullptr, false },
    { &lv_font_montserrat_16, 18, {}, nullptr, false },
    { &lv_font_montserrat_18, 20, {}, nullptr, false },
#if defined(DEVICE_TDISPLAY_P4) || defined(DEVICE_CROWPANEL_50)
    // The P4's Extra Large chat size, which no other board draws at -- and on
    // the CrowPanel 5", whose UI is drawn a step up (hal/crowpanel_50_fonts.h),
    // what its 18 px text becomes.
    { &lv_font_montserrat_20, 22, {}, nullptr, false },
#endif
#if defined(DEVICE_CROWPANEL) || EMOJI_PICKER_LARGE
    // The CrowPanels' Extra Large chat size, and the emoji tray's cells on
    // every board with the pool for it (EMOJI_PICKER_LARGE, src/config.h).
    { &lv_font_montserrat_24, 26, {}, nullptr, false },
#endif
#if defined(DEVICE_CROWPANEL_50)
    // Its 24 px text a step up: Extra Large chat and the nav bar's icons.
    { &lv_font_montserrat_28, 30, {}, nullptr, false },
#endif
#endif  // UI_COORD_SCALE
};
constexpr int kSlotCount = (int)(sizeof(s_slots) / sizeof(s_slots[0]));

// Per-instance glyph cache budget, in BYTES.
//
// LVGL v9 takes this as a glyph *count*, not a byte budget like v8 did — but a
// count is the wrong thing to hold constant across slots. Each cached entry
// owns a full A8 bitmap of the rendered glyph (lv_draw_buf_create_ex in
// tiny_ttf_draw_data_cache_create_cb), so its cost scales with px²: a 20px
// entry is ~2x a 12px one. A flat count therefore spends far more on the large
// slots than the small ones, and with five instances live it overran the pool —
// stb's own scratch allocations then failed mid-rasterize and tripped its
// out-of-memory assert while scrolling the emoji picker.
//
// So keep expressing the budget in bytes, as v8 did, and derive the count per
// slot below. Every tiny_ttf allocation comes from the LVGL pool, so the
// Cardputer's 96 KB pool sets the ceiling. Emoji are re-rasterized on a cache
// miss — slower on scroll, never a failure — so a small cache is a fine trade.
#if defined(DEVICE_CARDPUTER_LORA_HAT)
constexpr size_t kEmojiCacheBytes = 1536;
#elif UI_COORD_SCALE == 2
// Glyphs four times the area, from a multi-megabyte PSRAM pool.
constexpr size_t kEmojiCacheBytes = 16384;
#else
constexpr size_t kEmojiCacheBytes = 4096;
#endif

// Bitmap bytes plus the lv_draw_buf_t header, LRU node and TLSF block overhead
// that each cache entry drags along.
constexpr size_t kEmojiEntryOverhead = 110;

// Never drop below this: a cache too small to hold the glyphs on one row would
// re-rasterize on every frame of a scroll.
constexpr size_t kEmojiCacheMinGlyphs = 4;

size_t emojiCacheGlyphsFor(int32_t px) {
    const size_t perEntry = (size_t)(px * px) + kEmojiEntryOverhead;
    const size_t n = kEmojiCacheBytes / perEntry;
    return (n < kEmojiCacheMinGlyphs) ? kEmojiCacheMinGlyphs : n;
}

bool s_inited = false;
}

void emojiFontInit() {
#if LV_USE_TINY_TTF
    if (s_inited) return;
    s_inited = true;

    int readyCount = 0;
    size_t budgetTotal = 0;
    for (int i = 0; i < kSlotCount; i++) {
        EmojiSlot &s = s_slots[i];
        const size_t cacheGlyphs = emojiCacheGlyphsFor(s.px);
        budgetTotal += cacheGlyphs * ((size_t)(s.px * s.px) + kEmojiEntryOverhead);
        // Kerning is meaningless between emoji and costs an extra LVGL-pool
        // cache per instance, so it stays off.
        s.emoji = lv_tiny_ttf_create_data_ex((const void *)kEmojiFontData,
                                             (size_t)kEmojiFontDataLen,
                                             s.px, LV_FONT_KERNING_NONE,
                                             cacheGlyphs);
        if (!s.emoji) {
            // Out of pool at boot: leave this size without emoji rather than
            // half-initialize. emojiFont() will return the plain base for it.
            s.ready = false;
            Serial.printf("[emoji] slot %d (px=%d) tiny_ttf create FAILED "
                          "(LVGL pool exhausted?)\n", i, (int)s.px);
            continue;
        }
        // Copy the const base, and the const faces of its fallback chain, into
        // writable faces and append the emoji face at the end: base ->
        // (symbols) -> CJK -> emoji. The copies share the originals' glyph data
        // (pointers), so only the structs are duplicated; the fallback is what
        // LVGL walks for missing glyphs. The T-Deck Pro's Terminus faces carry
        // the LV_SYMBOL_* icons in their first fallback (src/fonts/eink/), and
        // every generated face ends at the Chinese proxy (src/cjk_font.cpp).
        // Emoji goes last because a tiny_ttf miss is not free: each Chinese
        // character looked up in the emoji face would log an LVGL error and
        // evict a cached emoji. The CJK proxy turns non-CJK code points away
        // at once, and works on copies (its state is behind user_data).
        s.merged = *s.base;
        lv_font_t *tail = &s.merged;
        const lv_font_t *f = s.base->fallback;
        const int chainMax = (int)(sizeof(s.chain) / sizeof(s.chain[0]));
        for (int n = 0; f && n < chainMax; n++, f = f->fallback) {
            s.chain[n] = *f;
            tail->fallback = &s.chain[n];
            tail = &s.chain[n];
        }
        // Anything past chainMax (none today) stays after the emoji.
        s.emoji->fallback = f;
        tail->fallback = s.emoji;
        s.ready = true;
        readyCount++;
    }
    Serial.printf("[emoji] init: %d/%d fallback faces ready (font %u bytes, "
                  "glyph cache budget ~%u bytes of LVGL pool)\n",
                  readyCount, kSlotCount, (unsigned)kEmojiFontDataLen,
                  (unsigned)budgetTotal);
#else
    Serial.println("[emoji] LV_USE_TINY_TTF is 0 — emoji fallback disabled");
#endif
}

const lv_font_t *emojiFont(const lv_font_t *base) {
#if LV_USE_TINY_TTF
    if (base) {
        for (int i = 0; i < kSlotCount; i++) {
            if (s_slots[i].base == base) {
                return s_slots[i].ready ? &s_slots[i].merged : base;
            }
        }
    }
#endif
    return base;
}
