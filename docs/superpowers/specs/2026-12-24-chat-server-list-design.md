# Chat server list with info popup — design

> **Revised (user, 2026-12-24):** the dropdown stays. The selected server's details (node id and short name, hops, RSSI/SNR, shared channels; "Not heard in this search" for previous servers) show below it, above Cancel/Select, and update as the selection moves. No list rows, info button or info popup.

## Intent
The Chat Server Node picker shows heard servers in a dropdown, one line each,
with no way to see what a server carries. Replace it with a scrolling list and
a per-server info popup, so the user can pick a server knowing which of their
channels it serves and how well it is heard.

## Goals
- "Chat servers heard" and "Previous chat servers" become a scrollable list,
  one row per server, 3-5 rows visible depending on the panel.
- Each row: name (long, else short, else `!nodeid`), hop count for a search,
  an info button at the right. The server in use is marked; a server sharing
  none of your channels is dimmed.
- Info popup: long name, short name, node id, hops, RSSI/SNR of its ANNOUNCE,
  "Shares N of your M channels:" and those channel names, and a
  "Use this server" button.
- Picking works by touch (tap row / button) and by keys.

## Non-goals
- Listing every channel a server monitors. The scan ANNOUNCE carries only the
  channels shared with this node (the client's DISCOVER sends its list); all
  channels would need a camillia-chat-server protocol change.
- Any camillia-chat-server change.

## Approaches
1. **Client-only, shared channels (picked).** Keep the existing scan; record
   the shared channel names and the ANNOUNCE's RSSI/SNR per hit. Works with
   today's servers.
2. Server reply lists all channels. Needs a protocol change and a server
   release, and servers with >10 channels exceed one ANNOUNCE.
3. A separate "info" request per server. Extra airtime and a second round
   trip per server; same server release.

User approved approach 1 ("go for it").

## Decided behaviour
- Keys (keyboard and D-pad boards): Up/Down move between rows, Enter picks,
  Right or `i` opens info, close key cancels. In the info popup Enter is
  "Use this server", close key returns to the list.
- Picking a server sharing none of your channels still refuses with "That
  server shares none of your channels", in the list's status line.
- Previous servers have no scan data: their info shows names, node id and
  "Not heard in this search"; no hops, signal or channels.
- Find / Use previous / Clear / Cancel menu, countdown and auto-find are
  unchanged.

## Builder's calls
- Storage: extend `csc::ScanHit` with shared channel names (only the client's
  own channels can be shared, so at most `MAX_LOCAL` names, or local channel
  indexes) and RSSI/SNR; pass RSSI/SNR into `onAnnounce`. Host-test the
  recording in `tests/`.
- Widget choice and sizing in `src/ui/12_cfg_beacon_lang.inc`, following the
  existing modal helpers (`csModalCreate`, `csModalLabel`) and focus halo.
- Docs: Chat Server Node section of `docs/USE.md`.
- Target: all boards share this code; test on the T-Deck Plus (`tdeck`).
