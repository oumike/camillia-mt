# Keyboard Shortcuts

Every key, button and wheel shortcut in Camillia for Meshtastic: first the ones
the keyboard boards share, then what is different on each board. For what the
screens themselves do, see the [Use Guide](USE.md).

On the device, **P** opens Help, which lists the main keys for the board you are
holding.

- [Shared shortcuts](#shared-shortcuts)
- [Shortcuts from any screen](#shortcuts-from-any-screen)
- [Close keys](#close-keys)
- By board:
  [T-Deck](#lilygo-t-deck-tdeck) ·
  [T-Deck Pro](#lilygo-t-deck-pro-tdeck-pro) ·
  [T-Lora Pager](#lilygo-t-lora-pager-tft-tlora-pager-tft) ·
  [Cardputer](#m5stack-cardputer--cap-loragps-cardputer-cap) ·
  [CardputerZero](#m5stack-cardputerzero-linux-app) ·
  [Tanmatsu](#nicolai-electronics-tanmatsu-tanmatsu) ·
  [ThinkNode M9](#elecrow-thinknode-m9-m9) ·
  [T-Display P4](#lilygo-t-display-p4-keyboard-expansion-p4-amoled-) ·
  [Mesh Deck](#attaky-mesh-deck-mesh-deck)

The touch-only boards (Heltec V4, Wio Tracker L2, CrowPanel) have no keyboard
shortcuts of their own; see [Device controls](USE.md#device-controls). To pair a
keyboard with one, see [Bluetooth Keyboards](BLUETOOTH_KEYBOARDS.md).

## Shared shortcuts

These work from the chat screen on every keyboard build: `tdeck`, `tdeck-pro`,
`tlora-pager-tft`, `cardputer-cap`, `mesh-deck`, `m9`, `tanmatsu`, the
`p4-amoled-*` keyboard expansion and the CardputerZero app. "Cardputer" in the
tables means `cardputer-cap`, which has no Home dashboard; the CardputerZero has
one and uses the same letters as the other boards.

| Key | Opens |
| --- | --- |
| **H** | [Home dashboard](USE.md#home-dashboard) (Cardputer: the [channel list](USE.md#channel-list)) |
| **C** | The [channel list](USE.md#channel-list), where it is not always in view (Cardputer: Config) |
| **F** | Config (Cardputer: use **C**) |
| **N** | Nodes |
| **L** | Tools |
| **A** | Channel Actions (DM Actions with a DM open) |
| **P** | Help |
| **E** | Emoji tray; picking one sends it to the channel. Nothing with **Emoji Key** off (Config → Device & Firmware) |
| **Space** | Compose |
| **Enter** | Moves the cursor into the messages |

### Messages

- **Space opens compose** — a new message, or a reply when a chat row is
  selected. Space replaced Enter for this on the chat screen.
- **Enter moves the cursor into the messages** — it drops into the open
  channel's or DM's messages. Enter never opens compose.
- **Enter again opens Message Actions** for the highlighted message — see
  [Message Actions](USE.md#message-actions). Nothing happens on your own messages or
  on system lines. Esc closes the menu and leaves the cursor exactly where it
  was.
- Note: inside the compose box, Enter still **sends** the message.
- **On touch builds, tap and hold a message** to open Message Actions directly,
  with no need to enter cursor mode first. Available on T-Deck, Mesh Deck and
  Heltec; the Pager and Cardputer have no touch panel and use the Enter route
  above. Holding your own message or a system line does nothing, and the tap
  that ends the hold does not also select the message for reply.

### On other screens

- A opens Channel Actions — M mutes/unmutes the channel, L toggles whether this
  node broadcasts its position on it (Share Location in Config gates all channels)
- With a DM open, A opens DM Actions, where D deletes the conversation. A
  confirmation dialog names the conversation first — see
  [Direct messages](USE.md#direct-messages)
- Live screen shortcuts: C clears the log and F filters the feed by traffic type
- **L opens Tools** — the grid holding Live, the SNR/RSSI and ChUtil charts,
  Beacons, MECP and Announce on every board, plus Discovery, Weather and MQTT
  where the board has them. S, U, D, B, W, M, E or A jumps straight to one. On
  the Pager and M9, Q opens [Quick settings](USE.md#quick-settings)
- Inside Discovery: W sweeps and P picks a preset to scan — both ask how long to
  listen first. C cancels a sweep or scan while one is running and clears the
  list when none is, and S saves a snapshot to storage. Inside Beacons: C clears.
  Inside MQTT Monitor: W starts a timed scan (asking how long, and whether to
  save while it runs), C restarts the count and S sends the top 5 to a channel
- While Help is open, N and L jump to those screens, and C opens Config

## Shortcuts from any screen

These close whatever is open and go straight to the screen, even from a text
field. They need a keyboard with an Alt of its own: T-Deck, T-Deck Pro, Mesh
Deck, Cardputer, Tanmatsu and the T-Display P4 expansion.

| Keys | Goes to |
| --- | --- |
| **Alt+H** | Home dashboard (Cardputer: back to chat) |
| **Alt+C** | Chat, on the channel you were reading (Cardputer: Config) |
| **Alt+F** | Config (not on the Cardputer; on the T-Deck Pro this is [Right](#lilygo-t-deck-pro-tdeck-pro)) |
| **Alt+N** | Nodes |
| **Alt+L** | Tools |
| **Alt+P** | Help |
| **Alt+Q** | Opens or closes [Quick settings](USE.md#quick-settings) over the current screen (not on the T-Deck Pro, where it is Esc, or the T-Display P4, which uses F6) |
| **Alt+Backspace** | Back |

- **Alt+Backspace** does what the M9's dedicated **Back** button does. In compose
  it discards the draft and closes; everywhere else (filters, the channel and
  Wi-Fi text fields, closing a popup) it behaves as an ordinary Backspace, so it
  is only worth reaching for when you want to abandon a message
- Alt+C never opens the channel list; a plain C on the chat screen does that
- The Pager has no Alt. **Symbol+Backspace** goes to the Home dashboard there,
  and **Symbol+Space** opens or closes [Quick settings](USE.md#quick-settings)
- The CardputerZero has [number-row shortcuts](#m5stack-cardputerzero-linux-app)
  instead
- The M9 has [dedicated buttons](#elecrow-thinknode-m9-m9) instead

## Close keys

| Board | Closes a popup or screen |
| --- | --- |
| T-Deck, T-Deck Pro, T-Lora Pager, Mesh Deck, Tanmatsu | Backspace |
| Cardputer, CardputerZero, T-Display P4 expansion | Esc |
| ThinkNode M9 | Back (the on-screen hints call it Bksp); hold Back for the long-press close |

Esc is accepted as a close key in most keyboard flows. Touch-only boards use the
on-screen navigation and close controls.

## Shortcuts by board

### LilyGo T-Deck (tdeck)

- J/K map to Up/Down navigation in lists and chat row selection
- Trackball Up/Down follows the same Up/Down behavior as J/K
- Compose close behavior: Backspace on an empty compose closes the compose modal
- Trackball click hold for 2 seconds puts the screen to sleep, or raises the
  lock screen when one is enabled
- A trackball **click** is what brings it back — it is this board's only wake
  gesture, so rolling the ball, a key or a tap on the panel will not do it. See
  [Lock screen](USE.md#lock-screen)
- The Alt shortcuts need keyboard-controller firmware with LilyGo's five-byte
  raw-matrix mode (2025-06-12 or newer)

### LilyGo T-Deck Pro (tdeck-pro)

- J/K navigate, as on the T-Deck
- Shift and Symbol select the printed upper/symbol layers
- **Alt+E/F/S/X** are Up/Right/Left/Down, and **Alt+Q** is Esc. Alt+F is taken by
  Right, so Config has no Alt shortcut here: use F on the chat screen
- **Alt+B** turns the keyboard backlight on and off
- Backspace on an empty compose closes it
- There is no trackball. Use the keys above or the touchscreen

### LilyGo T-Lora Pager TFT (tlora-pager-tft)

- The channel list is always in view beside the chat, so no key opens it
- Wheel Up/Down on main chat switches channels
- Wheel Click enters/exits chat row cursor mode (Enter does the same thing)
- In chat row cursor mode, Wheel Up/Down moves the selected chat row
- Backspace exits chat row cursor mode
- Config modal: I focuses the info panel; Wheel Click swaps focus between actions/info
- Compose close behavior: Backspace on an empty compose closes the compose modal
- **Symbol+Space** opens or closes [Quick settings](USE.md#quick-settings)
- **BOOT is the screen button**: a tap puts the device away or raises the lock
  screen, a two-second hold unlocks. The wheel click and any keyboard key also
  unlock; rolling the wheel does not. See [Lock screen](USE.md#lock-screen)

### M5Stack Cardputer + Cap LoRa/GPS (cardputer-cap)

- H opens and closes the [channel list](USE.md#channel-list), which slides in from the
  left
- Channel switch: comma (previous), slash (next)
- Navigation: semicolon (Up), period (Down)
- Arrow keys map to the same directional actions
- Esc closes modals and exits chat-focus modes
- Enter confirms actions and moves the cursor into the channel's messages;
  Space opens compose, and Fn+Enter is also accepted for the compose/reply flow
- **In the chat, Up and Down move the cursor while it is on**, to the message
  above or below. Esc or Backspace turns the cursor off, and Up and Down then
  scroll the chat a line at a time
- Compose close behavior: Esc closes compose (Backspace only deletes characters)
- In the Config grid and grid popups, Up, Down, Left and Right move the way the
  grid is drawn

### M5Stack CardputerZero (Linux app)

On the Zero's own screen the keys are the Cardputer's above, except that **H**
opens the Home dashboard, **C** the channel list and **F** Config, plus:

- **Esc** goes back; **Esc twice** quickly goes to the
  [home dashboard](USE.md#home-dashboard), which this board has; **Esc held for 3
  seconds** quits, with a ring counting down while it is held
- Outside text entry the number row works like the T-Display P4's F-keys:
  **1** Home, **2** Chat, **3** Nodes, **4** Tools, **5** Config,
  **0** Help, and **6** opens or closes [Quick settings](USE.md#quick-settings)
- Up, Down, Left and Right move the Config grid and grid popups the way they are
  drawn

In the desktop app on the Raspberry Pi desktop: **Ctrl+1**, **Ctrl+2** and
**Ctrl+3** switch between Home, Chats and Nodes, **Ctrl+N** starts a new
conversation, **Ctrl+comma** opens Preferences and **Ctrl+Q** quits. See
[the app](USE.md#m5stack-cardputerzero-linux-app).

### Nicolai Electronics Tanmatsu (tanmatsu)

The function keys are marked with coloured shapes rather than numbers:

| Key | Shape | Opens |
| --- | --- | --- |
| **F1** | ✕ red cross | Home |
| **F2** | △ orange triangle | Chat and channels |
| **F3** | □ yellow square | Nodes |
| **F4** | ○ green circle | Tools |
| **F5** | ☁︎ blue cloud | Config |
| **F6** | ◇ purple diamond | [Quick settings](USE.md#quick-settings) (again to close) |

- Arrow keys scroll and switch channel; **Fn+Up/Down** pages; **Fn+Backspace**
  is Back. In the compose box the arrow keys move the caret
- With the [channel panel](USE.md#nicolai-electronics-tanmatsu-tanmatsu) docked,
  Left or C moves into the list, Up/Down and Enter switch channel, Right returns
  to the chat and Right again undocks it. Undocked, Left opens the drawer and
  Left again docks it

### Elecrow ThinkNode M9 (m9)

- Dedicated hardware buttons below the screen jump straight to a screen from
  anywhere, closing whatever is open first: **Messages** (chat), **Home** (the
  home dashboard), the function key below Home (Nodes), the key below Back
  (Tools), and **Map** ([Quick settings](USE.md#quick-settings); again to close)
- **Messages** returns to the chat screen on the first channel. Pressed when you
  are already on the chat screen with nothing over it, it opens the **channel
  list** instead, so a second press is how you change channel. With the list
  already open it closes it and stops there. This is what Home used to do
- **Ctrl opens the emoji tray while composing**, with the glyph inserted at the
  cursor, unless **Emoji Key** is off. The key did nothing at all before. The keyboard's own symbol layer is
  the controller's business and is unaffected
- **Hold the d-pad centre to put the screen to sleep** (or raise the lock
  screen, see [Lock screen](USE.md#lock-screen)) — the same gesture as
  holding the T-Deck's trackball click. On a [Quick settings](USE.md#quick-settings)
  tile the hold replaces the tile instead. A tap of the centre is still Enter. How
  long counts as a hold is decided by the keyboard controller itself, not by the
  firmware, so it may not be exactly two seconds
- **Only the d-pad centre wakes the screen.** Every other key is ignored while
  the screen is off, and the press that wakes it does nothing else — it does not
  also open the surface it belongs to. This board rides in a pocket with its keys
  and shortcut buttons facing outward, and with any key able to wake it the first
  press woke the screen and the rest went in as real input, which sent messages
  nobody meant to send. The centre click and the keyboard's Enter are the same
  code on the wire, so Enter wakes it too
- D-pad Up/Down navigates lists and chat rows; Left/Right switches channels, and
  moves between columns in multi-column pickers (Tools, channel grid)
- In the New Message box the d-pad moves the text cursor instead: Left/Right by
  one character, Up/Down by one line. Typing inserts at the cursor and Back
  deletes the character before it, so a typo several words back can be fixed
  without deleting everything after it
- Modal close key is Back; hold Back for the long-press close. (A held Enter no
  longer closes — past two seconds it is the sleep gesture above)
- Sweep/Scan Settings and MQTT Scan Settings work the same way as Brightness:
  Up/Down moves between the duration slider and the save checkbox (the focused
  one is outlined), Left/Right moves the slider or ticks the box, and Enter
  starts the run
- In Node Actions and Message Actions the d-pad moves across the buttons as
  they are laid out: Up/Down between rows, Left/Right between the two columns.
  In Message Actions, Up from the top row reaches the reaction strip, where
  Left/Right walks the reactions and Down drops back into the column below
- On the Brightness screen, Up/Down moves between the two sliders and Left/Right
  sets the level

### LilyGo T-Display P4 keyboard expansion (p4-amoled-*)

- **The F-keys follow the navigation bar from left to right:** F1 Home, F2 Chat,
  F3 Nodes, F4 Tools, F5 Config. F6 opens or closes
  [Quick settings](USE.md#quick-settings). F10 opens Help. F8 and F9 do nothing.
  F2 pressed while chat is already showing slides the channel list out, and
  pressed again closes it, wherever the list is a drawer (portrait, and
  landscape with the side navigation column)
- **In landscape, each navigation bar button shows the F-key that opens it**,
  small beside its icon. Portrait has no room for the labels, but the keys work
  the same
- **Left and Right move the cursor inside a text field.** Up and Down move
  through the channel list and wrap at either end
- **Space starts a new message on the chat screen; Enter does not.** Enter puts
  the cursor on the newest message, and a second Enter opens
  [Message Actions](USE.md#message-actions), as on the other keyboard boards. The
  on-screen New Message button still works as before
- **Enter on the channel list opens the highlighted channel.** With the list
  slid out (F2), Up and Down pick a channel and Enter closes the list onto it;
  Esc closes it the same way
- **In landscape, Right and Left move between the channel list and the chat.**
  Right from the list puts the cursor on the newest message; Up and Down then
  step through messages and Enter opens [Message Actions](USE.md#message-actions).
  Left goes back to the list, where Up and Down switch channels again. Portrait,
  whose list is a drawer, is unchanged
- **The Nodes Search dialog takes typing.** Enter searches, and Backspace on
  an empty field cancels the dialog
- **Caps Lock lights the expansion's indicator LEDs** while it is on
- **F7 turns the keyboard light on and off.** The choice is kept across reboots,
  and the light also goes out and comes back with the screen
- **F11 steps the keyboard light's brightness** through Low, Medium, High and
  Off, then back to Low. If F7 had switched the light off, F11 turns it back on,
  so the step is always visible

### Attaky Mesh Deck (mesh-deck)

- J/K and the d-pad navigate lists and chat rows
- **The R button is the screen key** — the rightmost of the shoulder pair along
  the top edge. It takes the same tap/hold rule as every other board: tap to put
  the device away or raise the lock screen, hold two seconds to unlock. The BOOT
  button does the same job on a pin that can also wake the CPU out of a
  light-sleep nap. See [Lock screen](USE.md#lock-screen)
- **The hardware Power button is deliberately left alone.** A long press there
  cuts power below firmware at roughly the same two seconds that unlocks, so a
  hold on that pin could only ever end as a shutdown
