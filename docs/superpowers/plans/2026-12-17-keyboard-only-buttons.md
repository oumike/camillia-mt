# On-screen Buttons Setting Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Display setting "On-screen Buttons: Show / Keyboard only" that hides
the touch layout's action-button rows while a keyboard is present.

**Architecture:** One `uint8_t` appended to `RhinoConfig`. A single predicate
`onScreenButtonsHidden()` and an `applyOnScreenButtons()` pass toggle
`LV_OBJ_FLAG_HIDDEN` on rows that are always built. That pass generalises the
P4-only `chatBtnRowApplyKeyboard()`/`serviceChatBtnRowKeyboard()` in
`src/ui/30_build_ui.inc`, and a loop service re-applies it when keyboard
presence changes.

**Tech Stack:** ESP32 Arduino + LVGL 9, PlatformIO; Linux build for the
CardputerZero.

**Spec:** `docs/superpowers/specs/2026-12-17-keyboard-only-buttons-design.md`

## Global Constraints

- Default is Show; old saved blobs and an all-zero tail must read as Show.
- Row present on every build; greyed (`cfgActionDisabled`) where
  `!UI_TOUCH_ONLY_PROFILE`, with the press message "No on-screen buttons on this
  device".
- Hide only while `keyboardAttached()` or (`HAS_BLE_KEYBOARD` &&
  `bleKeyboardConnected()`).
- Rows in scope:
  - Chat: `s_chatBtnRow`.
  - Nodes: the Map/All/Search button parent.
  - Tools: the Live, Beacons and MQTT monitor `toolActionRow`s.
- Out of scope: Cancel/Save rows, the nav bar, the "New DM" row.
- P4 under Show keeps today's rule: chat row hidden in landscape with the
  keyboard attached.
- Commits are signed off (`git commit -s`) with the Copilot co-author trailer.
  Don't push.

## Review Focus

1. **Bluetooth keyboard drops while rows are hidden.** The buttons must come
   back within one loop pass (Task 2's service watches
   `bleKeyboardConnected()`, not only `keyboardAttachSeq()`).
2. **Nodes cursor with the buttons hidden.** Arrow-up must not park the cursor
   on an invisible Map/All/Search button (Task 3).
3. **Screen opened after the setting changes** (Live/Beacons/MQTT/Nodes built
   later). The rows must be built already hidden (Task 3 calls the predicate
   at build time).
4. **Setting toggled from the web config page** while a screen is open. The
   next loop pass must apply it (the Task 2 service also watches the config
   value).
5. **Keyboard-only builds.** The row is greyed and pressing it changes nothing.
   Verify with a T-Deck build in Task 4.

---

### Task 1: Config field, YAML, web config

**Files:**
- Modify: `src/config_io.h`, `src/config_io.cpp`,
  `src/web_config/05_config_page.inc`,
  `src/web_config/06_onboarding_save.inc`

**Interfaces:**
- Produces:
  - `uint8_t onScreenButtons;` (0 = Show, 1 = Keyboard only).
  - `inline bool cfgKeyboardOnlyButtons(const RhinoConfig &c) { return c.onScreenButtons == 1; }`
  - `inline void cfgSetKeyboardOnlyButtons(RhinoConfig &c, bool on)`

- [ ] **Step 1:** Append to `RhinoConfig` after `_reservedPad22[2]`:
  `uint8_t onScreenButtons;` then `uint8_t _reservedPad23[3];`. Use the same
  comment style as the licensed-mode block: safe at the end, and a zero/short
  tail reads as Show. Add the helpers beside `cfgChannelPanelLocked`.
- [ ] **Step 2:** In `config_io.cpp`:
  - Add `static_assert`s:
    - `onScreenButtons` sits at `offsetof(_reservedPad22) + 2`.
    - `sizeof == offsetof(_reservedPad23) + 3`.
  - Replace the old `_reservedPad22` sizeof assert with these.
  - Set the default `cfg.onScreenButtons = 0` beside `navBarEnabled`.
  - YAML export: `    onScreenButtons: show|keyboard` next to `navBar`.
  - YAML import key `onScreenButtons`: accept `keyboard` (and `true`) as 1;
    anything else is 0.
- [ ] **Step 3:** Web config:
  - Add a select `on_screen_buttons` (Show / Keyboard only) beside the Nav Bar
    select in `05_config_page.inc`.
  - Save it in `06_onboarding_save.inc` beside `nav_bar`, only if
    `server.hasArg("on_screen_buttons")`.
- [ ] **Step 4:** `pio run -e <test board>`. Expected: SUCCESS, with no
  static_assert failure.
- [ ] **Step 5:** Commit: "config: onScreenButtons field (Show / Keyboard only)".

### Task 2: Predicate, apply pass, loop service, Settings row

**Files:**
- Modify: `src/ui/01_core.inc` (enum `CFG_ACTION_ON_SCREEN_BUTTONS` after
  `CFG_ACTION_NAV_BAR`, and the section mapping to `CFG_SEC_DISPLAY`)
- Modify: `src/ui/03_wifi_ota.inc` (row label, and `cfgActionDisabled` returning
  `!UI_TOUCH_ONLY_PROFILE`)
- Modify: `src/ui/08_cfg_panel.inc` (list the row unconditionally, after the
  `HAS_NAV_BAR_TOGGLE` row)
- Modify: `src/ui/22_cfg_actions.inc` (the exec case, plus the disabled
  message in `activateCfgSelection`)
- Modify: `src/ui/30_build_ui.inc`, `src/main_lvgl.cpp` (loop hook)

**Interfaces:**
- Produces:
  - `static bool onScreenButtonsHidden();` in 30_build_ui.inc, declared early
    in 01_core.inc. It is true iff `UI_TOUCH_ONLY_PROFILE`, the setting is
    Keyboard only, and a keyboard is present.
  - `static void applyOnScreenButtons();`: hides or shows every registered
    row.
  - `static void serviceOnScreenButtons();`: runs once per loop.
- [ ] **Step 1:** Rename `chatBtnRowApplyKeyboard` to be part of
  `applyOnScreenButtons()`. The chat row is hidden if `onScreenButtonsHidden()`
  OR (P4 && landscape && `keyboardAttached()`).
- [ ] **Step 2:** `serviceOnScreenButtons()` replaces `serviceChatBtnRowKeyboard()`:
  - Wrap it in `#if UI_TOUCH_ONLY_PROFILE` and keep the P4 nav-bar rebuild
    branch under `DEVICE_TDISPLAY_P4`.
  - Re-apply when any of these changes: `keyboardAttachSeq()`,
    `bleKeyboardConnected()` (when `HAS_BLE_KEYBOARD`), or
    `s_cfg.onScreenButtons`.
  - Update the `LOOP_PHASE` hook in main_lvgl.cpp to `#if UI_TOUCH_ONLY_PROFILE`.
- [ ] **Step 3:** Settings row:
  - Label: `TR("On-screen Buttons: %s")` with `TR("Show")` / `TR("Keyboard only")`.
  - On press: toggle, `persistConfigToPrefs()`, `applyOnScreenButtons()`, and
    set a status line. No rebuild.
  - Disabled message: `TR("No on-screen buttons on this device")`.
- [ ] **Step 4:** Build the test board. Expected: SUCCESS.
- [ ] **Step 5:** Commit: "ui: On-screen Buttons setting hides the chat action row".

### Task 3: Nodes and Tools rows, keys

**Files:**
- Modify: `src/ui/15_nodes_list_map.inc`, `src/ui/18_live_tools_mecp.inc`,
  `src/ui/20_beacons_mqtt.inc`, `src/ui/24_keyboard.inc`, Help/legend text
  (`refreshNodesHint`)

**Interfaces:**
- Consumes: `onScreenButtonsHidden()`, `applyOnScreenButtons()` (Task 2).
- Produces: statics `s_nodesTopBtnRow`, `s_liveActionRow`,
  `s_beaconsActionRow`, `s_mqttActionRow`. Each is cleared on its modal's
  close, and `applyOnScreenButtons()` toggles each one that is `lvObjValid`.
- [ ] **Step 1:** Store each row pointer and apply the predicate when the row
  is built.
  - If `btnParent == listPanel` (Nodes buttons not in their own row), wrap
    them in a row container so there's one object to hide.
- [ ] **Step 2:** Nodes keys while hidden:
  - `M` opens the Map (`HAS_NODE_LOCATE`) and `*` shows All. Space already
    does Search.
  - Arrow-up from the first row must not enter the top buttons when
    `onScreenButtonsHidden()`. Guard the code that sets
    `s_nodesSearchBtnFocused = true`.
  - If the rows are hidden while a button has focus, clear the focus in
    `applyOnScreenButtons()`.
- [ ] **Step 3:** Tools keys already exist:
  - Live: F filter, C clear.
  - Beacons: C clear.
  - MQTT: W scan, S send, C reset.

  Confirm each branch in 24_keyboard.inc runs on `UI_TOUCH_ONLY_PROFILE`
  builds. Add the Nodes keys to the Nodes hint/Help.
- [ ] **Step 4:** Build the test board. Expected: SUCCESS.
- [ ] **Step 5:** Commit: "ui: On-screen Buttons hides Nodes and Tools action rows".

### Task 4: Cross-check builds

- [ ] **Step 1:** Run `pio run -e tdeck` to check the greyed-row path on a
  keyboard-only build. Expected: SUCCESS.
- [ ] **Step 2:** Report what was built, and that hardware behaviour is
  untested until the user confirms it.
