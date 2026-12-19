# Global channel: implementation plan

Spec: `docs/superpowers/specs/2026-12-18-global-channel-design.md`.
Base: `642fa4f`. Test boards: `m9`, `tdeck`. Host tests: `bash tests/run.sh`.

Every task ends with a commit (`git commit -s`, Copilot trailer, explicit
paths). Pure logic is test-first: write the failing test, run it red, make it
green.

## Decisions taken while planning

- **Gate.** `GLOBAL_CHANNEL_ENABLED` (config.h) is 0 on
  `DEVICE_CARDPUTER_LORA_HAT` (cardputer-cap) and 1 elsewhere, overridable
  with `-D`. Off, `MAX_CHANNELS` stays `MESH_CHANNELS + 2` and no Global code
  is compiled; `CHAN_GLOBAL` is still defined (as -100) so shared code can
  compare against it without `#if`.
- **Key.** The real Global key lives outside `CHANNEL_KEYS`. The
  `CHANNEL_KEYS[CHAN_GLOBAL]` slot is a keyless virtual entry like DM/ANN, so
  `decryptPacket()` can never match a LoRa packet to Global and licensed-mode
  key stripping cannot touch it. No AEAD: broadcasts are signed like any other
  channel.
- **RX tagging.** The bridge has a separate inject callback for Global;
  `mesh_rx` sets a file-static `s_rxFromGlobal` while it runs the shared
  `processMeshPacket()` path, the same way `s_rxFromRadio` works.
- **Hops.** Global packets are published with hop_limit 0 / hop_start 0 and
  are never relayed anywhere.
- **History.** Persisted like the mesh channels (user decision, follow-up
  task): `gch::persistsHistory(chanIdx, MESH_CHANNELS, CHAN_GLOBAL)` decides
  which slots `ChannelMgr` writes, and Global is stored as
  `/camillia/channels/ch<CHAN_GLOBAL>.log` in the unchanged line format. The
  dirty-mark arrays grow to `MAX_CHANNELS`; mesh files keep their names, so
  saved history loads as before and older firmware skips the Global file.
- **Licensed mode.** Global chat and nodeinfo stay on. DMs keep the LoRa path
  in licensed mode (PKI is off there, so there is nothing to send on the PKI
  topic).
- **Global sighting.** A packet on Global marks the node `lastHeardViaGlobal`
  unless it was heard on LoRa within the last 30 minutes; a LoRa packet clears
  the flag. Both fields are RAM only.
- **Configured broker guard.** The configured connection drops anything
  under `msh/US/Camillia/2/e/Global/`, so a user channel that happens to be
  named "Global" on a broker carrying the Camillia tree can never move Global
  traffic onto LoRa.

## Task 1: pure module `gch` (TDD)

Files: `src/global_channel.h`, `src/global_channel.cpp`,
`tests/test_global_channel.cpp`, `tests/native/test_global_channel/test_main.cpp`,
`platformio.ini` (`[env:native] build_src_filter`).

```cpp
namespace gch {
constexpr const char *kHost = "mqtt.sumat.org"; constexpr uint16_t kPort = 1883;
constexpr const char *kUser = "meshdev", *kPass = "large4cats";
constexpr const char *kRoot = "msh/US/Camillia";
constexpr const char *kChannelName = "Global";   // wire and display name
constexpr const char *kPkiChannel  = "PKI";
extern const uint8_t kPsk[32];
constexpr const char *kOfflineHint = "Offline: Global needs internet";
constexpr uint32_t kRadioGraceMs = 30UL * 60UL * 1000UL;

bool buildPublishTopic(char *out, size_t cap, const char *chan, uint32_t nodeId);
bool buildSubscription(char *out, size_t cap, const char *chan);   // <root>/2/e/<chan>/#
bool isGlobalTopic(const char *topic);   // under <root>/2/e/Global/
enum class Envelope : uint8_t { Drop, Channel, PkiToUs };
Envelope classifyEnvelope(const char *channelId, uint32_t to, uint32_t myNode,
                          uint32_t from, bool encrypted);
struct Gate { bool compiled, wifiEnabled, globalEnabled, haveNodeId, haveSsid, staUp; };
bool shouldRun(const Gate &g);
enum class DmRoute : uint8_t { Lora, Global, GlobalOffline };
DmRoute dmRoute(bool lastHeardViaGlobal, bool licensed, bool globalUp);
bool markViaGlobal(uint32_t nowMs, uint32_t lastRadioHeardMs);
bool nodeInfoDue(bool connectedEdge, uint32_t nowMs, uint32_t lastSentMs,
                 uint32_t intervalS, bool everSent);
}
```

Tests: topic strings and truncation; `isGlobalTopic` on Global, PKI, other
channels, prefix tricks (`.../Globalx/`); classify: our own echo dropped,
plaintext dropped, `Global` → Channel, `PKI` to us → PkiToUs, `PKI` to someone
else dropped, unknown channel dropped; gate truth table; DM route table; grace
window including millis wrap and never-heard (0); nodeinfo due on edge, on
interval, never before interval.

## Task 2: config.h gate and channel indices

`src/config.h`: `GLOBAL_CHANNEL_ENABLED`, `CHAN_GLOBAL`, `MAX_CHANNELS`.
`src/mesh_proto.cpp`: virtual `CHANNEL_KEYS[CHAN_GLOBAL]` entry.

## Task 3: Global key and decrypt helper

`src/mesh_proto.h/.cpp`: `const ChannelKey &globalChannelKey();`
`bool decryptChannelPayload(const ChannelKey &, const MeshHeader &,
const uint8_t *cipher, size_t len, uint8_t *plain, size_t &plainLen);`

## Task 4: `globalEnabled` config field

`RhinoConfig` append (`bool globalEnabled` + 3 pad bytes after
`_reservedPad23`, static_asserts), default true, YAML `global_enabled`
export/import, device settings toggle (MQTT section), web checkbox + save.

## Task 5: bridge, second connection

`src/mqtt_bridge.h/.cpp`: `Conn` struct used twice. New API
`mqttGlobalSetInject`, `mqttGlobalConnected`, `mqttGlobalPublish(hdr, cipher,
len, chan)`, `mqttGlobalConfigChanged`, `mqttGlobalTakeConnectedEdge`. One
blocking connect per loop pass across both connections. Configured connection
drops `gch::isGlobalTopic` topics.

## Task 6: RX

`src/core/mesh_rx.cpp`: `globalDownlinkInject()`; `s_rxFromGlobal`; in
`processMeshPacket()`: bypass ignoreMqtt, no relay, no uplink to the
configured broker, no beacon/traceroute side effects, text to `CHAN_GLOBAL`,
routing acks back over Global. `src/node_db.h`: RAM-only
`lastHeardViaGlobal`, `lastRadioHeardMs`.

## Task 7: TX

`ChannelMgr::sendGlobalText`, `ChannelMgr::sendGlobalNodeInfo`,
`DmMgr::sendDm` routing via `gch::dmRoute`.

## Task 8: nodeinfo scheduler

`src/core/announce.cpp`: `globalNodeInfoService()` called from the core loop.

## Task 9: device UI

Chat-tab helpers in `src/ui/01_core.inc` (`globalTabShown`, `isChatTab`,
`stepChatTab`); button arrays sized `MAX_CHANNELS`; drawer button for Global
(hidden while disabled); keyboard/touch navigation through the helpers;
compose refuses with the offline hint; Actions on Global shows only Disable
→ confirm → off, save, drop, go to channel 0.

## Task 10: web chat

`/chat-targets` lists Global while enabled; `/chat-data` and send accept it.

## Task 11: wiring and docs

`linux/CMakeLists.txt` (new source), docs (MQTT/channel user docs).

## Validation

`bash tests/run.sh`, python unit tests, `pio run -e m9`, `pio run -e tdeck`,
code review of `git diff 642fa4f...HEAD`.

## Task 12: Persist Global history (follow-up, user decision)

**Files:** `src/global_channel.h/.cpp`, `tests/test_global_channel.cpp`,
`src/channel_mgr.h/.cpp`, spec item 9, `docs/USE.md`.

1. Test first: `testPersistsHistory` — mesh slots and the Global slot
   persist; DM, Live, out-of-range and a negative (gated-off) Global slot
   do not. Run `tests/run.sh`; it fails to link.
2. Add `bool gch::persistsHistory(int chanIdx, int meshCount, int globalSlot)`.
   Tests pass.
3. `ChannelMgr`: size `_dirtySinceMs`/`_dirtyTouchedMs` by `MAX_CHANNELS`;
   `_markPersistDirty`, `persistenceDirty`, `servicePersistence`,
   `flushPersistence`, `loadPersisted` (directory scan + load loop) and the
   wipe in `clearAllMessages` iterate `MAX_CHANNELS` filtered by
   `persistsHistory`. File name and line format unchanged.
4. Build wio-tracker-l2, m9, tdeck; run the host suites.

## Task 13: Mute and Location on Global (follow-up, user decision)

**Files:** `src/global_channel.h/.cpp`, `tests/test_global_channel.cpp`,
`src/config_io.h/.cpp`, `src/web_config/05_config_page.inc`,
`06_onboarding_save.inc`, `src/channel_mgr.h/.cpp`, `src/core/announce.cpp`,
`src/ui/17_nodes_actions.inc`, `18_live_tools_mecp.inc`, `24_keyboard.inc`,
`27_rx_relay.inc`, spec item 8a, `docs/USE.md`.

1. Tests first: `testSharesLocation` (master switch, enabled, Global flag,
   connected all required) and `testPositionPrecision` (capped at the
   public ceiling). Fail, then add `gch::sharesLocation` and
   `gch::positionPrecision`.
2. Append `bool globalMuted, globalShareLocation` + `_reservedPad25[2]` to
   `RhinoConfig` after `_reservedPad24`, with offset/size static_asserts;
   defaults false; YAML `global_mute`/`global_share_location`; web
   checkboxes `global_mute`/`global_loc` in the MQTT section.
3. `channelIsMuted(CHAN_GLOBAL)` reads `globalMuted`; the Actions toggles
   branch on `isGlobalTab`; the modal builds Mute, Location and (Global only)
   Disable; keyboard M/L/Enter as mesh, D disables.
4. `ChannelMgr::sendGlobalPosition()` publishes via `publishGlobalFrame()`;
   the announce sweep gets one slot after the mesh channels for Global.
5. Build wio-tracker-l2, m9, tdeck; run the host suites.

## Task 14: Join messages on Global (follow-up, user decision)

**Files:** `src/global_channel.h/.cpp`, `tests/test_global_channel.cpp`,
`tests/test_global_join_local.py`, `src/config_io.h/.cpp`,
`src/core/mesh_rx.cpp`, `src/web_config/05_config_page.inc`,
`06_onboarding_save.inc`, `07_api_ui.inc`, `src/web_app_assets.h`,
`src/ui/01_core.inc`, `17_nodes_actions.inc`, `18_live_tools_mecp.inc`,
`24_keyboard.inc`, spec item 11, `docs/USE.md`.

1. Tests first: `testJoinStep`, `testJoinPending`, `testFormatJoinLine`.
   Fail, then add `gch::joinStep`, `gch::JoinPending`, `gch::formatJoinLine`.
2. Append `bool globalJoinMsgs` + `_reservedPad26[3]` to `RhinoConfig`,
   static_asserts, default true, YAML `global_join_messages`, web
   `global_join`.
3. `mesh_rx.cpp`: note whether the sender was known before
   `Nodes.updateFromPacket`; `globalJoinNote()` runs for Global packets
   before the port switch (after `updateUser` for NodeInfo) and only adds a
   sender-0 line to `CHAN_GLOBAL`, restoring `unread`. The python test pins
   its calls to an allowlist (local only).
4. `/chat-data` flags Global's sender-0 lines `sys`; the web chat renders
   them as centred system lines.
5. Actions: "Join messages: On/Off" button (Global only), key J.
6. Build wio-tracker-l2, m9, tdeck; run the host suites.
