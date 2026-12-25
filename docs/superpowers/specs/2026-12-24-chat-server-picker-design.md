# Chat server picker and Automatic Find — design

Date: 2026-12-24. Status: reviewed; awaiting approval.

## Intent

A node can hear more than one camillia chat server. Today it keeps whichever
answers its search first, and the only control on the device is the **Chat
Server Node** row in Config → Mesh Services, which clears that choice. The user
wants to choose the server on the device itself: from servers it has used
before, or from servers heard by a fresh search. A chosen server stays until the
user picks another. Separately, an opt-in **Automatic Find Chat Server** lets a
node whose server stops answering find a working one on its own.

## Goals

- Tapping **Chat Server Node** opens a popup: **Find new servers**, **Use
  previous servers**, **Cancel**.
- **Use previous servers** opens a picker listing every chat server this device
  has used, with **Cancel** and **Select**.
- **Find new servers** opens a popup with a pie-shaped countdown of 30 seconds.
  While it runs, the node asks chat servers in range to answer and collects
  them. At zero it opens the same picker listing only the servers heard in this
  search, or "None heard".
- A new row under it, **Automatic Find Chat Server** (On/Off), described below.
- `config.yaml` backups carry the list of known chat servers and the new
  setting; a restore brings both back.

## Non-goals

- No change to camillia-chat-server. It already answers a broadcast DISCOVER
  with an ANNOUNCE addressed to the asker, carrying its short name and the
  channels it shares (`CsServer::onPacket`, `poll`). Works with v1.3 and v1.4
  servers.
- No "clear" / "back to first found" action. A picked server stays until another
  is picked (user's decision). The existing behaviour when no server has ever
  been set — take the first that answers — is unchanged.
- No extra liveness traffic. Automatic Find never sends a packet of its own to
  test the server.
- Web config keeps its free-text **Chat Server Node** field; it only gains the
  Automatic Find checkbox. No picker in web config.

## Anti-goals

- Automatic Find must not swap servers because of one lost packet.
- A device that never turns Automatic Find on must behave exactly as today apart
  from the new row's popup.
- Must not break restore of older backups or older NVS config blobs.

## The screens

```
┌ Chat Server Node ────────────┐
│  Find new servers            │
│  Use previous servers        │
│  Cancel                      │
└──────────────────────────────┘

┌ Finding chat servers ────────┐      ┌ Chat servers heard ──────────────────┐
│            ◔                 │      │ ▸ RiCs  !a1b2c3d4 · 2 hops · 3 of 4 ch│
│        24 s left             │  →   │   Bob   !11223344 · 1 hop · 1 of 4 ch │
│ Listening for chat servers…  │      │   Far   !99887766 · 0 of 4 ch (grey)  │
│          [Cancel]            │      │        [Cancel]   [Select]            │
└──────────────────────────────┘      └───────────────────────────────────────┘
```

- **Countdown:** a filled circle that empties over 30 s, with seconds left and
  a Cancel button. Cancel closes it and keeps the current server.
- **Picker (both paths):** one row per server — the name from the node list if
  known, else the short name from its ANNOUNCE — then `!id`. For a fresh search,
  also hop count and how many of this node's channels it shares; servers sharing
  none are shown greyed and cannot be selected (they could return nothing). The
  current server is marked. Title "Previous chat servers" or "Chat servers
  heard". Empty list: one disabled row "None heard" (search) or "No previous
  servers" (previous), with Select disabled.
- **Select:** makes that server the node's server, set manually (same effect as
  `chatServerSetManual` today: channel cursors reset), and moves it to the top
  of the known list. Status line: "Chat server: <name>".
- Works with touch, trackball/encoder and keyboard like the other config modals
  (the row's popup follows the existing `openCfgConfirmModal` /
  action-popup conventions; the picker follows existing list-picker modals).
- **Unavailable:** when chat server mode is Off, or licensed mode is active, the
  row shows the existing disabled message instead of the popup (as
  `CFG_ACTION_CS_MODE` does at `22_cfg_actions.inc:1041`).

## Searching

- A search broadcasts a DISCOVER on the discovery channel (hop limit
  `DISCOVERY_HOPS`) at 0 s and again at 15 s. Two servers hearing the same
  DISCOVER answer at once and can collide; the second DISCOVER (a new packet id,
  so not dropped by the server's `seenRecently`) gives each another chance.
- Every ANNOUNCE addressed to this node during the 30 s is collected: node id,
  short name, hops travelled, which local channels it shares. Duplicates keep the
  newest. Room for at least 8.
- While a search runs the client starts no catch-up round; a round already
  running is ended quietly (no notice), and the next one runs on its normal
  schedule. **[Builder's call made by designer]**
- An ANNOUNCE from the current server during a search still updates its channel
  list as today.
- **No server set yet:** during a user-started search the client does not take
  the first server that answers (today's `_server == 0` branch in `onAnnounce`);
  the picker decides. If the user cancels, or nothing is heard, first-found
  behaviour resumes. **[Designer's call]**
- Off while licensed, like all chat-server traffic.

## Automatic Find Chat Server

- New row under Chat Server Node: **Automatic Find Chat Server: On/Off**.
  Default **Off**. Stored as bit 1 of `chatServerFlags`
  (`CHAT_SERVER_FLAG_AUTO_FIND = 0x02`). `csSyncConfig()` rewrites that byte from
  the client's manual flag today and must preserve the new bit.
- **The check is a catch-up**: the 15-minute automatic one in Automatic mode, or
  one the user starts from Tools → Chat Server (or web config). Nothing else.
- **Trigger:** one failed catch-up, meaning the server answered **nothing** in
  that whole round (no ANNOUNCE, no BATCH) and the round ended on a timeout with
  retries spent. A round where some channels were answered is not a failure. The
  directed DISCOVER that opens a round when the server's channels are not yet
  known gets the same one re-ask as a REQUEST (today it has none), so one lost
  packet can never fail a round. Only while Automatic Find is on and a server is
  set. **[Designer's call]**
- **Then:** the node runs the same 30 s search in the background (no popup) and
  takes the **first** server that answers and shares at least one of this
  node's channels, excluding the server that failed. It becomes the node's
  server (manual), joins the known list, and the live feed shows
  "Chat server <old> not answering, switched to <new>" (green).
- **If the old server answers the background search** (its ANNOUNCE arrives),
  it is alive: no switch, the search ends, nothing is shown. **[Designer's
  call]**
- **Nobody answers:** keep the old server; live feed: "Chat server <old> not
  answering, no other server found" (grey), shown once and not again until the
  server answers or the node switches. The next failed catch-up still starts
  another search, silently. **[Designer's call]**
- With Automatic Find on, these two notices replace the existing "Can't reach
  chat server" notice (after 3 unanswered); with it off, that notice is
  unchanged. **[Designer's call]**

## Known chat servers

- Up to **8** entries, most recently used first: node id plus the 4-character
  short name from its last ANNOUNCE. A server is added or moved to the top
  whenever it becomes the node's server — first-found, picked, set from web
  config, or switched to by Automatic Find. The oldest drops off at 9. Never
  removed otherwise.
- Stored in `RhinoConfig`, appended at the end per the repo rules (backward
  compatible: an older blob reads as an empty list). The builder picks the exact
  layout and documents the offset reasoning as the neighbouring fields do.
- `config.yaml`, under `module_config: chatServer:`:
  ```
      autoFind: false
      known: !a1b2c3d4 RiCs, !11223344 Bob
  ```
  One line, comma-separated `!id name` pairs (name optional on import, may be
  empty), newest first. Import tolerates a missing key (older backup → keep the
  list empty). Restore order matters: entries beyond 8 are ignored.

## Where the code goes

- **`csc::Client` (`src/cs_client.h/.cpp`)** owns the rules so host tests cover
  them: a scan state (`startScan(nowMs)`, `scanActive()`, `scanResults()`,
  `cancelScan()`, the two DISCOVERs from `poll`), collecting every ANNOUNCE
  while scanning, the Automatic Find flag, the trigger on a failed catch-up and
  the switch/no-switch notices (`NOTICE_SWITCHED`, `NOTICE_NO_ALTERNATIVE` or
  similar). Exact names are the builder's.
- **The known list** is a small pure-C++ helper (add/move-to-top/cap 8,
  encode/decode the YAML line) with its own host test.
- **`src/core/mesh_rx.cpp`** glues the client to the radio, config and live
  feed (as for CANCEL), and exposes start/cancel/results to the UI.
- **UI:** the row popup, countdown and picker go in the config-actions fragment
  that already handles `CFG_ACTION_CS_SERVER` (`src/ui/22_cfg_actions.inc`), or
  the config-modals fragment if that fits the existing modal code better. New
  `CFG_ACTION_CS_AUTO_FIND` row added after `CFG_ACTION_CS_SERVER` in
  `08_cfg_panel.inc`, labelled in `03_wifi_ota.inc`.
- **Web config:** an Automatic Find checkbox under Modules → Chat Server
  (`05_config_page.inc`, saved in `06_onboarding_save.inc`).
- **Docs:** `docs/USE.md` chat server section — the new row, popup, search,
  Automatic Find and backup keys. Also remove the stale "Pick a node in
  **Nodes → Chat Server**" sentence; that picker no longer exists in the code.

## Approaches considered

1. **Rules in `csc::Client`, screens only draw (chosen).** Host-testable; one
   place decides when to search, ask and give up.
2. Rules in the UI layer. Rejected: timing and failure logic outside the tests,
   duplicating the client's give-up logic.
3. Change the chat server (e.g. random reply delay, alive ping). Rejected: the
   server already answers searches; a server change adds a release dependency
   for nothing. The double DISCOVER covers collisions on the node side.

## Testing

- Host tests: scan collects several servers, keeps newest duplicate, two
  DISCOVERs at 0/15 s, ends at 30 s, cancel; no rounds during a scan; Automatic
  Find triggers on one failed catch-up only when on; switches to first server
  sharing a channel and skips the failed one; no-alternative path keeps the old
  server; known-list cap/order and YAML round trip; old config blob reads empty.
- Build the board the user tests on; hardware check with two chat servers
  (Heltec V4 and Wio L2) and one node: search lists both; pick one; power it off
  with Automatic Find on and check the node switches after a failed catch-up.

## Left to the builder

Exact function and struct names, `RhinoConfig` layout, which UI fragment hosts
the modals, the pie widget (e.g. `lv_arc` with arc width equal to its radius),
and the exact string wording beyond what is quoted here.
