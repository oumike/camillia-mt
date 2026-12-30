# Quick-Settings Panel Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A swipe-down (or key-opened) panel of five icon-only toggle tiles, customizable by long-press, that flips settings exactly the way their Config rows do.

**Architecture:** A pure, host-tested module (`src/quick_toggles.*`) owns the stable toggle ids, the slot rules (defaults, sanitizing, picker candidates, YAML text) and the Chat Server on/off mapping. A new UI fragment (`src/ui/28_quick_settings.inc`) maps each id to its existing `CfgActionId` and getter, draws the panel and picker, and calls the same activation path as a Config row tap (disabled message → confirm → `performCfgAction`). Slots persist as an appended `RhinoConfig` field; icons come from a generated Font Awesome font.

**Tech Stack:** C++ (Arduino/ESP-IDF), LVGL, PlatformIO, Unity native tests, `lv_font_conv@1.5.3` via npx.

**Spec:** `docs/superpowers/specs/2026-12-30-quick-settings-panel-design.md`

## Global Constraints

- Five tiles exactly; defaults in order: WiFi, BT keyboard, GPS, Web Config, MQTT.
- Tiles are icon only (no text); lit = on, dim = off. Names appear only in the picker.
- A tile toggles through the Config row's own code path: same side effects, same save, same notices.
- **MQTT** (and any toggle `cfgActionNeedsConfirm()` says yes to): confirm first, then reboot, exactly as Config does (user's choice, 2026-12-30).
- Chat Server tile: on = Auto or Manual; off stores `CHAT_SERVER_MODE_OFF`; on restores the last non-Off mode seen this boot, else `CHAT_SERVER_MODE_AUTO`.
- Toggle ids are stable numbers written to NVS: append only, never renumber or reuse.
- Append-only `RhinoConfig` change; older blobs keep the defaults. Persistence stays NVS/Preferences.
- Excluded: Licensed mode, debug-log switches, Node ID from public key (identity-sensitive).
- Never opens over the lock screen (`s_lockScreenActive`).
- T-Deck Pro (e-ink): no animation; 1 bpp icon font.
- No web-config editor for the tiles.
- Board-specific code stays behind existing `DEVICE_*` / `HAS_*` gates.
- Never flash. Build only `tdeck` locally unless the user asks; CI builds the rest.

## Review Focus

1. **Saved slot ids from a different board or a newer build** (unknown or unsupported id, or duplicates): each bad slot falls back to its default, or to the first unused supported id if that is also taken or unsupported. Never a blank tile, never a crash. Test: `test_sanitize_*` in Task 1.
2. **A toggle that is disabled right now** (Web Config or MQTT with WiFi off, Chat Server while licensed): the tile draws dimmed with a strike/low opacity, and tapping it shows the Config row's own disabled message. Covered by Task 4 using `activateCfgAction`.
3. **Opening the panel while a Config/confirm modal, compose or lock screen is up:** lock screen is refused, Esc closes the panel first, and a confirm launched from a tile sits above the panel. Manual check, Task 4.
4. **A swipe down that starts mid-screen** (scrolling chat) must not open the panel; only presses starting within `kQuickPanelEdgePx` of the top. Task 4, manual.
5. **Setting changed elsewhere while the panel is open** (web config save, WiFi-off clearing MQTT and Web Config): tiles re-read state on every refresh, so dependent tiles flip together. Task 4 calls `refreshQuickSettings()` after every action and from the existing Config refresh hook.

---

### Task 1: Pure toggle model (`quick_toggles`)

**Files:**
- Create: `src/quick_toggles.h`, `src/quick_toggles.cpp`
- Create: `tests/native/test_quick_toggles/test_quick_toggles.cpp`
- Modify: `platformio.ini`: add `+<quick_toggles.cpp>` next to every existing `+<conv_list.cpp>` line (all firmware envs and `[env:native]`).

**Interfaces:**
- Produces (namespace `qtog`):
  - `enum Id : uint8_t` with these exact values (never renumber):
    `WIFI=0, BT_KBD=1, GPS=2, WEB_CONFIG=3, MQTT=4, CHAT_SERVER=5, SHARE_LOCATION=6, LOCK_SCREEN=7, NAV_BAR=8, KB_BLINK=9, SPELL_CHECK=10, WARDRIVE=11, NEIGHBOR_INFO=12, NEIGHBOR_LORA=13, ARCHIVE_NODES=14, SHOW_ARCHIVED=15, SPLASH_MELODY=16, INVERT_SCROLL=17, CHAT_COLORS=18, GLOBAL_CHAT=19, POWER_SAVING=20, TEL_DEVICE=21, TEL_ENV=22, AUTO_FAVORITE=23, OTA_BOOT_CHECK=24, OTA_AUTO_UPDATE=25, MQTT_ENCRYPT=26, MQTT_MAP_REPORT=27, OK_TO_MQTT=28, IGNORE_MQTT=29, WEB_AUTH=30, RX_BOOST=31, GPS_DUTY=32, VNC=33, COUNT=34`
  - `constexpr int kSlots = 5;`
  - `extern const uint8_t kDefaultSlots[kSlots]; // {WIFI, BT_KBD, GPS, WEB_CONFIG, MQTT}`
  - `using SupportedFn = bool (*)(uint8_t id);`
  - `void sanitizeSlots(uint8_t slots[kSlots], SupportedFn supported);`
  - `int pickerCandidates(const uint8_t slots[kSlots], SupportedFn supported, uint8_t *out, int max);` returns ids that are supported and not in `slots`, ascending.
  - `const char *key(uint8_t id);` stable YAML key, e.g. `"wifi"`, `"bt_keyboard"`, `"gps"`, `"web_config"`, `"mqtt"`, `"chat_server"`. Snake_case of the enum name for the rest; `nullptr` for an unknown id.
  - `int fromKey(const char *k);` returns the id, or -1.
  - `void formatSlots(const uint8_t slots[kSlots], char *out, size_t cap);` gives `"wifi,bt_keyboard,gps,web_config,mqtt"`.
  - `bool parseSlots(const char *in, uint8_t slots[kSlots]);` takes comma-separated keys and trims spaces. An unknown key becomes `0xFF` in that slot, to be fixed by `sanitizeSlots`. Fewer than 5 keys: the remaining slots become `0xFF`. Returns false only for an empty or null input, leaving `slots` untouched.
  - `bool chatServerIsOn(uint8_t mode);`
  - `uint8_t chatServerModeFor(bool on, uint8_t lastNonOff);` gives off → `0`. On → `lastNonOff` if it is 1 or 2, else `1`.

- [ ] **Step 1: Write the failing tests** (`test_quick_toggles.cpp`, Unity, same shape as `tests/native/test_conv_list/test_conv_list.cpp`):

```cpp
static bool allSupported(uint8_t id) { return id < qtog::COUNT; }
static bool noBt(uint8_t id) { return id < qtog::COUNT && id != qtog::BT_KBD; }

void test_sanitize_keeps_valid_slots() {
    uint8_t s[5] = {qtog::GPS, qtog::WIFI, qtog::MQTT, qtog::VNC, qtog::LOCK_SCREEN};
    qtog::sanitizeSlots(s, allSupported);
    uint8_t want[5] = {qtog::GPS, qtog::WIFI, qtog::MQTT, qtog::VNC, qtog::LOCK_SCREEN};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, s, 5);
}
void test_sanitize_unknown_id_takes_slot_default() {
    uint8_t s[5] = {0xFF, qtog::BT_KBD, qtog::GPS, 200, qtog::MQTT};
    qtog::sanitizeSlots(s, allSupported);
    uint8_t want[5] = {qtog::WIFI, qtog::BT_KBD, qtog::GPS, qtog::WEB_CONFIG, qtog::MQTT};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, s, 5);
}
void test_sanitize_duplicate_later_slot_replaced() {
    uint8_t s[5] = {qtog::WIFI, qtog::WIFI, qtog::GPS, qtog::WEB_CONFIG, qtog::MQTT};
    qtog::sanitizeSlots(s, allSupported);
    TEST_ASSERT_EQUAL_UINT8(qtog::WIFI, s[0]);
    TEST_ASSERT_EQUAL_UINT8(qtog::BT_KBD, s[1]);
}
void test_sanitize_unsupported_default_takes_first_unused_supported() {
    uint8_t s[5] = {qtog::WIFI, qtog::BT_KBD, qtog::GPS, qtog::WEB_CONFIG, qtog::MQTT};
    qtog::sanitizeSlots(s, noBt);
    // slot 1's default (BT_KBD) is unsupported; first unused supported id is CHAT_SERVER (5)
    TEST_ASSERT_EQUAL_UINT8(qtog::CHAT_SERVER, s[1]);
}
void test_picker_excludes_current_and_unsupported() {
    uint8_t s[5] = {qtog::WIFI, qtog::GPS, qtog::WEB_CONFIG, qtog::MQTT, qtog::CHAT_SERVER};
    uint8_t out[qtog::COUNT];
    int n = qtog::pickerCandidates(s, noBt, out, qtog::COUNT);
    TEST_ASSERT_EQUAL_INT(qtog::COUNT - 6, n);   // 5 on panel + BT unsupported
    TEST_ASSERT_EQUAL_UINT8(qtog::SHARE_LOCATION, out[0]);
}
void test_format_parse_round_trip() {
    char buf[200];
    qtog::formatSlots(qtog::kDefaultSlots, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("wifi,bt_keyboard,gps,web_config,mqtt", buf);
    uint8_t s[5];
    TEST_ASSERT_TRUE(qtog::parseSlots(" chat_server, gps ,bogus", s));
    TEST_ASSERT_EQUAL_UINT8(qtog::CHAT_SERVER, s[0]);
    TEST_ASSERT_EQUAL_UINT8(qtog::GPS, s[1]);
    TEST_ASSERT_EQUAL_UINT8(0xFF, s[2]);
    TEST_ASSERT_EQUAL_UINT8(0xFF, s[4]);
    TEST_ASSERT_FALSE(qtog::parseSlots("", s));
}
void test_every_id_has_unique_key() {
    for (int i = 0; i < qtog::COUNT; i++) {
        TEST_ASSERT_NOT_NULL(qtog::key(i));
        TEST_ASSERT_EQUAL_INT(i, qtog::fromKey(qtog::key(i)));
    }
    TEST_ASSERT_NULL(qtog::key(qtog::COUNT));
}
void test_chat_server_mapping() {
    TEST_ASSERT_FALSE(qtog::chatServerIsOn(0));
    TEST_ASSERT_TRUE(qtog::chatServerIsOn(1));
    TEST_ASSERT_TRUE(qtog::chatServerIsOn(2));
    TEST_ASSERT_EQUAL_UINT8(0, qtog::chatServerModeFor(false, 2));
    TEST_ASSERT_EQUAL_UINT8(2, qtog::chatServerModeFor(true, 2));
    TEST_ASSERT_EQUAL_UINT8(1, qtog::chatServerModeFor(true, 0));
}
```

- [ ] **Step 2: Run and confirm it fails.** Run `pio test -e native -f test_quick_toggles`. Expected: a compile failure, because `quick_toggles.h` is not found.
- [ ] **Step 3: Implement `quick_toggles.h/.cpp`** to the Interfaces above. The sanitize algorithm is a single pass in slot order:
  - keep `slots[i]` if it is supported and not already in `slots[0..i-1]`;
  - otherwise use `kDefaultSlots[i]` if that is supported and not in `slots[0..i-1]` or `slots[i+1..]`;
  - otherwise use the lowest id that is supported and not anywhere in `slots`;
  - if none, use `kDefaultSlots[i]`.

  No Arduino includes.
- [ ] **Step 4: Run the tests.** Run `pio test -e native`. Expected: all suites pass (previously 46, now 47).
- [ ] **Step 5: Commit.** `git commit -m "quick toggles: pure slot model and tests"`

---

### Task 2: Persist the tile slots

**Files:**
- Modify: `src/config_io.h`: append after `chatServerKnown`: `uint8_t quickToggles[5];` and `uint8_t _reservedPad29[3];` with the same "starts at the previous sizeof" comment style.
- Modify: `src/config_io.cpp`:
  - add the `static_assert(offsetof(RhinoConfig, quickToggles) == offsetof(RhinoConfig, chatServerKnown) + sizeof(cs_known::List), ...)` beside the one at line ~56;
  - copy `qtog::kDefaultSlots` in the defaults (~1076);
  - export `quick_toggles: <formatSlots>` next to `nav_bar` in the YAML writer;
  - import it with `qtog::parseSlots` in the YAML reader. Do not sanitize there; the UI sanitizes with board support.

**Interfaces:**
- Consumes: `qtog::kDefaultSlots`, `formatSlots`, `parseSlots` (Task 1).
- Produces: `s_cfg.quickToggles[5]`, which may hold `0xFF` or unsupported ids; readers must call `qtog::sanitizeSlots`.

- [ ] **Step 1: Add the field, defaults, static_assert, export and import.**
- [ ] **Step 2: Build.** Run `pio run -e tdeck`. Expected: SUCCESS, and the static_assert holds.
- [ ] **Step 3: Commit.** `git commit -m "config: quickToggles slots (appended), YAML quick_toggles"`

---

### Task 3: Icon font

**Files:**
- Create: `tools/gen_quick_icons.py`. Model it on `tools/gen_eink_fonts.py`: it uses `npx --yes lv_font_conv@1.5.3`, the same `FontAwesome5-Solid+Brands+Regular.woff` from the LVGL checkout, and takes the same argument. It takes a codepoint list and writes both files below.
- Create: `src/fonts/lv_font_quick_icons_24.c` (24 px, 4 bpp) and `src/fonts/eink/lv_font_quick_icons_eink_24.c` (24 px, 1 bpp; picked up by tdeck-pro's `+<fonts/eink/>`).
- Modify: `platformio.ini`: add `+<fonts/lv_font_quick_icons_24.c>` next to each `+<fonts/lv_font_montserrat_bold_12.c>` line, except in `[env:tdeck-pro]`.
- Modify: `src/fonts/eink/README.md`: one line naming the new file and its generator.

**Interfaces:**
- Produces: `LV_FONT_DECLARE(lv_font_quick_icons_24)`, or `lv_font_quick_icons_eink_24` on `DEVICE_TDECK_PRO`, and the macro `QUICK_ICON_FONT` (defined in Task 4's fragment) choosing between them. The glyphs are UTF-8 of these FA5 codepoints, one per id:

| id | glyph | id | glyph |
|---|---|---|---|
| WIFI | f1eb wifi | GLOBAL_CHAT | f57d globe-americas |
| BT_KBD | f294 bluetooth-b | POWER_SAVING | f06c leaf |
| GPS | f124 location-arrow | TEL_DEVICE | f2db microchip |
| WEB_CONFIG | f0ac globe | TEL_ENV | f2c9 thermometer-half |
| MQTT | f0c2 cloud | AUTO_FAVORITE | f005 star |
| CHAT_SERVER | f086 comments | OTA_BOOT_CHECK | f021 sync |
| SHARE_LOCATION | f3c5 map-marker-alt | OTA_AUTO_UPDATE | f381 cloud-download-alt |
| LOCK_SCREEN | f023 lock | MQTT_ENCRYPT | f084 key |
| NAV_BAR | f0c9 bars | MQTT_MAP_REPORT | f279 map |
| KB_BLINK | f0eb lightbulb | OK_TO_MQTT | f14d share-square |
| SPELL_CHECK | f891 spell-check | IGNORE_MQTT | f05e ban |
| WARDRIVE | f1b9 car | WEB_AUTH | f505 user-lock |
| NEIGHBOR_INFO | f0c0 users | RX_BOOST | f519 broadcast-tower |
| NEIGHBOR_LORA | f012 signal | GPS_DUTY | f017 clock |
| ARCHIVE_NODES | f187 archive | VNC | f108 desktop |
| SHOW_ARCHIVED | f06e eye | SPLASH_MELODY | f001 music |
| INVERT_SCROLL | f338 arrows-alt-v | CHAT_COLORS | f53f palette |

- [ ] **Step 1: Write the generator and run it.** Run `python3 tools/gen_quick_icons.py <lvgl checkout>`. Expected: both `.c` files are written, and each has every codepoint listed in its `Opts:` header line.
- [ ] **Step 2: Add the platformio.ini lines and build.** Run `pio run -e tdeck`. Expected: SUCCESS. The font is unreferenced so far; that is fine.
- [ ] **Step 3: Commit.** `git commit -m "fonts: quick-settings icon font (Font Awesome 5, OFL)"`

---

### Task 4: The panel, picker, gesture and keys

**Files:**
- Create: `src/ui/28_quick_settings.inc`, included in `src/main_lvgl.cpp` between `27_rx_relay.inc` and `29_chat_view.inc`.
- Modify: `src/ui/01_core.inc`: forward-declare `openQuickSettings()`, `closeQuickSettings()`, `isQuickSettingsOpen()`, `refreshQuickSettings()` beside `performCfgAction` (~2498).
- Modify: `src/ui/22_cfg_actions.inc`:
  - extract everything in `activateCfgSelection()` after it resolves `actionId` into `static void activateCfgAction(int actionId)`, and have `activateCfgSelection()` call it, with no behaviour change;
  - add `static bool s_cfgActionQuiet = false;`. When it is true, the trailing `openCfgActionMessageModal(s_cfgStatus)` in `performCfgAction` is skipped; dialogs opened explicitly inside cases still show;
  - call `refreshQuickSettings()` at the end of `performCfgAction`.
- Modify: `src/keyboard.h`: `#define KEY_OPEN_QUICK 0x9A`.
- Modify: `src/keyboard.cpp`:
  - in `altNavShortcut`, `case 'q': case 'Q': return KEY_OPEN_QUICK;` (T-Deck, Mesh Deck, cardputer-cap, Tanmatsu);
  - P4 F6 row of `kTloraTapMap` becomes `KEY_OPEN_QUICK`;
  - Tanmatsu `kTmKeymap[5][2]` (the unbound sixth shape key) becomes `KEY_OPEN_QUICK`.
- Modify: `src/ui/23_ota_onboarding.inc`:
  - `zeroNumberRowKey`: `'6'` → `KEY_OPEN_QUICK`;
  - `handleGlobalNavigationKey`: `KEY_OPEN_QUICK` → `openQuickSettings()`.
- Modify: `src/ui/09_cfg_modals_display.inc` and `18_live_tools_mecp.inc`: on `#if !HAS_TOUCH && (defined(DEVICE_TLORA_PAGER_TFT) || defined(DEVICE_M9))` boards, add `LIVE_TOOL_QUICK` just before `LIVE_TOOL_CHAT_CHECK`, labelled "(Q)uick Settings" (check Q is unused by the other Tools letters on those boards), opening `openQuickSettings()`.
- Modify: `src/main_lvgl.cpp` (~665): call `quickSettingsAttachTouch(touchIndev)` on every `HAS_TOUCH` build, outside the `UI_CHANNEL_LIST_DROPDOWN` guard.
- Modify: `src/ui/13_sysstats_nav.inc`: P4 F6 label "QS", and the Tanmatsu sixth shape, only if those boards already label an unbound F6 / sixth key. Otherwise leave it.

**Interfaces:**
- Consumes:
  - `qtog::*` (Task 1) and `s_cfg.quickToggles` (Task 2);
  - `QUICK_ICON_FONT` glyphs (Task 3);
  - `activateCfgAction(int)`, `s_cfgActionQuiet`, `cfgActionDisabled(int)`, `cfgActionNeedsConfirm(int)`, `performCfgAction(int)`;
  - `s_lockScreenActive`, `persistConfigToPrefs()`, `chatServerModeChanged()`, `lic::active()`.
- Produces: `openQuickSettings()`, `closeQuickSettings()`, `isQuickSettingsOpen()`, `refreshQuickSettings()`, `quickSettingsAttachTouch(lv_indev_t*)`, `static constexpr int32_t kQuickPanelEdgePx = 18;`.

The descriptor table in the fragment, one entry per `qtog::Id`, in id order:

```cpp
struct QuickToggleUi {
    uint8_t     id;          // qtog::Id; static_assert index == id
    const char *glyph;       // UTF-8 FA codepoint from Task 3
    const char *name;        // TR_NOOP, shown only in the picker
    int         action;      // CfgActionId (hand-written or CFG_ACTION_GEN_FIRST + CfgGenId); -1 = custom
    bool      (*isOn)();
};
```

Entries whose `#if` gate (the Config row's own gate) is false on this board use `action = -1, isOn = nullptr` and are unsupported. `quickToggleSupported(id)` returns true only when the entry has `isOn` and either:
- the action is in the list `initCfgActions()` builds for this board (add `static bool cfgActionOnBoard(int actionId)` that scans it), or
- the id is `CHAT_SERVER` (its row `CFG_ACTION_CS_MODE` must be on the board).

For generated rows, check the `CfgGenRow` kind is `CFG_GEN_TOGGLE`, and drop any row that is not (a static_assert or a boot-time `Serial` warning is fine).

Behaviour:
- **Opening.** `openQuickSettings()` returns at once while `s_lockScreenActive`. Otherwise it runs `sanitizeSlots(s_cfg.quickToggles, quickToggleSupported)`, saves if anything changed, and builds a full-width panel on `lv_layer_top()`:
  - height about 1/3 of the screen, docked to the top, with five equal square tiles in one row;
  - each tile is an `lv_label` in `QUICK_ICON_FONT`;
  - the tile is filled with the theme accent when on and outlined only when off, and drawn at reduced opacity when `cfgActionDisabled(action)` is true;
  - a one-line status label below the tiles shows `s_cfgStatus` after a tap;
  - a transparent backdrop covers the rest of the screen, and tapping it closes the panel.

  On colour builds the panel slides down over 150 ms. On `DEVICE_TDECK_PRO` it appears in one refresh.
- **Tap / Enter.**
  - `CHAT_SERVER`: if `lic::active()`, show "Chat server is off while licensed" in the status line. Otherwise set `s_cfg.chatServerMode = qtog::chatServerModeFor(!on, s_csLastNonOff)`, then `persistConfigToPrefs()` and `chatServerModeChanged()`. `s_csLastNonOff` is updated whenever the mode is seen non-Off: at open, and before turning it off.
  - Everything else: set `s_cfgActionQuiet = true`, call `activateCfgAction(action)`, then set `s_cfgActionQuiet = false`. This gives the disabled message, the confirm (MQTT reboots after Yes) and the perform path, identical to Config.

  Then `refreshQuickSettings()`.
- **Long-press / R.** Opens the "Replace with…" picker modal above the panel. It lists `pickerCandidates(...)` with each icon followed by its translated name, scrolls, and supports Up/Down/Enter (the wheel on the Pager). Picking one writes `s_cfg.quickToggles[slot]`, calls `persistConfigToPrefs()`, closes the picker and refreshes. Esc/Back closes only the picker.
- **Keys while open.** Left/Right, or the wheel, move the focused tile (outlined in the focus colour). Enter toggles, R replaces, and Esc/Back, or the key that opened the panel, closes it. The panel is checked first in the key pump, before other modal handling.
- **Gesture.** `quickSettingsAttachTouch` adds PRESSED and GESTURE indev callbacks, the same pattern as `channelDrawerIndevCb`. A press with `p.y <= kQuickPanelEdgePx` arms the gesture. `LV_DIR_BOTTOM` with it armed opens the panel; `LV_DIR_TOP` while open closes it.
- **Refresh.** `refreshQuickSettings()` is a no-op when closed. It is also called from `onWebCfgSaved` and from the existing header-status refresh, so changes made elsewhere show.

- [ ] **Step 1: Extract `activateCfgAction` and add `s_cfgActionQuiet`.** Build `pio run -e tdeck`. Expected: SUCCESS, and the Config rows behave unchanged (no new behaviour yet).
- [ ] **Step 2: Add the fragment, the descriptor table, the panel, tap handling and the gesture.** Build `pio run -e tdeck`. Expected: SUCCESS.
- [ ] **Step 3: Add the picker and keyboard handling, plus the key codes and the Tools entry.** Build `pio run -e tdeck`. Expected: SUCCESS.
- [ ] **Step 4: Run the native suite.** Run `pio test -e native`. Expected: all pass.
- [ ] **Step 5: Commit.** `git commit -m "quick settings: swipe-down panel, icon tiles, replace picker, keys"`

---

### Task 5: Strings and docs

**Files:**
- Modify: every `lang/*.lang`. Add the picker title "Replace with…", the Tools label "(Q)uick Settings", and each toggle `name` not already present in the file, in sorted position, using the same script approach as the DM work. Then run `python3 tools/gen_lang_builtin.py`.
- Modify: `docs/USE.md`. Add a new "Quick settings" section covering how to open it (swipe, Alt+Q, P4 F6, Tanmatsu sixth key, CardputerZero 6, and Tools → Quick Settings on the Pager/M9), tap to toggle, long-press or R to replace, and that MQTT asks and reboots.
- Modify: `docs/SHORTCUTS.md`. Add Alt+Q to the Alt table, F6 to the P4 entry, 6 to the CardputerZero entry, and the shape key to the Tanmatsu entry.

- [ ] **Step 1: Update the lang files, regenerate, and edit the docs.**
- [ ] **Step 2: Verify.** Run `python3 tools/i18n_audit.py`, then `pio run -e tdeck`, then `pio test -e native`. Expected: no missing keys, SUCCESS, all pass.
- [ ] **Step 3: Commit.** `git commit -m "quick settings: translations and docs"`
