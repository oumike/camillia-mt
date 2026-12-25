# Chat Server List with Info Popup Implementation Plan

> **Revised (user, 2026-12-24):** the dropdown stays. The selected server's details (node id and short name, hops, RSSI/SNR, shared channels; "Not heard in this search" for previous servers) show below it, above Cancel/Select, and update as the selection moves. No list rows, info button or info popup.

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the chat server picker's dropdown with a scrolling list of servers, each with an info button that opens a popup (names, id, hops, signal, shared channels, "Use this server").

**Architecture:** The scan already records one `csc::ScanHit` per server; it gains the shared channel names and the ANNOUNCE's RSSI/SNR (host-tested in `cs_client`). The picker modal in `src/ui/12_cfg_beacon_lang.inc` swaps its `lv_dropdown` for a scrollable container of row buttons painted with the existing `paintPickerRows`, plus a second modal for info. Keys are routed in `src/ui/24_keyboard.inc`.

**Tech Stack:** C++17, LVGL 9, PlatformIO (`tdeck`), host tests via `tests/run.sh`.

**Spec:** `docs/superpowers/specs/2026-12-24-chat-server-list-design.md`

## Global Constraints

- Client-only: no camillia-chat-server or protocol change.
- Row text: name (long, else short, else `!%08lx`) and, for a search, `, 1 hop` / `, %u hops`; nothing else.
- Server in use marked; a server sharing none of your channels dimmed and refused with "That server shares none of your channels".
- Keys: Up/Down move, Enter picks, Right (`KEY_NEXT_CHAN`) or `i` opens info, close key cancels; in info, Enter = "Use this server", close key back to the list.
- Previous servers: info shows names, node id and "Not heard in this search" only.
- T-Deck Pro (`DEVICE_TDECK_PRO`) keeps its black-on-white styling, as the existing `cs*` modal helpers do.

## Review Focus

- A server announcing a channel name of exactly 11 chars: the stored name must stay NUL-terminated (test in Task 1).
- The same server answering twice in one scan: shared names and signal come from the newest ANNOUNCE (test in Task 1).
- 8 servers heard on a 240x320 panel: the list must scroll and the selected row stay in view (`PICKER_SCROLL_VIEW`); check on device.
- Info open while the Config screen closes: `closeCsServerModals()` must close the info modal too.
- Zero rows ("None heard"): Enter/Right/`i` do nothing, no info button.

---

### Task 1: Scan hits carry shared channel names and signal

**Files:**
- Modify: `src/cs_client.h`, `src/cs_client.cpp`, `src/core/mesh_rx.cpp` (~1116)
- Test: `tests/test_cs_client.cpp`

**Interfaces:**
- Produces:
  - `struct ScanHit { uint32_t node; char shortName[5]; uint8_t hops; uint8_t shared; char sharedNames[MAX_LOCAL][12]; int16_t rssi; float snr; };` — `sharedNames[0..shared-1]` are the ANNOUNCE's names of the matched channels, in local channel order.
  - `void Client::onAnnounce(uint32_t from, uint8_t hopsTravelled, const csp::Announce &a, uint32_t nowMs, int16_t rssi = 0, float snr = 0.f);`

- [ ] **Step 1: Write the failing tests** in `tests/test_cs_client.cpp` (register both in the suite's main):
  - `testScanHitKeepsSharedNamesAndSignal`: scan, `onAnnounce(0xAAAA, 1, announce("ONE", {0x1111, 0x3333}), 1000, -91, 6.5f)` (both ids local in `ME_IDS`), then `onAnnounce(0xAAAA, 2, announce("ONE", {0x1111}), 2000, -80, -3.25f)`. Assert `shared == 1`, `sharedNames[0]` equals the name the `announce()` helper gives `0x1111`, `rssi == -80`, `snr == -3.25f`.
  - `testScanHitSharedNameElevenChars`: an Announce whose matched channel name is 11 chars (`"abcdefghijk"`); assert `strlen(h.sharedNames[0]) == 11`.
  Check how the `announce()` helper names channels and build the Announce by hand where it can't set a name.
- [ ] **Step 2:** `tests/run.sh test_cs_client` → FAIL (no `sharedNames` / too many arguments).
- [ ] **Step 3: Implement.** Pass `rssi`/`snr` to `recordHit`; there, fill `sharedNames` from `a.ch[k].name` for each matched local channel (copy at most 11 chars, NUL-terminate), set `rssi`, `snr`. In `mesh_rx.cpp`, call `s_csClient.onAnnounce(pkt.hdr.from, hops, a, now, (int16_t)pkt.rssi, pkt.snr)`.
- [ ] **Step 4:** `tests/run.sh` → all suites pass.
- [ ] **Step 5: Commit** `src/cs_client.h src/cs_client.cpp src/core/mesh_rx.cpp tests/test_cs_client.cpp` — "Chat server scan: keep shared channel names and signal".

### Task 2: List and info popup

**Files:**
- Modify: `src/ui/12_cfg_beacon_lang.inc` (picker section), `src/ui/24_keyboard.inc` (~1421), `docs/USE.md` (Chat Server Node, ~2396)

**Interfaces:**
- Consumes: `csc::ScanHit` (Task 1), `chatServerChannelCount()`, `csModalCreate`, `csModalLabel`, `csModalDelete`, `paintPickerRows(rows, n, sel, PICKER_SCROLL_VIEW)`, `csPickName`.
- Produces (file-static in `12_cfg_beacon_lang.inc`):
  - `CsPickRow` gains `char sharedNames[csc::MAX_LOCAL][12]; int16_t rssi; float snr;` (filled from hits in `csScanTick`; zero for previous servers).
  - `s_csPickRowObjs[...]`, `s_csPickSel` replace `s_csPickDropdown`.
  - `static void csPickMove(int delta)` (replaces `stepCsPick`), `static void csPickSelect()` (acts on `s_csPickSel`), `static void openCsInfoModal(int idx)`, `static void closeCsInfoModal()`, `static void csInfoUse()`, `s_csInfoBackdrop`, `s_csInfoModal`.

- [ ] **Step 1: List.** In `openCsPickModal`, after the title: a column container (`lv_pct(100)` wide, height = 4 row heights capped at the panel's height minus title/hint/buttons, `LV_OBJ_FLAG_SCROLLABLE`, vertical). Each row: an `lv_btn` (style as the Choice rows, `LV_FLEX_FLOW_ROW`, space-between) holding a name label (`LV_LABEL_LONG_DOT`, `flex_grow 1`; `"✓ "`-style mark via `LV_SYMBOL_OK " "` prefix for the server in use; dim text colour `0x7F93B5` when `s_csPickHeard && shared == 0`) and a small info button labelled `"i"` (24x20) whose click opens info for that row. Row click selects and calls `csPickSelect()`. Initial selection = the server in use, else 0. Empty: a single dim label "None heard" / "No previous servers", no rows. Hint (non-touch): `Up/Down=Move  Enter=Select  Right/i=Info  %s=Cancel`. Keep the touch Cancel/Select row.
- [ ] **Step 2: Info popup.** `openCsInfoModal(idx)` over the picker (`csModalCreate`, max width 280): title = `csPickName`; lines: `Short name: %s` (row name or "-"), `Node: !%08lx`; when `s_csPickHeard`: `Hops: %u`, `Signal: %d dBm, SNR %.1f dB` (omit when rssi == 0), `Shares %u of your %d channels:` then one line per name (or "Shares none of your channels"); otherwise `Not heard in this search`. Touch: Back / "Use this server" button row (`appendHeltecCancelSaveRow`), Use disabled when heard and shared == 0. Hint (non-touch): `Enter=Use  %s=Back`. `csInfoUse()` closes info and runs `csPickSelect()` on that row.
- [ ] **Step 3: Keys** in `24_keyboard.inc`, before the `s_csPickModal` block: if `s_csInfoModal` — close key → `closeCsInfoModal()`; Enter/roller → `csInfoUse()`; else swallow. In the picker block: Up/Down → `csPickMove(∓1)` (respect `invertScrollNav`); `KEY_NEXT_CHAN` or `'i'`/`'I'` → `openCsInfoModal(s_csPickSel)` when rows exist. `closeCsServerModals()` closes info first.
- [ ] **Step 4: Docs.** Update the Find new servers / Use previous servers bullets in `docs/USE.md`: list with name, hops, check mark for the server in use, dimmed rows, info button and its contents, keys.
- [ ] **Step 5: Verify.** `tests/run.sh` (all pass) and `pio run -e tdeck` (SUCCESS, no new warnings).
- [ ] **Step 6: Commit** the three files — "Chat server picker: scrolling list with info popup".
- [ ] **Step 7: Flash** the T-Deck Plus (`pio run -e tdeck -t upload --upload-port /dev/cu.usbmodem101`) — the user asked for it — and check the boot log.
