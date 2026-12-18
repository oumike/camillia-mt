# Display setting: On-screen Buttons (Show / Keyboard only) — design

## Intent
With a keyboard in hand, the touch layout's action-button rows duplicate keys
and take height from the content. One Display setting lets the user hide them.
Keyboard navigation works in both modes.

## Behaviour
- **Display → On-screen Buttons: Show / Keyboard only.** Default **Show**:
  nothing changes until the user picks Keyboard only.
- Present on **every build**.
  - **Live** on touch-layout boards (`UI_TOUCH_ONLY_PROFILE`: P4, Mesh Deck,
    Heltec V4 expansion, Wio Tracker L2, CrowPanel, CardputerZero desktop).
  - **Greyed out** elsewhere (T-Deck, T-Deck Pro, Pager, Cardputer, M9,
    Tanmatsu) with the note "No on-screen buttons on this device"; those
    layouts have no such rows.
- **Keyboard only** hides the rows only while a keyboard is present:
  `keyboardAttached()` (built-in or plugged module) or `bleKeyboardConnected()`
  on `HAS_BLE_KEYBOARD` boards. With no keyboard the buttons show, so a touch
  board can never be left without controls.
- Rows hidden (scope B):
  - Chat: Actions / New Message row (`s_chatBtnRow`).
  - Nodes: Map / All / Search buttons.
  - Tools: Live (Filter / Clear), Beacons (Clear), MQTT monitor
    (Scan / Send / Reset).
- Not hidden: Cancel/Save rows in Settings popups, the bottom nav bar (it has
  its own setting), and the "New DM" list entry (a list row the arrows reach).

## Approaches
1. **Build always, toggle `LV_OBJ_FLAG_HIDDEN` (chosen).** Generalises the
   P4's `chatBtnRowApplyKeyboard()` / `serviceChatBtnRowKeyboard()`. Re-applied
   when the setting changes, when `keyboardAttachSeq()` changes, and when the
   BLE connection state changes. No redraw; flex-grow lists take the freed
   height.
2. Skip building the rows and rebuild the UI on change. Rejected: every keyboard
   connect/drop (incl. flaky BLE) would redraw the screen and lose scroll and
   open menus.
3. Per-screen settings. Rejected: one switch was asked for.

## Constraints
- Append the field to `RhinoConfig`, default false. Old saved blobs must keep
  Show. Keep the field in sync across config_io (NVS, import/export), the web
  config page and its save handler, and the on-device Display panel.
- Every hidden button needs a key on touch-layout boards. Add one where it is
  missing and list it in Help.
- No behaviour change for anyone who leaves the setting at Show.

## Builder's calls (mine, flagged for review)
- P4: its existing landscape + keyboard chat-row hiding stays as-is under
  Show, so P4 users see no change. Keyboard only extends hiding to the other
  rows and to portrait.
- Help/hint text for any newly added keys follows the existing Help layout.

## Validation
Build `p4-amoled-sx1262` or `mesh-deck` (whichever board the user tests on).
Hardware behaviour is unverified until the user confirms it.
