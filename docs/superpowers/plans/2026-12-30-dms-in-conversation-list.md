# DMs in the Conversation List Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Retire the DM screen; open DM conversations become rows in the chat screen's channel list (now the conversation list), read and answered in the chat view.

**Architecture:** A pure row model (`src/conv_list.*`, native-tested) decides list order and prev/next stepping. The chat view gains an "active DM" state (`s_activeChannel == CHAN_DM` plus `s_activeDmNodeId`) and renders `DMs` lines with the thread renderer lifted out of `21_dm.inc`. The list's row-building loop moves out of `buildUi()` into a function that can rebuild rows in place when the set of DM conversations changes. Nav/key surfaces drop DM and shift left.

**Tech Stack:** C++17, Arduino/ESP-IDF, LVGL 9, PlatformIO; Unity for `pio test -e native`.

**Spec:** `docs/superpowers/specs/2026-12-30-dms-in-conversation-list-design.md`

## Global Constraints

- List order: Global (when `globalTabShown()`), then DM conversations in `DMs.getByRank()` order (favorites, then most recently messaged), then mesh slots 0..`MESH_CHANNELS-1`, then one "New DM…" row.
- DM threads have no replies or reactions; `dm_mgr` (storage, PKI, routing, ACKs) is not changed.
- No `RhinoConfig` / NVS / persistence changes.
- Board-specific code stays behind existing `DEVICE_*` / capability guards.
- P4 F-row and Tanmatsu F-keys: F1 Home, F2 Chats, F3 Nodes, F4 Tools, F5 Config, F6 `KEY_NONE`. Help stays F10 on the P4.
- Copy (English, wrapped in `TR()`/`TR_NOOP()`): `"New DM..."`, `"Delete conversation"`, `"DM Actions\n%s"`.
- Validation is `pio test -e native -f test_conv_list` plus `pio run -e <env>` for the board the user is testing. Never flash. Building all envs needs the user's go-ahead (CI builds them on push).

## Review Focus

- A DM from a brand-new node arrives while the drawer is open or another DM is being read: the list gains a row, the selection/open thread do not jump. (Task 3 Step 6)
- Deleting the DM currently on screen: the chat falls back to the first row of the list (Global, else slot 0) and any open compose closes. (Task 4 Step 3)
- A full house — `MAX_DM_CONVS` DMs + 8 channels + Global + New DM — fits by scrolling on every list form, including the T-Lora Pager's anchored panel. (Task 3 Step 5)
- Global turned off: DMs head the list; prev/next never lands on the "New DM…" row. (Task 1 tests)
- A DM's key conflict banner and Global-offline send failure still show in the thread. (Task 2 Step 4)

---

### Task 1: Conversation row model

**Files:**
- Create: `src/conv_list.h`, `src/conv_list.cpp`
- Create: `tests/native/test_conv_list/test_conv_list.cpp`
- Modify: `platformio.ini` (`[env:native]` `build_src_filter`: add `+<conv_list.cpp>`)

**Interfaces:**
- Produces (namespace `convl`):
  - `enum class RowKind : uint8_t { Channel, Dm, NewDm };`
  - `struct Row { RowKind kind; int chanIdx; uint32_t nodeId; };` (`chanIdx` = slot or `globalSlot` for Channel, `-1` otherwise; `nodeId` 0 unless Dm)
  - `int buildRows(Row *out, int max, int meshCount, int globalSlot, bool globalShown, const uint32_t *dmNodes, int dmCount);` — returns rows written; order per Global Constraints; NewDm always last (when it fits).
  - `int findChannelRow(const Row *rows, int n, int chanIdx);` / `int findDmRow(const Row *rows, int n, uint32_t nodeId);` — `-1` if absent.
  - `int stepRow(const Row *rows, int n, int current, int delta);` — wraps, skips NewDm; `current < 0` starts from row 0.

- [ ] **Step 1: Write failing tests** in `test_conv_list.cpp`:
  - `test_order_global_dms_channels_newdm`: meshCount 3, globalSlot 10, shown, dms {0xA,0xB} → kinds/ids `Channel(10), Dm(A), Dm(B), Channel(0), Channel(1), Channel(2), NewDm`; returns 7.
  - `test_order_without_global`: shown=false, dms {0xA} → `Dm(A), Channel(0..2), NewDm`.
  - `test_no_dms`: → `Channel(10), Channel(0..2), NewDm`.
  - `test_max_truncates`: max 3 → first three rows only, returns 3.
  - `test_find_rows`: `findDmRow(...,0xB)==2`, `findChannelRow(...,10)==0`, `findDmRow(...,0xC)==-1`.
  - `test_step_skips_newdm_and_wraps`: from last channel row +1 → row 0; from row 0 −1 → last channel row (not NewDm).
  - `test_step_from_invalid`: current −1, delta +1 → row 1.
- [ ] **Step 2:** `pio test -e native -f test_conv_list` → FAIL (missing header).
- [ ] **Step 3:** Implement `src/conv_list.h/.cpp` (no Arduino/LVGL includes; SPDX header like `src/global_channel.cpp`). Add to native filter.
- [ ] **Step 4:** `pio test -e native -f test_conv_list` → all PASS.
- [ ] **Step 5:** Commit `conv_list: row model for the conversation list`.

### Task 2: Chat view shows a DM thread

**Files:**
- Modify: `src/ui/01_core.inc` (state, `isChatTab`), `src/ui/29_chat_view.inc` (renderer + branch), `src/ui/21_dm.inc` (call the shared renderer), `src/ui/26_header_channels.inc` (`setActiveChannel`, `channelName`, selector label), `src/ui/07_compose.inc` (compose target), `src/ui/27_rx_relay.inc` (dirty flag on DM rx/ack)

**Interfaces:**
- Produces:
  - `static uint32_t s_activeDmNodeId = 0;` (01_core) — valid only while `s_activeChannel == CHAN_DM`.
  - `static inline bool isDmTab(int idx)` → `idx == CHAN_DM && s_activeDmNodeId != 0`; `isChatTab()` also returns true for it.
  - `static void setActiveDm(uint32_t nodeId);` (26_header_channels) — like `setActiveChannel` but sets `s_activeChannel = CHAN_DM`, `s_activeDmNodeId`, calls `DMs.markRead`/`DMs.clearFresh`, refreshes the selector label and chat view. `setActiveChannel(int)` clears `s_activeDmNodeId`.
  - `static void renderDmThread(lv_obj_t *list, const DmConv *conv, const lv_font_t *font, lv_obj_t **lastObj);` (29_chat_view) — the body of `refreshDmModal()`'s thread section (IRC / bubbles / classic, date markers, fresh dots, key-conflict banner, "No messages yet"), parameterised on list/font; fresh dots tracked in `s_chatDots`.

- [ ] **Step 1:** Add state and `isDmTab`; make `isChatTab(CHAN_DM)` true only with a node set. Audit `isChatTab` callers that index `Channels.get(s_activeChannel)` or `s_channelBtns[...]` and guard them with `!isDmTab(...)` (channel glow, attention flags, `Channels.setActive`, actions modal — the last is handled in Task 4).
- [ ] **Step 2:** Lift the thread renderer into `renderDmThread`; make `refreshDmModal()` call it (DM screen still works until Task 5).
- [ ] **Step 3:** In `refreshChatView`, when `isDmTab(s_activeChannel)`: clean `s_chatList`, call `renderDmThread(s_chatList, DMs.find(s_activeDmNodeId), scaledChatFont(kChannelChatFont), &last)`, scroll to latest, and skip the channel path. Cache key: node id + `conv->count` + `freshSeq` + `chatRenderContextSignature()`.
- [ ] **Step 4:** `channelName(CHAN_DM)` returns the conversation's display name (short name, else `!%08lX`, same rule as the DM drawer rows). Compose from the chat screen while `isDmTab` goes through `openComposePromptForDm(s_activeDmNodeId)`. In `27_rx_relay.inc` mark the chat dirty when a DM line for `s_activeDmNodeId` arrives or its ACK changes (replace the `s_dmModal != nullptr` test at line ~1351) and `DMs.markRead` it.
- [ ] **Step 5:** Temporary wiring to exercise it: Nodes → Message (`17_nodes_actions.inc` ~1588) calls `setActiveDm(nodeId)` and closes Nodes instead of `openDmModal()`.
- [ ] **Step 6:** `pio run -e <test board>` → SUCCESS. Commit `chat: show a DM thread in the chat view`.

### Task 3: DM rows in the conversation list

**Files:**
- Modify: `src/ui/30_build_ui.inc` (extract row loop; Pager panel), `src/ui/26_header_channels.inc` (press handler, drawer keyboard selection, glow/attention, fit width), `src/ui/01_core.inc` (`stepChatTab`, row arrays), `src/ui/24_keyboard.inc` (drawer arrows/Enter, prev/next), `src/ui/27_rx_relay.inc` (rebuild trigger), `src/main_lvgl.cpp` if its loop owns the trigger

**Interfaces:**
- Consumes: `convl::*` (Task 1), `setActiveDm`, `isDmTab` (Task 2).
- Produces:
  - `static convl::Row s_convRows[MAX_CHANNELS + MAX_DM_CONVS + 1]; static int s_convRowCount;` and `static lv_obj_t *s_convRowBtns[...]` parallel to it. `s_channelBtns[]`/`s_channelLabels[]` keep pointing at channel rows so existing channel code is unchanged.
  - `static void rebuildConversationRows();` — clears and recreates row buttons in whichever container this board uses (drawer list, anchored list, Cardputer strip, Pager panel), from `convl::buildRows` with `DMs.getByRank()` node ids. Called from `buildUi()` in place of the old loop.
  - `static void requestConversationRowsRebuild();` — sets a flag; the UI loop calls `rebuildConversationRows()` once per pass when set, preserving the active row and drawer selection by kind+id.
  - `static int s_convDropdownRow = -1;` — keyboard selection in the drawer as a row index (replaces the channel-index use of `s_cardputerDropdownSelection` for list navigation).
  - `static void activateConversationRow(int row);` — Channel → `setActiveChannel`; Dm → `setActiveDm`; NewDm → `openDmNodePicker()` (Task 5 makes it standalone).

- [ ] **Step 1:** Extract the row loop to `rebuildConversationRows()`; DM rows show the name with `(n)` unread like the old DM drawer; "New DM..." row styled as a plain row. Row press → `activateConversationRow(row)`.
- [ ] **Step 2:** Replace `stepChatTab` users (prev/next channel keys, swipe) with `convl::stepRow` over `s_convRows`.
- [ ] **Step 3:** Drawer keyboard nav (arrows/Enter on T-Deck, Pro, Cardputer, Mesh Deck, M9, Tanmatsu) moves `s_convDropdownRow` and activates with `activateConversationRow`.
- [ ] **Step 4:** Rebuild triggers: `DMs.findOrCreate` creating a conversation (rx path and Nodes → Message), `deleteConversation`, and DM rank changes (new message reorders). Unread on a DM row reuses the channel attention glow keyed by row.
- [ ] **Step 5:** T-Lora Pager anchored panel: replace the fixed FR grid with a scrollable flex column whose rows keep the height the 9-row grid gave them. Drawer width fitting (`fitChannelDropdownToButtonContent`) measures DM labels too.
- [ ] **Step 6:** Check by build plus code read for: new DM arriving while the drawer is open keeps the highlighted row on the same conversation/channel; arriving while reading another DM keeps that thread.
- [ ] **Step 7:** `pio run -e <test board>` → SUCCESS. Commit `chat: DM conversations in the conversation list`.

### Task 4: Actions menu on a DM

**Files:**
- Modify: `src/ui/18_live_tools_mecp.inc` (`openChannelActionsModal`, close), `src/ui/21_dm.inc` (`dmDeleteConfirmAccept`), `src/ui/24_keyboard.inc` (Actions modal keys)

**Interfaces:**
- Consumes: `isDmTab`, `s_activeDmNodeId`, `requestConversationRowsRebuild`, `openDmDeleteConfirm(uint32_t)`.

- [ ] **Step 1:** When `isDmTab(s_activeChannel)`, the actions modal is titled `TR("DM Actions\n%s")` with the conversation name and holds one button, `TR("Delete conversation")` (keyboard builds: `(D)elete conversation`, key `d`/`D`), which closes the modal and calls `openDmDeleteConfirm(s_activeDmNodeId)`. Mute/share/join/disable are not built.
- [ ] **Step 2:** `dmDeleteConfirmAccept()` after a successful delete: `requestConversationRowsRebuild()`.
- [ ] **Step 3:** If the deleted node is `s_activeDmNodeId`: close compose if open, then `activateConversationRow(0)`.
- [ ] **Step 4:** `pio run -e <test board>` → SUCCESS. Commit `chat: DM actions with Delete conversation`.

### Task 5: Retire the DM screen

**Files:**
- Modify: `src/ui/21_dm.inc` (delete screen, drawer, focus/hint code; keep node picker, destructive confirm, key review, toast), `src/ui/26_header_channels.inc` (DM drawer gesture branches), `src/ui/23_ota_onboarding.inc` (`openNavDirectMessagesShortcut`, onboarding route), `src/ui/30_build_ui.inc` (reopen-after-rebuild), `src/ui/05_sleep_lock.inc`, `src/ui/07_compose.inc`, `src/ui/14_live.inc`, `src/ui/25_webcfg_time_touch.inc`, `src/ui/01_core.inc` (dead `s_dm*` globals)

**Interfaces:**
- Consumes: `setActiveDm`, `requestConversationRowsRebuild`.
- Produces: `openDmNodePicker()` builds on the root screen (not inside `s_dmModal`); picking a node does `DMs.findOrCreate` → `requestConversationRowsRebuild()` → `setActiveDm(nodeId)` → close picker.

- [ ] **Step 1:** Re-parent the node picker; route "New DM..." to it.
- [ ] **Step 2:** Every `openDmModal()` / `s_dmModal` / `dmDrawer*` reference is removed or rerouted to `setActiveDm` (onboarding at `23_ota_onboarding.inc` ~1658; `refreshKeyConflictViews` refreshes the chat view when `isDmTab`).
- [ ] **Step 3:** Delete `openDmModal`, `closeDmModal`, `refreshDmModal` and DM-screen-only helpers and state.
- [ ] **Step 4:** `grep -rn "s_dmModal\|openDmModal\|dmDrawer" src` → no matches. `pio run -e <test board>` → SUCCESS. Commit `ui: retire the DM screen`.

### Task 6: Navigation and keys without DM

**Files:**
- Modify: `src/ui/13_sysstats_nav.inc`, `src/ui/01_core.inc`, `src/keyboard.cpp`, `src/keyboard.h`, `src/ui/23_ota_onboarding.inc`, `src/ui/24_keyboard.inc`, `src/ui/26_header_channels.inc`

**Interfaces:**
- Removes: `HELTEC_NAV_DM`, `KEY_OPEN_DMS`, `openNavDirectMessagesShortcut`, `navDmIconRegister` (DM unread now drives the Chats cell via `navChatIconRegister`'s alert: unread = channels **or** `DMs.hasUnread()`).

- [ ] **Step 1:** Nav bar `kItems`: drop the DM entry. P4 F-key labels: Home F1, Chat F2, Nodes F3, Tools F4, Config F5, Help F10. Tanmatsu shapes: Home cross, Chat triangle, Nodes square, Tools circle, Config club (the shapes follow the physical keys F1..F5).
- [ ] **Step 2:** `keyboard.cpp`: P4 `kTloraTapMap` F3..F6 → Nodes, Tools, Config, `KEY_NONE`; Tanmatsu `kTmKeymap` row 0 slot 3 → `KEY_OPEN_NODES`, row 5 → `KEY_OPEN_TOOLS, KEY_OPEN_CONFIG, KEY_NONE`; `altNavShortcut` drop `d`; P4 Alt keyNum 34 and T-Deck Pro Alt keyNum 18 → `KEY_NONE`; M9 `0x83` → `KEY_OPEN_NODES` (dashboard build) and `0x81` → `KEY_OPEN_HOME` (non-dashboard build, where Home is chat). Update the comments that list F-key meanings.
- [ ] **Step 3:** CardputerZero number row (`zeroNumberRowKey`): `3` Nodes, `4` Tools, `5` Config, `6` none.
- [ ] **Step 4:** Chat screen and Help modal `d`/`D` handlers removed (`24_keyboard.inc` ~3283, ~3797); remove `KEY_OPEN_DMS` case and define.
- [ ] **Step 5:** `grep -rn "KEY_OPEN_DMS\|HELTEC_NAV_DM" src` → no matches. `pio run -e <test board>` → SUCCESS. Commit `nav: drop DMs from the nav bar and keys`.

### Task 7: Help, hints, translations, docs

**Files:**
- Modify: `src/ui/22_cfg_actions.inc` (Help text, ~716–800), `src/ui/29_chat_view.inc` (`chatShortcutHintText`, ~1945–1990), `lang/*.lang` (21 files), `src/i18n_builtin.h` (regenerated), `docs/USE.md` (Main screen / Channel list / Direct Messages / Unread indicators), `docs/SHORTCUTS.md` (D rows, Alt+D, CardputerZero numbers, P4 and Tanmatsu F-key tables, M9 buttons, DM modal notes), `README.md` if it lists screens

- [ ] **Step 1:** Remove the `(D) Direct Messages` line from both Help strings and `(D)M` from each hint string; add the new copy from Global Constraints.
- [ ] **Step 2:** In every `lang/*.lang`: rewrite the changed keys and their translations the same way (drop the DM line/segment), add translations for the new strings; keep files sorted. Regenerate with `python3 tools/gen_lang_builtin.py`.
- [ ] **Step 3:** Docs: "Direct Messages" section becomes how DMs appear in the conversation list, New DM..., and DM Actions → Delete conversation; F-key/number/chord tables shifted as in Task 6.
- [ ] **Step 4:** `pio test -e native` (whole native suite, catches i18n/placeholder fallout) → PASS; `pio run -e <test board>` → SUCCESS. Commit `docs: DMs live in the conversation list`.
