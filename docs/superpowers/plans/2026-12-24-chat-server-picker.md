# Chat Server Picker and Automatic Find Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Tapping Config → Mesh Services → Chat Server Node offers "Find new servers" (30 s pie countdown, then a picker of servers heard) or "Use previous servers" (picker of known servers); a new "Automatic Find Chat Server" row lets a node whose server failed a catch-up switch to the first other server that answers.

**Architecture:** All rules live in the pure-C++ `csc::Client` (scan state, round-failure semantics, Automatic Find) and a new pure-C++ known-server list `cs_known`, both host-tested. `src/core/mesh_rx.cpp` glues them to radio, config and live feed and exposes a small API; the LVGL fragments only draw.

**Tech Stack:** C++17, Arduino/ESP32 (PlatformIO), LVGL 8, host tests via `tests/run.sh`.

**Spec:** `docs/superpowers/specs/2026-12-24-chat-server-picker-design.md`

## Global Constraints

- No change to camillia-chat-server.
- Search: DISCOVER broadcast on the discovery channel (`chanIdx -1`, `to 0xFFFFFFFF`, hop limit `DISCOVERY_HOPS`) at 0 s and 15 s; window 30 s (`SCAN_MS = 30000`, `SCAN_SECOND_MS = 15000`).
- Known list: max 8 entries (`cs_known::CAP = 8`), most recent first, id + short name (≤4 chars + NUL).
- Automatic Find: default Off; `CHAT_SERVER_FLAG_AUTO_FIND 0x02` in `chatServerFlags`.
- `RhinoConfig`: append only, at the previous `sizeof`, with a `static_assert` like `pagerPowerLimit`'s; an older blob reads as an empty list.
- YAML under `module_config: chatServer:` — `autoFind: true|false` and `known: !a1b2c3d4 RiCs, !11223344 Bob` (one line, newest first, name optional).
- Strings (exact): "Find new servers", "Use previous servers", "Finding chat servers", "Listening for chat servers...", "%d s left", "Chat servers heard", "Previous chat servers", "None heard", "No previous servers", "Chat server: %s", "Automatic Find Chat Server: %s", "Chat server %s not answering, switched to %s" (green), "Chat server %s not answering, no other server found" (grey).
- Off while licensed; row shows the existing disabled message when mode is Off or licensed.
- Board scope: all boards (shared UI); keep any board-specific styling behind existing `DEVICE_*` guards as the neighbouring modals do.
- Never flash; build only the board the user tests on (mesh-deck) plus tdeck.

## Review Focus

1. **A dead server with Automatic Find on, in Manual-only mode**: nothing happens until the user starts a catch-up; then the switch happens after that one failed round. Test: `testAutoFindManualModeOnlyOnUserCheck` (Task 3).
2. **Partial round** (one channel answered, the next request timed out twice): must not trigger a switch. Test: `testPartialRoundIsNotFailure` (Task 1).
3. **Search started with no server set, user cancels**: client must not have adopted a server, and first-found resumes after. Test: `testScanWithNoServerDoesNotAdopt` (Task 2).
4. **Restoring an older `config.yaml` without `known`/`autoFind`**, and an older NVS blob: list empty, Automatic Find off, existing `manual` flag preserved. Tests: `testYamlMissingKeys` (Task 4) and the `static_assert` (Task 5).
5. **The background search hears only the failed server**: no switch, no "no other server" notice. Test: `testAutoFindOldServerAnswersSearch` (Task 3).

---

### Task 1: Round-failure semantics

**Files:**
- Modify: `src/cs_client.h`, `src/cs_client.cpp`
- Test: `tests/test_cs_client.cpp`

**Interfaces:**
- Produces: private `bool _answeredThisRound`; `timedOut` retries a `WAIT_DISCOVER` that was sent to the current server once (same `_retries`/`REQUEST_RETRIES` counter); private `void roundFailed(uint32_t nowMs)` called where `timedOut` gives up, which Task 3 extends. A round "failed" only if `!_answeredThisRound`.

- [ ] **Step 1: Write failing tests** `testDirectedDiscoverIsRetriedOnce` (server set, no channels known: poll → DISCOVER to server; advance `REPLY_TIMEOUT_MS`; poll → a second DISCOVER to the server, not a give-up; `_unanswered` unchanged until the second timeout) and `testPartialRoundIsNotFailure` (two shared channels; channel 0 answered with a LAST batch; channel 1 request and its retry time out → round ends, but `failedRounds()` test accessor stays 0).
- [ ] **Step 2: Run** `cd tests && ./run.sh test_cs_client` — expect FAIL.
- [ ] **Step 3: Implement.** Set `_answeredThisRound=false` in `startRound`, true in `answered()` when a round is active. Add `uint32_t failedRounds() const` (count of rounds ending with no answer) for tests and for Task 3.
- [ ] **Step 4: Run** `./run.sh test_cs_client test_cs_proto` — PASS (all existing checks still pass).
- [ ] **Step 5: Commit** `git commit -s -m "cs_client: a round fails only when the server answered nothing; retry directed DISCOVER" -- src/cs_client.h src/cs_client.cpp tests/test_cs_client.cpp`

### Task 2: Scan state in the client

**Files:** Modify `src/cs_client.h`, `src/cs_client.cpp`; Test `tests/test_cs_client.cpp`

**Interfaces:**
- Produces:
  ```cpp
  struct ScanHit { uint32_t node; char shortName[5]; uint8_t hops; uint8_t shared; };  // shared = # local channels it has
  constexpr int SCAN_CAP = 8;
  constexpr uint32_t SCAN_MS = 30000, SCAN_SECOND_MS = 15000;
  void startScan(uint32_t nowMs, bool background = false);   // ends an active round quietly
  void cancelScan();
  bool scanActive() const;
  bool scanDone() const;              // finished (not cancelled) and results unread
  int  scanResults(ScanHit *out, int cap) const;
  uint32_t scanEndsAtMs() const;
  ```
  `poll` sends the two broadcast DISCOVERs while scanning and no catch-up packets; `onAnnounce` records every ANNOUNCE while scanning (newest duplicate wins) and, while scanning with `_server == 0`, does **not** adopt a server.

- [ ] **Step 1: Failing tests** `testScanSendsTwoDiscovers` (poll at 0 → broadcast DISCOVER hop `DISCOVERY_HOPS`; at 14 s nothing; at 15 s second; at 30 s `scanActive()==false`, `scanDone()==true`), `testScanCollectsServers` (three ANNOUNCEs from two nodes → 2 hits, newest kept, `shared` counts correct, hops recorded), `testScanEndsActiveRoundQuietly` (round in progress → `startScan` → no REQUEST sent during scan, no notice, round due again at `now+AUTO_INTERVAL_MS` in AUTO), `testScanWithNoServerDoesNotAdopt` (no server; scan hears one → `serverId()==0`; `cancelScan()`; next ordinary ANNOUNCE adopts it as today), `testCancelScanClearsResults`.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement** per the interface. Scan takes priority over discovery and rounds in `poll`.
- [ ] **Step 4: Run** `./run.sh test_cs_client` — PASS.
- [ ] **Step 5: Commit** `"cs_client: 30-second scan that collects every chat server heard"`.

### Task 3: Automatic Find in the client

**Files:** Modify `src/cs_client.h`, `src/cs_client.cpp`; Test `tests/test_cs_client.cpp`

**Interfaces:**
- Consumes: `roundFailed` (Task 1), `startScan(now, true)` / scan hits (Task 2).
- Produces: `void setAutoFind(bool on); bool autoFind() const;` extra `begin` parameter `bool autoFind` (default false); notices `NOTICE_SWITCHED` and `NOTICE_NO_ALTERNATIVE`; `uint32_t previousServer() const` (the server switched away from, for the notice text).

- [ ] **Step 1: Failing tests**
  - `testAutoFindSwitchesAfterOneFailedRound` — auto-find on, server A, round fails → background scan starts; ANNOUNCE from B sharing a channel → `serverId()==B`, `manual()==true`, `takeNotice()==NOTICE_SWITCHED`, `previousServer()==A`, scan ends at once (first wins).
  - `testAutoFindSkipsServersWithoutSharedChannels` — ANNOUNCE from C sharing none ignored; then B adopted.
  - `testAutoFindOldServerAnswersSearch` — ANNOUNCE from A during the background scan → stays A, scan ends, no notice.
  - `testAutoFindNoAlternative` — nothing heard for 30 s → stays A, `NOTICE_NO_ALTERNATIVE` once; a second failed round → another scan, no second notice; A answers later → a third failure would notice again.
  - `testAutoFindReplacesUnreachableNotice` — with auto-find on, 3 failed rounds never push `NOTICE_UNREACHABLE`; with it off they do (existing behaviour).
  - `testAutoFindManualModeOnlyOnUserCheck` — MODE_MANUAL, auto-find on: no packets until `checkNow`; failed round → scan.
  - `testAutoFindOffDoesNothing` — round fails, no scan.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `./run.sh test_cs_client` — PASS.
- [ ] **Step 5: Commit** `"cs_client: Automatic Find switches after a failed catch-up"`.

### Task 4: Known chat server list

**Files:**
- Create: `src/cs_known.h`, `src/cs_known.cpp`, `tests/test_cs_known.cpp`, `tests/native/test_cs_known/test_main.cpp` (copy of the `test_cs_client` wrapper with names changed)

**Interfaces:**
- Produces:
  ```cpp
  namespace cs_known {
  constexpr int CAP = 8;
  struct Entry { uint32_t node; char name[5]; };          // node 0 = empty slot
  struct List  { Entry e[CAP]; };                         // POD, stored in RhinoConfig
  int  count(const List &l);
  void touch(List &l, uint32_t node, const char *name);   // insert/move to top; name null or "" keeps a stored name
  size_t toYaml(const List &l, char *out, size_t cap);    // "!a1b2c3d4 RiCs, !11223344 Bob"
  void fromYaml(List &l, const char *line);               // clears first; ignores bad tokens; caps at 8
  }
  ```

- [ ] **Step 1: Failing tests** `testTouchOrdersNewestFirst`, `testTouchMovesExistingToTop`, `testCapDropsOldest` (9 touches → 8, first one gone), `testTouchKeepsNameWhenNoneGiven`, `testYamlRoundTrip`, `testYamlNameOptionalAndBadTokens` (`"!a1b2c3d4, junk, !11223344 Bob"` → 2 entries), `testYamlMissingKeys` (`fromYaml(l, "")` → empty), `testNameTruncatedTo4`.
- [ ] **Step 2: Run** `./run.sh test_cs_known` — FAIL (no module).
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** — PASS.
- [ ] **Step 5: Commit** `"cs_known: list of chat servers this node has used"`.

### Task 5: Config, persistence and radio glue

**Files:**
- Modify: `src/config_io.h` (append `cs_known::List chatServerKnown;` + trailing pad after `_reservedPad28`; `#define CHAT_SERVER_FLAG_AUTO_FIND 0x02`), `src/config_io.cpp` (static_assert at previous sizeof; defaults zeroed; YAML export `autoFind`/`known`; import both, `autoFind` sets/clears only bit 1), `src/core/mesh_rx.cpp`, `src/core/mesh_rx.h`, `src/web_config/05_config_page.inc`, `src/web_config/06_onboarding_save.inc`

**Interfaces:**
- Consumes: Tasks 2–4.
- Produces (`mesh_rx.h`):
  ```cpp
  bool chatServerStartScan();                      // false when off/licensed
  void chatServerCancelScan();
  bool chatServerScanActive();
  int  chatServerScanSecondsLeft();
  bool chatServerTakeScanResults(csc::ScanHit *out, int cap, int *n);   // true once when a user scan finishes
  void chatServerSetAutoFind(bool on);
  bool chatServerAutoFind();
  // chatServerSetManual(nodeId) also touches the known list.
  ```
- `csSyncConfig()` preserves `CHAT_SERVER_FLAG_AUTO_FIND`, and touches the known list whenever the client's server changes (first-found, picked, web, switched), using the short name from the last ANNOUNCE (`Client` exposes `serverShortName()`).
- Notice loop: `NOTICE_SWITCHED` → green "Chat server %s not answering, switched to %s"; `NOTICE_NO_ALTERNATIVE` → grey "Chat server %s not answering, no other server found". Background scans never produce `chatServerTakeScanResults`.
- Web config: checkbox `cs_autofind` "Automatic Find Chat Server" under Modules → Chat Server; saved via the existing queued path (`webCfgQueue...`/`serviceWebChatServer`) so the client is updated on the UI thread.

- [ ] **Step 1:** Implement config + YAML; add round-trip check in the existing config host test if one covers `module_config` (grep `tests/` for `chatServer:`); otherwise rely on Task 4's YAML tests.
- [ ] **Step 2:** Implement mesh_rx glue and web checkbox.
- [ ] **Step 3: Build** `pio run -e mesh-deck` and `pio run -e tdeck` — SUCCESS; `cd tests && ./run.sh` — all suites PASS.
- [ ] **Step 4: Commit** `"Chat server: known list, Automatic Find setting, scan API"`.

### Task 6: Config screen UI

**Files:**
- Modify: `src/ui/01_core.inc` (`CFG_ACTION_CS_AUTO_FIND` after `CFG_ACTION_CS_SERVER`, and its disabled-reason case near line 3851), `src/ui/08_cfg_panel.inc` (add the row after `CFG_ACTION_CS_SERVER`), `src/ui/03_wifi_ota.inc` (row label "Automatic Find Chat Server: On/Off"), `src/ui/22_cfg_actions.inc` (new `CFG_ACTION_CS_SERVER` behaviour; `CFG_ACTION_CS_AUTO_FIND` toggles and persists), `src/ui/24_keyboard.inc` (key routing for the new modals), new modal code in the fragment that holds similar config modals (`src/ui/12_cfg_beacon_lang.inc` style, placed after its dependencies).

**Interfaces:**
- Consumes: Task 5 API.
- Patterns to copy:
  - choice popup: `openNodesActionMenuFor` (`17_nodes_actions.inc:1713`) style list of actions, three rows: "Find new servers", "Use previous servers", "Cancel".
  - picker: the language modal (`12_cfg_beacon_lang.inc` ~1680–1750): title, `lv_dropdown`, Cancel/Select (`appendHeltecCancelSaveRow` on touch-only builds, key hint otherwise), key routing at `24_keyboard.inc:1416`.
  - countdown: new modal with an `lv_arc` sized ~80 px, arc width = radius, value = seconds left out of 30, a "%d s left" label, "Listening for chat servers..." and Cancel; refreshed from the existing UI tick; when `chatServerTakeScanResults` returns true it closes and opens the picker with those hits.
- Picker rows: `<name> !xxxxxxxx` where name = node-list long/short name if known, else stored/announced short name; heard-list rows append ` · N hops · S of T ch`; hits with `shared==0` appear with a "(no shared channels)" suffix and Select is refused on them with status "That server shares none of your channels"; current server suffixed " *". Empty → single "None heard"/"No previous servers" option and Select disabled.
- Select → `chatServerSetManual(node)`, `persistConfigToPrefs()`, status "Chat server: %s".

- [ ] **Step 1:** Implement rows, popup, countdown, picker, key routing.
- [ ] **Step 2: Build** `pio run -e mesh-deck` and `pio run -e tdeck` — SUCCESS.
- [ ] **Step 3: Commit** `"Config: chat server picker, search countdown, Automatic Find row"`.

### Task 7: Docs

**Files:** Modify `docs/USE.md` (chat server section), commit the spec and this plan.

- [ ] **Step 1:** In USE.md: replace the Chat Server Node bullet (drop the stale "Nodes → Chat Server" sentence) with the popup, search and picker; add an Automatic Find bullet (off by default; one failed catch-up; first server sharing a channel; messages); add `autoFind` and `known` to the backup bullet.
- [ ] **Step 2: Commit** `git commit -s -- docs/USE.md docs/superpowers/specs/2026-12-24-chat-server-picker-design.md docs/superpowers/plans/2026-12-24-chat-server-picker.md`.
