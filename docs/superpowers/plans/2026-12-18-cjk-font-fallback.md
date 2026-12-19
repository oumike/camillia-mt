# Chinese Text Rendering (Phase 1) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Simplified Chinese characters draw instead of boxes in every label on the 16 MB ESP32-S3 boards and the Wio Tracker L2.

**Architecture:** A subset Noto Sans SC TTF is compiled in as a byte array. Each generated text face ends its `.fallback` chain at a const per-size proxy face (`camillia_cjk_fallback_<N>`). The proxy claims Han characters and CJK punctuation only, lazily creates an `lv_tiny_ttf` instance for its size, and delegates to it. `emojiFontInit()` is changed to append emoji instead of replacing the chain.

**Tech Stack:** LVGL 9.5 (`lv_tiny_ttf`, `stb_truetype_htcw`), PlatformIO/Arduino, fontTools, lv_font_conv 1.5.3, host tests (`tests/run.sh`).

**Spec:** `docs/superpowers/specs/2026-12-18-cjk-font-fallback-design.md`

## Global Constraints

- Font: Noto Sans SC variable TTF from `https://github.com/google/fonts/raw/main/ofl/notosanssc/NotoSansSC%5Bwght%5D.ttf`, instanced wght=400.
- Subset: GB2312 level 1 (rows 0xB0–0xD7, 3,755 chars) + U+3000–303F + U+FF01–FF5E + U+2014 U+2026 U+201C U+201D U+2018 U+2019 U+00B7; no hinting, no layout features; drop `vhea vmtx BASE STAT gasp prep GDEF GPOS GSUB`. Result ≈1.1 MB.
- Proxy claims **only** U+4E00–9FFF, U+3000–303F, U+FF01–FF5E.
- Render px = the base face's size. One tiny_ttf instance per size, lazy, never freed, kerning off.
- Cache budget bytes: 4096 if `DEVICE_HELTEC_V4_EXPANSION`, else 16384; glyphs = budget / (px² + 110), minimum 4.
- `CJK_FONT_ENABLED` is 1 only for `DEVICE_TDECK`, `DEVICE_TDECK_PRO`, `DEVICE_TLORA_PAGER_TFT`, `DEVICE_HELTEC_V4_EXPANSION` (covers heltec-v4 and heltec-r8), `DEVICE_MESH_DECK`, `DEVICE_M9`, `DEVICE_WIO_TRACKER_L2`, `DEVICE_CROWPANEL_35`, `DEVICE_CROWPANEL_50`, and only when `I18N_ENABLED` is not 0. Otherwise 0, and then the font data is not linked.
- Latin rendering is unchanged: no line_height/base_line edits, no other glyph changes.
- Commits: `git commit -s`, Copilot co-author trailer, on the current branch `next/2026-12-18`. No push, no flash without the user's go-ahead.
- Build locally only `pio run -e m9` (the user's test board); other envs are covered by CI on push.

## Review Focus

1. A mixed string (Chinese + Latin + emoji) in a chat-size label: all three must draw. The emoji chain fix in Task 4 is the risk.
2. T-Deck Pro (e-ink): the chain goes Terminus → symbols → CJK proxy, and A8 glyphs get thresholded to 1 bpp. It must build and must not crash; legibility is not verified in this phase.
3. Pool exhaustion: an instance that fails to create must log once and return false thereafter, with no retry on every glyph and no `stb` assert.
4. The non-CJK envs (`p4-amoled-*`, `tanmatsu`, CardputerZero Linux) must still link, since the generated fonts reference the proxies there too.
5. English text with curly quotes or `…` must stay exactly as today (boxes), not switch to full-width Noto glyphs.

---

### Task 1: Font asset

**Files:**
- Create: `tools/gen_cjk_font.py`, `src/fonts/cjk_font.h`, `src/fonts/OFL-NotoSansSC.txt`

**Interfaces:**
- Produces: `src/fonts/cjk_font.h` with `const uint8_t kCjkFontData[]` and `const unsigned kCjkFontDataLen`, in the same layout as `src/fonts/emoji_font.h`. Include it only from `src/cjk_font.cpp`.

- [ ] **Step 1:** Write `tools/gen_cjk_font.py`. It downloads the font (or takes a local path argument), instances it, builds the GB2312 L1 + punctuation text from Global Constraints, subsets it, and writes the header (banner: source URL, OFL 1.1, character count, byte count). Run it with `~/.platformio/penv/bin/python` (fontTools is installed there).
- [ ] **Step 2:** Run `~/.platformio/penv/bin/python tools/gen_cjk_font.py`.
  Expected: it prints ~3,9xx codepoints and ~1,11x,xxx bytes; `src/fonts/cjk_font.h` exists.
- [ ] **Step 3:** Verify by decoding the header's bytes back into a TTF with fontTools and checking that its cmap contains 你 (U+4F60), 。 (U+3002) and ， (U+FF0C), and has no glyph for U+1F600.
  Expected: three True, one False.
- [ ] **Step 4:** Fetch the OFL text into `src/fonts/OFL-NotoSansSC.txt`, then commit.

### Task 2: Code-point range and cache sizing (host-tested)

**Files:**
- Create: `src/cjk_ranges.h`, `tests/test_cjk_ranges.cpp`, `tests/native/test_cjk_ranges/test_main.cpp`

**Interfaces:**
- Produces: `inline bool cjkProxyClaims(uint32_t cp)` and `inline uint32_t cjkCacheGlyphs(int32_t px, size_t budgetBytes)`. Both are header-only, with no LVGL or Arduino includes.

- [ ] **Step 1:** Write the test, in the `test_m9_key_guard.cpp` style (`test_support.h`, `CHECK`, `return test::report();`).
  - `cjkProxyClaims` is true for 0x4E00, 0x4F60, 0x9FFF, 0x3000, 0x3002, 0x303F, 0xFF01, 0xFF0C, 0xFF5E.
  - It is false for 0x4DFF, 0xA000, 0x2FFF, 0x3040, 0xFF00, 0xFF5F, 0x2014, 0x2026, 0x201C, 0x00B7, 'A', 0x1F600.
  - `cjkCacheGlyphs(14, 16384) == 53`, `cjkCacheGlyphs(10, 4096) == 19`, and `cjkCacheGlyphs(48, 4096) == 4` (the minimum).

  Add the native wrapper by copying `tests/native/test_m9_key_guard/test_main.cpp` with the name changed.
- [ ] **Step 2:** Run `bash tests/run.sh test_cjk_ranges`. Expected: BUILD FAILED (no header).
- [ ] **Step 3:** Implement `src/cjk_ranges.h`.
- [ ] **Step 4:** Run `bash tests/run.sh test_cjk_ranges`. Expected: `ok  N checks, 0 failed`, `1 suite(s), 0 failed`.
- [ ] **Step 5:** Commit.

### Task 3: Proxy faces, gate, generator hook, build wiring

**Files:**
- Create: `src/cjk_font.h`, `src/cjk_font.cpp`
- Modify: `src/config.h` (add `CJK_FONT_ENABLED` near `EMOJI_PICKER_LARGE`), `tools/gen_latin_fonts.sh`, `tools/gen_eink_fonts.py`, `src/fonts/latin/*.c` and `src/fonts/eink/*.c` (regenerated), `src/fonts/lv_font_montserrat_bold_12.c` (its `.fallback`), `platformio.ini`, `linux/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 1 `kCjkFontData`/`kCjkFontDataLen`; Task 2 `cjkProxyClaims`, `cjkCacheGlyphs`.
- Produces:
  - `extern "C" const lv_font_t camillia_cjk_fallback_<N>` for N in {8,10,12,14,16,18,20,24,28,32,36,40,48}, declared in the generated `.c` files with `LV_FONT_DECLARE`.
  - `void cjkFontInit()`, which logs `[cjk] font linked: <bytes> bytes` or `[cjk] disabled on this board`.

- [ ] **Step 1: Proxy.** In `cjk_font.cpp`, each proxy is a const `lv_font_t`:
  - Its `user_data` points to a mutable slot `{int32_t px; lv_font_t *ttf; bool failed;}`.
  - `line_height`/`base_line` are copied from Montserrat N; `static_bitmap = 0`.
  - `get_glyph_dsc`: if `!CJK_FONT_ENABLED || !cjkProxyClaims(letter) || slot->failed`, return false. Otherwise create `slot->ttf` on first use with `lv_tiny_ttf_create_data_ex(kCjkFontData, kCjkFontDataLen, px, LV_FONT_KERNING_NONE, cjkCacheGlyphs(px, budget))`. On NULL, set `failed`, log `[cjk] px=%d tiny_ttf create FAILED` once, and return false. If creation succeeds, return `slot->ttf->get_glyph_dsc(slot->ttf, dsc, letter, 0)`.
  - `get_glyph_bitmap(g_dsc, buf)`: find the slot via `g_dsc->resolved_font->user_data`, set `g_dsc->resolved_font = slot->ttf`, call `slot->ttf->get_glyph_bitmap`, restore the original `resolved_font`, and return the result. The `entry` that tiny_ttf writes into `g_dsc` must stay, because release needs it.
  - `release_glyph(font, g_dsc)`: call `slot->ttf->release_glyph(slot->ttf, g_dsc)` when `slot->ttf`.
  - The slot is reached only through `user_data`, so the struct copies that `emojiFontInit()` makes keep working.
- [ ] **Step 2: Generators.**
  - `gen_latin_fonts.sh`'s Python post-process replaces `.fallback = NULL,` with `.fallback = &camillia_cjk_fallback_<N>,` and inserts `LV_FONT_DECLARE(camillia_cjk_fallback_<N>)` after `#include <lvgl.h>`.
  - `gen_eink_fonts.py`'s `emit_symbols` does the same for `lv_font_eink_symbols_<N>`. The text faces keep `.fallback = &symbols`.
  - Hand-edit `src/fonts/lv_font_montserrat_bold_12.c` the same way with N=12. The e-ink copy is generated by `emit_face`; since its fallback is symbols_12, it needs no change.
- [ ] **Step 3: Regenerate.**
  - Run `tools/gen_latin_fonts.sh`, then `tools/gen_eink_fonts.py <terminus-font-4.49.1 dir>`. Fetch the Terminus source release into `/tmp` if needed.
  - Check: `git diff --stat src/fonts` touches only the generated files, and `git diff src/fonts | grep '^[-+]' | grep -v 'fallback\|LV_FONT_DECLARE(camillia_cjk\|^+++\|^---'` is empty.
  - If regeneration produces other differences, revert it, apply the same two edits to the committed `.c` files with the post-process code itself, and ledger a Ruling.
- [ ] **Step 4: Wiring.**
  - Add `+<cjk_font.cpp>` beside `+<emoji_font.cpp>` in every env's `build_src_filter` that has `+<fonts/latin/>` or `+<fonts/eink/>`, including the p4 and tanmatsu envs. `cardputer-cap` has neither and gets nothing.
  - Add `cjk_font.cpp` to both source lists in `linux/CMakeLists.txt` that have `emoji_font.cpp`.
  - Define `CJK_FONT_ENABLED` per Global Constraints.
  - Call `cjkFontInit()` in `src/main_lvgl.cpp` just before `emojiFontInit()`.
- [ ] **Step 5:** Run `pio run -e m9 > /tmp/m9build.log 2>&1; tail -3 /tmp/m9build.log`. Expected: SUCCESS. Then check that `.pio/build/m9/firmware.bin` is ≤ 6,553,600 − 409,600 bytes (about 5.55 MB at most).
- [ ] **Step 6:** Run `bash tests/run.sh`. Expected: `0 failed`. Then commit.

### Task 4: Emoji chain appends instead of replacing

**Files:**
- Modify: `src/emoji_font.cpp` (`emojiFontInit()`)

**Interfaces:**
- Consumes: the proxy chain from Task 3.

- [ ] **Step 1:** Replace the chaining block with three steps:
  1. `s.merged = *s.base;`
  2. `s.emoji->fallback = s.base->fallback;` (keeps the symbols and CJK fallbacks after emoji)
  3. `s.merged.fallback = s.emoji;`

  Remove `baseFallback` from `EmojiSlot`, and update the comment: the chain is now base → emoji → (symbols) → CJK.
- [ ] **Step 2:** Run `pio run -e m9`. Expected: SUCCESS.
- [ ] **Step 3:** Commit.

### Task 5: Docs

**Files:**
- Modify: `docs/TRANSLATING.md` ("Characters" bullet), `src/fonts/latin/README.md`, `src/fonts/eink/README.md`

- [ ] **Step 1:** TRANSLATING.md gets a sentence after the Characters bullet:

  > Simplified Chinese (GB2312 level 1, 3,755 characters, plus CJK punctuation) draws through a Noto Sans SC fallback on the 16 MB ESP32-S3 boards and the Wio Tracker L2; not on P4-AMOLED, Tanmatsu or Cardputer.

  Each font README gets one line on the `camillia_cjk_fallback_<N>` hook and `tools/gen_cjk_font.py`.
- [ ] **Step 2:** Commit.

## Hardware check (M9, after the user's go-ahead to flash)

1. Flash: `pio run -e m9 -t upload --upload-port /dev/cu.wchusbserial10` (confirm which board is on the port first).
2. On boot, expect `[cjk] font linked: ~1.1M bytes`, and no `tiny_ttf create FAILED`.
3. The user sends `你好，今天天气很好。` plus a mixed `Hi 你好 😀` to a channel from another node, and sets a Chinese long name on a node.
   - Expected: Chinese, Latin and the emoji all draw in the chat view, the preview, the nodes list and the sender name.
   - English screens look unchanged.
