# Global channel: an internet-only Camillia chat

Date: 2026-12-18. Status: draft for approval. Branch: `global-channel`.

## Intent

Every Camillia user can talk to every other Camillia user, wherever they
are, on one built-in channel called **Global**. It travels only over the
internet (MQTT), never over LoRa, so it costs no airtime and works whether
or not the user has a local mesh nearby.

## What the user sees

- A **Global** entry in the channel drawer, after the mesh channels and
  next to DMs and Live. Messages, sender names, unread counts and replies
  work as on any other channel.
- Nodes heard on Global appear in the node list the way other MQTT-heard
  nodes do (marked as heard via MQTT), with names from their nodeinfo.
- With no internet (WiFi off, no STA link, or broker not connected) the
  chat stays readable but the compose box is disabled and shows
  "Offline: Global needs internet". It re-enables on its own when the
  connection comes up.
- The chat's **Actions** screen gets one more action, **Disable**, shown
  only on Global. It confirms, then removes Global from the drawer, closes
  its broker connection and stops its broadcasts.
- **Re-enable:** a "Global Channel" toggle in device settings (Config >
  Channels & Security, beside the mesh channels) and a "Global channel" checkbox in the web config. It is on by
  default.
- Web config chat lists Global alongside the mesh channels; history and
  sending work the same as for other channels (sending is refused while
  offline).

## Decided (by the user)

- Display name **Global**. Broker `mqtt.sumat.org`, port 1883, user
  `meshdev`, password `large4cats`, root topic `msh/US/Camillia`. None of
  these are user-configurable.
- The user's own MQTT settings (server, credentials, root, enable) are
  unaffected and keep serving every other channel, even when they point
  at a different broker.
- Messages are standard Meshtastic MQTT: encrypted `ServiceEnvelope`s on
  `msh/US/Camillia/2/e/<channel>/!<node id>`.
- Nodes send nodeinfo broadcasts on Global, like on other channels.
- Never uses LoRa. Read-only without internet.
- **Camillia only:** a private key built into the firmware, not the
  public default key. (It is in our open-source code, so this keeps out
  casual stock-Meshtastic traffic, not a determined reader.)
- Approach A (below).
- Test boards: `m9` and `tdeck` (T-Deck Plus).

## Goals, non-goals, anti-goals

Goals: the above, on every board that builds the MQTT bridge except
cardputer-cap (see Settled after review). The CardputerZero Linux core
gets Global; its GTK chat UI does not in this version.

Non-goals (for now): telemetry or map reports on Global (position was a
non-goal too; reversed by user decision -- see item 8a); letting users change the broker, topic or key;
TLS.

Anti-goals (a failure even if it works):
- Anything heard on Global is transmitted on LoRa, or anything heard on
  LoRa is published to Global.
- Global changes the behaviour of the user's configured MQTT broker or of
  any mesh channel.
- Global takes one of the 8 (or 10) mesh channel slots, or shifts the
  index of the DM and Live tabs in a way that breaks saved state.
- A device without internet blocks, stalls the UI, or spins retrying.

## Approaches

- **A. One MQTT module running two connections (chosen).** Refactor
  `src/mqtt_bridge.cpp` so its per-connection state (PubSubClient,
  WiFiClient, broker settings, state machine, backoff, DNS worker result)
  lives in a struct, and run two instances: the configured broker and
  Global. Both share envelope encode/decode, reconnect and backoff code.
  Global always opens its own connection, even when the configured
  broker is also mqtt.sumat.org. That keeps the code simple, at a cost of
  a few KB of RAM.
- B. A separate minimal client just for Global. It leaves today's
  bridge untouched, which is less risky, but it duplicates reconnect and
  envelope handling, and the two copies would drift. Rejected.

The channel itself: a fixed virtual tab like DM and Live (`CHAN_GLOBAL`),
with its own built-in name, key and channel hash, not a `CHANNEL_KEYS`
slot. This is the only sensible option: a mesh slot would put it on LoRa
and take a channel the user owns.

## How it fits the code today

- `src/mqtt_bridge.cpp` holds one `PubSubClient s_mqtt`, a 512-byte
  client buffer, DNS on a worker task, backoff 2 s → 60 s, subscription to
  `<root>/2/e/#`, and a 16-entry gateway memory (lines ~19–57, 134–173,
  202–294, 376–435). It is driven from `src/core/core.cpp` (begin and
  inject at ~64–65, loop at ~166) and compiled into the Linux build.
- The loop requires `wifiEnabled`, `mqttEnabled` and an STA link. Global
  requires `wifiEnabled`, the STA link and its own enable flag, **not**
  `mqttEnabled`.
- Downlink goes through `mqttDownlinkInject` (`src/core/mesh_rx.cpp`
  ~1711–1848), which matches the envelope's channel name against the real
  slots and requires `downlinkEnabled`, then hands off to
  `processMeshPacket`. That shared path dedups by sender and packet ID,
  honours `ignoreMqtt`, updates the node DB from nodeinfo, and may
  rebroadcast on LoRa.
- Virtual tabs: `CHAN_DM = MESH_CHANNELS`, `CHAN_LIVE = MESH_CHANNELS+1`,
  `MAX_CHANNELS = MESH_CHANNELS+2` (`src/config.h` ~1150–1153).
  History persistence (`beginPersistence`) covers only
  `0..MESH_CHANNELS-1`.
- Periodic nodeinfo: `src/core/announce.cpp` ~357–388 →
  `Channels.sendNodeInfo` on channel 0.
- Channel Actions modal: `src/ui/18_live_tools_mecp.inc` ~15–120 (Mute,
  Location), real channels only; drawer built from `MESH_CHANNELS` in
  `src/ui/30_build_ui.inc` ~1082.
- Compose refuses `s_activeChannel >= MESH_CHANNELS`
  (`src/ui/07_compose.inc` ~1938); send dispatch ~2635–2662.
- Web chat: `/chat-targets` and `/chat-data`
  (`src/web_config/07_api_ui.inc` ~258–340) enumerate real channels and
  DMs only.

## Design

1. **Constants** in a new `src/global_channel.h`: broker, port, user,
   password, root, wire channel name `Global`, and a 32-byte AES-256 PSK
   generated once from a CSPRNG and committed. The channel hash is
   computed with the existing Meshtastic hash function from name + PSK.
2. **Tab:** `CHAN_GLOBAL = MESH_CHANNELS + 2`, `MAX_CHANNELS` becomes
   `MESH_CHANNELS + 3`. DM and Live keep their indices. Every place that
   special-cases DM/Live must be checked for Global (drawer, navigation,
   unread, compose, web chat).
3. **Bridge (approach A):** a second connection instance for Global with
   its own client ID (`<node id>-g`), subscribed to
   `msh/US/Camillia/2/e/Global/#`, publishing to
   `msh/US/Camillia/2/e/Global/!<node id>`. Gating: `wifiEnabled` + STA
   link + `globalEnabled`. Packets it receives are tagged as from Global
   so the RX path routes them to `CHAN_GLOBAL`, not by name to a mesh
   slot.
4. **RX:** Global packets are decrypted with the Global key/hash only,
   then go through the shared path for dedup and the node DB. They
   bypass `ignoreMqtt` (enabling Global is the opt-in). They are **never** rebroadcast on LoRa and never uplinked to the
   configured broker. Text goes to `CHAN_GLOBAL`. Packets heard on LoRa or
   from the configured broker are never published to Global.
5. **TX:** sending on `CHAN_GLOBAL` encodes and encrypts with the Global
   key and publishes on the Global connection only. Nothing reaches the
   radio. It is refused, with the offline hint, when that connection is
   down.
6. **Nodeinfo:** when Global is connected, send our nodeinfo on Global
   on connect and then at the existing nodeinfo interval. Sending is MQTT
   only.
7. **Config:** append `bool globalEnabled` (default true) to `RhinoConfig`,
   stored in NVS, in YAML import/export, the device settings toggle and
   the web config checkbox. Old saved configs load with it on.
8. **Disable action:** Global's Actions screen adds Disable → confirm →
   `globalEnabled = false`, save, drop the connection, remove the tab and
   leave the chat (to channel 0). Enabling it from either settings screen
   reverses that.
8a. **Mute and Location (user decision):** Global's Actions screen also has
   Mute and Location, beside Disable, with the mesh channels' semantics.
   Stored as `RhinoConfig::globalMuted` / `globalShareLocation` (appended;
   both default off, Location matching the non-primary mesh channels), in
   YAML (`global_mute`, `global_share_location`) and the web config. Mute
   suppresses Global's alerts and unread glow like a muted mesh channel.
   Location adds Global as a final step of the position announce sweep (same
   interval, stationary dedup and Share Location master switch); the packet
   is published on the Global connection only, never LoRa, and skipped while
   that connection is down. Precision is capped at the public-key ceiling,
   since Global's key ships in the source. Positions received on Global
   update the node DB and map through the shared receive path.
9. **History:** Global history is persisted exactly like the mesh
   channels (user decision): same snapshot format, same
   `kPersistMaxLines` cap and debounce, stored as
   `/camillia/channels/ch<CHAN_GLOBAL>.log`. Existing mesh history files
   are untouched and still load; older firmware ignores the Global file.
   DM and Live behaviour is unchanged.
10. **Web config:** `/chat-targets` includes Global when enabled;
    `/chat-data` and send accept it.
11. **Join messages (user decision):** when a node that was not in the node
    DB is first heard on Global, Global's chat gets the local system line
    "<Long Name> has joined the chat." (sender 0, no packet id: not unread,
    no notification, persisted with the history, shown as a centred system
    line in the web chat). Unnamed newcomers wait (RAM, 8 slots) for their
    nodeinfo; a text from one still unnamed announces it by `!hex` first.
    Never for our own node or nodes already known. Local only: never sent
    on LoRa, Global or the configured broker. Toggle "Join messages" on
    Global's Actions screen (J); `RhinoConfig::globalJoinMsgs` (appended,
    default on), YAML `global_join_messages`, web checkbox `global_join`.

## Settled after review

User's answers:
- **Node DB:** nodes heard on Global are stored exactly like any other
  node, with no cap or eviction priority, accepting that a busy Global
  can push local LoRa nodes out of the list.
- **DMs to Global nodes are in scope.** Each node record gets a RAM-only
  `lastHeardViaGlobal` flag, set when a packet from it arrives on Global
  and cleared when it is heard on LoRa. A DM to a node with the flag set
  goes out PKI-encrypted on `msh/US/Camillia/2/e/PKI/!<node id>` over the
  Global connection, never the radio; it is refused with the offline hint
  when Global is down, and needs the node's public key (from its Global
  nodeinfo). A node heard on both LoRa and Global is DMed over LoRa. The
  Global connection also subscribes to `msh/US/Camillia/2/e/PKI/#`; DMs
  and routing acks addressed to us arrive there and go to the DM tab and
  ack tracking. Nothing from that topic is rebroadcast on LoRa or
  uplinked to the configured broker. The web DM view works unchanged.

My calls (correct any of these):
- **The Global flag is RAM only.** The saved node blob's flags byte is
  full; after a reboot a Global node is DM-able again once its next
  nodeinfo arrives. Persisting it would need a blob format change.
- **`ignoreMqtt`** does not apply to Global: it governs the configured
  broker; `globalEnabled` is Global's own switch.
- **cardputer-cap** is excluded with a compile-time gate
  (`GLOBAL_CHANNEL_ENABLED`); its ~6.6 KB largest free block can't hold
  a second MQTT connection safely.
- **CardputerZero GTK app:** out of scope. Its chat store only knows
  mesh channels; it ignores `CHAN_GLOBAL` until a later change.
- **Licensed (ham) mode:** Global stays on and encrypted. It never
  touches the air, so amateur rules on encryption don't apply.
- **Port** 1883, plain TCP (no TLS, per non-goals).

## Left to the builder

The struct split inside `mqtt_bridge.cpp`; how the RX path is told
"this came from Global" (a flag or separate inject); the exact offline
check; the PSK bytes; UI string placement in the `src/ui` fragments; the
history-persistence call in item 9.

## Testing

Host tests for anything pure (topic building, gating rules, routing
decision "Global packet → `CHAN_GLOBAL`, never LoRa"). Build `m9` and
`tdeck`. Hardware: two devices on Global exchange messages and see each
other in the node list; WiFi off makes Global read-only; Disable and
re-enable from device and web; a configured broker that differs from
mqtt.sumat.org keeps working for the mesh channels; no Global traffic is
heard on LoRa.
