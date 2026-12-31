# DMs in the conversation list — design

## Intent

Fewer screens: one place to read every conversation. The separate DM screen
goes away; each open DM conversation becomes a row in what was the channel list
(now the conversation list), and its thread is read and answered in the chat
screen like a channel.

## Goals

- Conversation list order: Global (when shown), then open DMs (favorites, then most recent
  first), then the mesh channels.
- Picking a DM row shows that thread in the chat screen, titled with the node's
  name; compose sends a DM to that node (`COMPOSE_TARGET_DM`).
- The Actions menu on a DM offers Delete conversation, through the existing
  destructive confirm (`DESTRUCTIVE_CONFIRM_DM_DELETE`). Channel-only items
  (mute, share location, Global's join/disable) are not shown for a DM.
- A "New DM…" row at the bottom of the list opens the existing node picker.
- Prev/next channel keys cycle through DM rows as well as channels.
- DM leaves every navigation surface:
  - Nav bar: the DM cell is removed; cells to its right move left one place.
  - P4 F-row and Tanmatsu shape keys: F1..F5 = Home, Chats, Nodes, Tools,
    Config; F6 unbound (spot left open for a future destination).
  - Alt+D chord (all boards that have it) and the T-Deck Pro/P4 Alt chords
    for D: unbound.
  - M9 button below Home: Nodes (its pre-dashboard binding).
  - Help, `docs/USE.md`, `docs/SHORTCUTS.md`, the in-chat shortcut hint text.
- DM unread alert (nav icon blink) moves onto the Chats cell; the header
  envelope stays as the DM-specific unread mark.
- Nodes → Message and the onboarding route land on the DM thread in the chat
  screen instead of the DM screen.

## Non-goals

- Replies and reactions in DM threads (DM lines do not carry them today).
- Choosing what goes into the freed F6 / nav slot.
- Any change to DM storage, PKI, routing, or ACK handling (`dm_mgr`).
- Config/persistence changes.

## Approaches

1. **DM thread rendered by the chat screen (chosen).** The chat view gains an
   active-DM state (node id) alongside `s_activeChannel`; `refreshChatView`
   renders `DMs` lines with the shared bubble/IRC row code the DM screen already
   uses. One screen, one compose path, one list. Cost: the list must rebuild
   when DMs open/close, and the chat view needs a DM branch.
2. Picking a DM row opens the existing DM screen with its drawer removed.
   Cheap, but it is still a second screen — not what was asked.
3. DM screen kept, nav entries removed. Hides DMs instead of integrating them.

## Constraints

- The channel list exists in several forms per board (drawer, anchored column,
  Cardputer strip, T-Lora Pager grid); DM rows must work in each, and the
  Pager's fixed grid needs its rows sized from the current row count.
- Shared code in `src/ui/*.inc`; board-specific bits stay behind existing
  `DEVICE_*` / capability guards.
- Build-validate on the board the user is testing; never flash.

## Left to the builder

- How the list is rebuilt when a DM opens or is deleted (full rebuild vs.
  in-place insert), as long as the order rule holds.
- Retiring `21_dm.inc` code that only the DM screen used, keeping the node
  picker, delete confirm, and key-review pieces that are still reachable.
- Whether `HELTEC_NAV_DM` / `KEY_OPEN_DMS` are deleted or left unused.
