# Chinese text rendering (issue #187, phase 1) — design

## Intent

Issue #187 asks for more UI languages, Chinese first. Translations are not the
blocker: 22 languages already ship through `TR()` and `lang/*.lang`. The
blocker is glyphs. Every UI face (Montserrat in `src/fonts/latin/`, Terminus in
`src/fonts/eink/`) carries Latin only, so a received Chinese message, channel
name or node name draws as missing-glyph boxes today.

Phase 1 makes Simplified Chinese text **draw** wherever text is drawn, so
received Chinese content is readable now and a Chinese UI translation (phase 2,
`LANG_ZH` + `lang/zh.lang`) becomes a pure translation job.

## Goals

- Simplified Chinese characters render in every label, at every font size, on
  the in-scope boards: messages, channel names, node names, previews, and any
  UI string.
- No visible change for Latin text: line heights, baselines and layouts stay
  exactly as they are.
- Zero LVGL-pool cost on a device that never shows Chinese.

## Non-goals

- UI translation into Chinese (phase 2).
- Typing Chinese / pinyin input (phase 3, separate ticket).
- Traditional Chinese, Japanese, Korean (the same mechanism can carry them later
  with their own character sets).
- P4-AMOLED (`p4-amoled-sx1262`, `p4-amoled-lr2021`) and `tanmatsu`: not enough
  app-slot space (0.96–1.2 MB free against a 1.1 MB font). A later phase can load
  the font from their LittleFS partition.
- `cardputer-cap` (English-only, `I18N_ENABLED=0`).
- CardputerZero (Linux): out of scope for this phase; it must keep building.

## Anti-goals

- Any layout shift in Latin text on any board.
- A boot-time pool spike, or a board running short of LVGL pool, because of
  fonts nobody is using.
- Pushing any in-scope board's app image so close to its slot that the next
  feature cannot fit (keep ≥ 400 KB free).

## Constraints (measured)

- Font: **Noto Sans SC** (SIL OFL 1.1), Google Fonts variable `NotoSansSC[wght].ttf`
  (glyf outlines, which `stb_truetype_htcw` in `lv_tiny_ttf` reads), instanced at
  wght=400, subset to **GB2312 level 1 (3,755 characters)** plus CJK
  punctuation U+3000–303F, fullwidth forms U+FF01–FF5E, and U+2014 U+2026
  U+201C U+201D U+2018 U+2019 U+00B7; hinting, layout tables and vertical metrics
  dropped → **~1.1 MB**.
- App slot sizes: `partitions_16mb*.csv` 0x640000 (6.25 MiB); `partitions_16mb_wio.csv`
  0x600000. v7.1.0 images: S3 boards 4.15–4.94 MB, `wio-tracker-l2` 4.67 MB →
  every in-scope board keeps ≥ 1.2 MB free after the font.
- Readability: crisp at ≥ 12 px, usable but cramped at 10 px (rendered sample).
- LVGL 9.5 already breaks lines between CJK characters (`lv_text.c`, "single
  letter word, usually true for CJK"), so wrapping needs no change.
- LVGL's built-in faces are `const` (often in flash); they cannot be mutated at
  runtime.

## Approaches considered

1. **Scalable TTF via `lv_tiny_ttf` as a fallback font (chosen).** One 1.1 MB
   blob serves every size; mirrors the emoji fallback that already ships
   (`src/emoji_font.cpp`). Costs runtime rasterisation and a per-size glyph
   cache from the LVGL pool, and is a little soft at 10 px.
2. **Pre-rendered LVGL bitmap fonts per size (`lv_font_conv`).** Crisper at small
   sizes and no runtime cost, but ~300–500 KB per size and 13 sizes are in use;
   does not fit.
3. **Load the TTF from LittleFS / SD at runtime.** Saves app space, but most
   in-scope boards (`partitions_16mb.csv`) have no LittleFS partition, it needs a
   separate install step, and OTA would not update it. Kept for P4/Tanmatsu
   later.

The user chose approach 1 with the 3,755-character set on the 16 MB ESP32-S3
boards and the Wio Tracker L2.

## Design

**Font asset.** A new `tools/gen_cjk_font.py` (fontTools) produces
`src/fonts/cjk_font.h` exactly like `tools/gen_emoji_font.py` produces
`src/fonts/emoji_font.h`: a header with `kCjkFontData[]` / `kCjkFontDataLen`, a
comment naming the source, licence and character count. The script records the
upstream font URL and the subset recipe above so the asset is reproducible. The
OFL text goes alongside (`src/fonts/OFL-NotoSansSC.txt`).

**Gate.** A compile-time `CJK_FONT_ENABLED` (in `src/config.h`, next to the other
capability macros) is 1 on: `tdeck`, `tdeck-pro`, `tlora-pager-tft`, `heltec-v4`,
`mesh-deck`, `m9`, `heltec-r8`, `wio-tracker-l2`, `crowpanel-35`, `crowpanel-50`;
0 elsewhere, and 0 whenever `I18N_ENABLED` is 0. When 0, the font data is not
linked and nothing else changes.

**Attaching the fallback without mutating const faces.** The generators
(`tools/gen_latin_fonts.sh`, `tools/gen_eink_fonts.py`) are changed so that the
**last** face in each chain points its `.fallback` at a per-size mutable proxy
face, `camillia_cjk_fallback_<N>`, declared by a new `src/cjk_font.h` and
defined in `src/cjk_font.cpp` (always compiled where the generated fonts are, so
the symbol always resolves):

- Latin Montserrat `<N>`: `.fallback = &camillia_cjk_fallback_<N>` (was NULL).
- E-ink: Montserrat-named Terminus `<N>` keeps `.fallback = &lv_font_eink_symbols_<N>`;
  the symbols face gets `.fallback = &camillia_cjk_fallback_<N>` (was NULL).
- `lv_font_montserrat_bold_12` (both the `src/fonts/` and e-ink copies) likewise.

Only the generator scripts change by hand; the `.c` files are regenerated, and
the diff in them must be the one `.fallback` line (plus header comments).

**The proxy face.** Each `camillia_cjk_fallback_<N>` is an `lv_font_t` whose
`line_height` / `base_line` match the Montserrat face of that size and whose
callbacks:

- `get_glyph_dsc`: return false at once for code points outside the proxy's
  ranges: CJK Unified Ideographs U+4E00–9FFF, CJK punctuation U+3000–303F and
  fullwidth forms U+FF01–FF5E. *(Builder's call, made at design time:)* the
  proxy does **not** claim U+2014, U+2018/2019, U+201C/201D or U+2026. They
  already appear in English text from phone keyboards, and Noto draws them
  full-width, which would visibly change Latin text. They stay in the subset
  for a later fix that adds them to the Montserrat and Terminus generators, and
  stay boxes until then, as they are today. For one inside them, create the `lv_tiny_ttf` instance for this
  size on first need (`lv_tiny_ttf_create_data_ex`, kerning off, glyph cache
  sized like the emoji caches in `emoji_font.cpp`), then delegate the lookup to
  it.
- `get_glyph_bitmap` / `release_glyph`: delegate to the tiny_ttf instance. LVGL
  sets `resolved_font` to the face that answered — the proxy, or a copy of it
  — so the delegation must hand tiny_ttf a descriptor whose `resolved_font` is
  the tiny_ttf face.
- The callbacks find their per-size state through `user_data`, not through the
  face's address, so they keep working on the struct **copies** that
  `emojiFontInit()` makes.
- If the instance cannot be created (pool exhausted) the lookup returns false
  (missing-glyph box, as today), logs `[cjk]` once per size, and does not retry on
  every glyph.
- With `CJK_FONT_ENABLED` 0, `get_glyph_dsc` always returns false.

Lazy creation is what gives "zero pool cost until Chinese appears"; a size that
never shows Chinese never allocates.

**Emoji chain.** `emojiFontInit()` today replaces the base face's fallback with
the emoji face (or, for e-ink, chains emoji after a copy of the symbols face). It
must instead append emoji so that both survive: Montserrat → (symbols) → CJK
proxy → emoji, or emoji before CJK — either order works because the two fonts
share no code points. The chat sizes that use `emojiFont()` must draw both
Chinese and emoji in one string.

**Render size.** *(Builder's call:)* each proxy renders at its base face's
pixel size (not +2 like emoji). A Han glyph at N px stays inside Montserrat N's
line box, so nothing clips; readability at 8–10 px is accepted as cramped and
gets checked on the M9.

**Pool cost.** *(Builder's call:)* one tiny_ttf instance per pixel size, created
lazily and never freed. Worst case is every size in use at once: about 13
instances, each with a cache on the emoji scale. That is about 210 KB with
16 KB caches on the 2 MB-pool boards, or about 55 KB with 4 KB caches on the
512 KB-pool boards (`heltec-v4`, `heltec-r8`), plus a few KB per instance.
That is affordable, so there is no cap and no eviction. If an instance can't be
created, its size shows boxes and logs, as described above.

**Glyph cache budget.** Per-size cache from the LVGL pool, on the same scale as
the emoji caches (`kEmojiCacheBytes`), using the smaller budget on the 512 KB-pool
boards. The boot log prints one `[cjk]` line naming whether the font is
linked and its size; each lazy creation logs the size and cache budget.

**Docs.** `docs/TRANSLATING.md` "Characters" note: Chinese (Simplified, GB2312
level 1) draws on the listed boards. `src/fonts/latin/README.md` and the e-ink
README mention the fallback hook.

## Acceptance

On the M9 (`pio run -e m9`, flashed with the user's go-ahead):

- A received channel message in Chinese (e.g. `你好，今天天气很好。`) shows as
  Chinese characters in the chat view and the channel preview, not boxes.
- A node long name in Chinese shows in the nodes list and as a message sender.
- A message mixing Chinese, Latin and an emoji draws all three.
- English screens look unchanged.
- The boot log shows the `[cjk]` line; no `tiny_ttf create FAILED`.

Build-level, without hardware: every in-scope env builds and its image leaves
≥ 400 KB of its app slot free; `p4-amoled-*`, `tanmatsu`, `cardputer-cap` and the
CardputerZero Linux build still build. Host tests pass. A host test covers the
proxy's code-point range check and the "create once, fail once" behaviour if
that logic can be separated from LVGL.

## Left to the builder

- Exact proxy internals (how delegation rewrites the descriptor), as long as it
  works through the copies `emojiFontInit()` makes.
- Exact cache sizes per board, within the emoji-like budget.
- Whether the e-ink proxies differ from the latin ones (Terminus line metrics).
- Build-source wiring (`build_src_filter` per env, `linux/CMakeLists.txt`) so
  `cjk_font.cpp` compiles wherever the generated fonts do.
