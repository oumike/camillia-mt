# Camillia for Meshtastic Use Guide

This guide reflects current firmware navigation and controls.

## First boot

A freshly flashed device shows a setup screen before anything else. If a
`config.yaml` from a previous device is on the SD card, it offers to import that
instead of asking you to type a name.

**Nothing is transmitted until setup is finished.** Until you complete onboarding
or import a config, the device does not announce itself to the mesh — no
NodeInfo, no position, no telemetry — and it does not answer other nodes asking
who it is. Otherwise a new device would spend its first minutes telling the mesh
it was called "Camillia" and sitting at the firmware's built-in fallback
coordinates, which are a real place and almost certainly not yours.

It still listens the whole time, and still relays other people's traffic — a
relayed packet carries their identity, not yours. Pressing **Announce** in web
config does transmit, because that is you asking for it deliberately.

### New modem presets

Meshtastic 2.7 and 2.8 added seven presets, and all of them are now here: **Lite
Fast** and **Lite Slow** (125 kHz), **Narrow Fast** and **Narrow Slow**
(62.5 kHz), **Tiny Fast** and **Tiny Slow** (15.6 kHz), and **Medium Turbo**
(500 kHz). They matter mostly for hearing a mesh that has already moved to one —
a preset you cannot select is a mesh you cannot join.

The Tiny pair is offered only on hardware that can actually produce 15.6 kHz,
which needs an SX1262 and a temperature-compensated oscillator. That rules out
the Attaky Mesh Deck, whose radio runs from a plain crystal, and the Elecrow
ThinkNode M9, whose LR1110 does not go that narrow. On those boards the options
are absent rather than present and broken; importing a config that names one
falls back to Long Fast.

### Which preset your local mesh is on

Setup asks for a region, and the region decides the starting modem preset.
Picking **US** on a fresh device starts you on **Long Turbo**, not Long Fast.
Meshtastic 2.8 made the same change, so Long Turbo is what a new US node — from
any firmware — now comes up on.

This matters more than it sounds. The preset sets the channel name, and the
channel name feeds both the channel hash and the frequency slot. Two nodes on
different presets are on **different frequencies at different modem settings**
and cannot hear each other at all — there is no partial reception to diagnose.

If the mesh near you predates 2.8 it is probably still on Long Fast. Change the
preset in Config or web config; the region stays as it is. Existing devices are
never moved by an upgrade — this default applies only to first-time setup.

### Community presets

The community setups the web flasher's **Flash and Customize** offers (ChiMesh,
MichMesh, Freq51, BayMesh and the rest) are also on the device:
**Config → Community Preset**, and **Community Preset** in web config's LoRa
Radio section. Each sets the region, the radio preset (and frequency slot, where
the mesh uses one), the mesh's whole channel list and, where the community
publishes one anyone can use, its MQTT broker (server, port, login and root
topic), as the community publishes them. A preset with a broker also turns MQTT
on, and Wi-Fi with it when a network is saved. The flasher's logos are not
included.

Choosing one shows what it changes and the community's own advice (hop limit and
the like, which you set by hand), and asks before applying. Applying
**replaces all of your channels**, clears all messages and every node that is not
a favorite (the same as Clear Messages/Nodes with both ticked), and reboots. Setups that need more channels
than the device has (ten on the Cardputer, which has eight) are not offered.

Your **long name** is capped at 24 bytes here, matching what Meshtastic 2.8
stores and forwards. A longer name is clipped on other people's screens rather
than shown in full, so the cap is what you will actually be called.

## Main screen

The main screen is channel chat. Use it to read traffic, select reply targets, and start compose.

Typical flow on keyboard builds: pick a channel, press **Enter** to move the
cursor into that channel's messages, scroll to a message to select it, then press
**Space** to compose (a reply if a row is selected, otherwise a new message).

The bottom navigation bar is **icon-only** on every board that draws it. The
keyboard shortcuts that reach the same screens still work on the builds that have
a keyboard — they are listed below and on the Help screen — but they are not
printed beside the icons, and switching the bar off (Config → Nav Bar) still
brings back the key-hint strip under the chat.

**Every keyboard board can have the bar; what differs is the default.** On
`tdeck`, `tdeck-pro` and `mesh-deck` it is **on** out of the box, which is what
those boards have always shown. On `cardputer-cap`, `m9` and `tlora-pager-tft` it
is **off** out of the box — a fresh install there is the key-hint strip, down to
the pixel — and Config → **Nav Bar**, or **Bottom Nav Bar** in web config, turns
it on. It redraws immediately either way, with no reboot.

On the touch-only boards (`heltec-v4*`, `heltec-r8*`, `wio-tracker-l2`, and
`p4-amoled-*`) the bar is the only way off a screen, so there is no setting and
no key-hint strip to go back to.

A note for the three keyboard boards the bar is new to: it costs more than the strip it
replaces. The bar is 28 px against the strip's 14 — 12 on the Cardputer — and
the strip is where the M9's and the Cardputer's shortcuts are written down, so
turning the bar on trades that text for icons. The **Help** screen still lists
every key, which is the answer to "what was the key for Nodes again" once the
hints are gone. The Cardputer feels the height most: 28 px is a fifth of its
135 px panel.

The T-Display P4 uses the same navigation model at a 56 px height with 28 px
icons, scaled for its 568x1232 panel.

### Channel list

On most boards the channel list is a **drawer that slides in from the left**
over the chat and stays there until you pick a channel; picking one switches to
it and the drawer slides back. The top of the chat screen shows the current
channel's name as plain header text; on a touchscreen, tapping it opens the
list too.

How you open it:

- **Touch** (`heltec-v4*`, `wio-tracker-l2`, `p4-amoled-*` in portrait, and the
  touchscreens on `tdeck`, `tdeck-pro` and `mesh-deck`) — on the chat screen,
  **tap the channel name at the top**, or **swipe in from the left edge of the
  screen**. The swipe has to start at the very edge; one across the middle of
  the chat does nothing. To close it without switching, tap anywhere outside it
  or swipe it back to the left.
- **Keyboard boards with a Home dashboard** (`tdeck`, `tdeck-pro`, `mesh-deck`)
  — **C** on the chat screen. Up/Down (or J/K) moves through the list, Enter
  picks, and the close key shuts it.
- **M9** — press **Messages** again while on the chat screen. The d-pad moves
  through the list and Enter picks.
- **Cardputer** — **H** on the chat screen opens and closes it; Enter picks.

On `tdeck-pro` the drawer appears and disappears in one step rather than
sliding — every frame of a slide would be an e-paper refresh. Where the list is
anchored beside the chat instead (`tlora-pager-tft`, and the P4 in landscape),
it is always in view and there is nothing to open. The Help screen names the
way in for the board you are holding.

If your board has the browser **Remote** (M9 and T-Lora Pager do), the bar's
cells are clickable there even though the device itself has no touch panel — the
Remote forwards its clicks to the panel as a real pointer.

## Keyboard shortcuts by build

### Shared shortcuts (keyboard builds)

These apply to all keyboard builds, including `tdeck`, `tdeck-pro`,
`tlora-pager-tft`, `cardputer-cap`, `mesh-deck`, `m9`, `tanmatsu` and the
CardputerZero app.

- D opens Direct Messages
- F opens Config (C on the Cardputer). On the boards with a home dashboard, C is
  chat — pressed on the chat screen it opens the [channel list](#channel-list) —
  and H is Home
- N opens Nodes
- P opens Help — the key list, the transport symbols and what the nav cells do.
  P rather than H, which is Home on the boards with a dashboard and the channel
  list on the one without (the Cardputer), and rather than `?`, which needs Shift on every
  one of these keyboards
- A opens Channel Actions — M mutes/unmutes the channel, L toggles whether this
  node broadcasts its position on it (Share Location in Config gates all channels)
- In the DM list, D deletes the selected conversation. A confirmation dialog
  names the conversation first — see [Direct messages](#direct-messages)
- **Space opens compose** — a new message, or a reply when a chat row is
  selected. Space replaced Enter for this on both the chat and DM screens.
- **Enter moves the cursor into the messages** — on chat it drops into the
  selected channel's messages; in the DM list it focuses the conversation's
  messages. Enter never opens compose.
- **Enter again opens Message Actions** for the highlighted message — see
  [Message Actions](#message-actions). Nothing happens on your own messages or
  on system lines. Esc closes the menu and leaves the cursor exactly where it
  was.
- **On touch builds, tap and hold a message** to open Message Actions directly,
  with no need to enter cursor mode first. Available on T-Deck, Mesh Deck and
  Heltec; the Pager and Cardputer have no touch panel and use the Enter route
  above. Holding your own message or a system line does nothing, and the tap
  that ends the hold does not also select the message for reply.
- Note: inside the compose box, Enter still **sends** the message.
- **Alt+Backspace is Back** on every build whose keyboard has an Alt of its own —
  T-Deck, T-Deck Pro, Mesh Deck and Cardputer — and does what the M9's dedicated
  **Back** button does. In compose it discards the draft and closes; everywhere
  else (filters, the channel and Wi-Fi text fields, closing a popup) it behaves
  as an ordinary Backspace, so the chord is only worth reaching for when you
  want to abandon a message. The Pager has no Alt — its modifier layer is
  Sym/Shift — so it has no equivalent.
- Live screen shortcuts: C clears the log and F filters the feed by traffic type
- **L opens Tools** — the grid holding Live, the SNR/RSSI and ChUtil charts,
  Beacons, MECP and Announce on every board, plus Discovery, Weather and MQTT
  where the board has them. S, U, D, B, W, M, E or A jumps straight to one
- Inside Discovery: W sweeps and P picks a preset to scan — both ask how long to
  listen first. C cancels a sweep or scan while one is running and clears the
  list when none is, and S saves a snapshot to storage. Inside Beacons: C clears.
  Inside MQTT Monitor: W starts a timed scan (asking how long, and whether to
  save while it runs), C restarts the count and S sends the top 5 to a channel

### LilyGo T-Deck (tdeck)

- **Keyboard Light** (Config, and in web config) sets the backlight's resting
  brightness: Low, Medium, High or Off. Off is what this board has always done —
  the keyboard stayed dark and lit only to flag an unread message. Notification
  blinks work at any level: they pulse away from whatever you pick and settle
  back on it
- C on the chat screen opens the [channel list](#channel-list), as does tapping
  the channel name at the top or swiping in from the left edge of the
  touchscreen
- Alt+H returns directly to chat on keyboard-controller firmware with LilyGo's
  five-byte raw-matrix mode (2025-06-12 or newer). It closes things; it does not
  open the channel list — a plain C on the chat screen does that
- J/K map to Up/Down navigation in lists and chat row selection
- Trackball Up/Down follows the same Up/Down behavior as J/K
- Modal close key is Backspace (Esc is also accepted)
- Compose close behavior: Backspace on an empty compose closes the compose modal
- Trackball click hold for 2 seconds puts the screen to sleep, or raises the
  lock screen when one is enabled
- A trackball **click** is what brings it back — it is this board's only wake
  gesture, so rolling the ball, a key or a tap on the panel will not do it. See
  [Lock screen](#lock-screen)

### LilyGo T-Deck Pro (tdeck-pro)

- **Keyboard Light** (Config, and in web config) sets how bright the keyboard is
  when it is lit. **Alt+B** still turns it on and off; this is only how bright
  "on" is, and it defaults to full, which is what the board has always done
- Uses the same letter shortcuts as T-Deck: C on the chat screen opens the
  [channel list](#channel-list) (as does a swipe in from the left edge of the
  touchscreen), J/K navigate, and D/C/N/L/A open the shared device surfaces.
- Shift and Symbol select the printed upper/symbol layers. Alt+E/F/S/X provide
  Up/Right/Left/Down, Alt+Q sends Esc, Alt+H returns to chat, and Alt+B toggles
  the keyboard backlight.
- **The backlight setting survives a reboot and a flash.** It is saved the moment
  you press Alt+B rather than at shutdown — this board has no clean shutdown, so
  anything not written then is not written at all — and applied again as soon as
  settings load at boot. A keyboard you turned dark comes back dark.
- Modal close and empty-compose behavior match T-Deck: Backspace closes, with
  Esc also accepted.
- There is no trackball. Use the keyboard navigation above or the touchscreen.
- E-paper updates are batched and rate-limited, so visual response is slower
  than on the TFT devices even though key input is handled immediately.
- The interface uses one fixed black-on-white **Camillia Paper** palette. Theme
  and sender-color controls are omitted from the device and Web Config.
- Channel and direct messages use transparent white-paper backgrounds with
  black outlines. Chat Type offers Default, Outline and IRC; filled Bubble is
  omitted from both device and Web Config.
- When the display sleeps, its retained frame shows Camillia, the node name,
  local time, and date. The time refreshes once per minute.
- The channel list drawer appears and disappears without sliding, since each
  frame of a slide would be an e-paper refresh. In compose, keyboard hints and
  the character count occupy separate footer lines.

### LilyGo T-Lora Pager TFT (tlora-pager-tft)

- H toggles the channel selector
- Wheel Up/Down on main chat switches channels
- Wheel Click enters/exits chat row cursor mode (Enter does the same thing)
- In chat row cursor mode, Wheel Up/Down moves the selected chat row
- Backspace exits chat row cursor mode
- Config modal: I focuses the info panel; Wheel Click swaps focus between actions/info
- DM modal: Wheel Click swaps focus between conversation and message panels
- Modal close key is Backspace (Esc is also accepted)
- Compose close behavior: Backspace on an empty compose closes the compose modal
- **BOOT is the screen button**: a tap puts the device away or raises the lock
  screen, a two-second hold unlocks. The wheel click and any keyboard key also
  unlock; rolling the wheel does not. See [Lock screen](#lock-screen)

### M5Stack Cardputer + Cap LoRa/GPS (cardputer-cap)

- H opens and closes the [channel list](#channel-list), which slides in from the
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
- Picker modals (Chat Style, Chat Names) show option names without the
  explanatory line underneath, and scroll when they outgrow the 240x135 panel
- In the Config grid and grid popups, Up, Down, Left and Right move the way the
  grid is drawn

### M5Stack CardputerZero (Linux app)

The CardputerZero runs Camillia as an app from its launcher rather than as
flashed firmware. Install it from the M5Stack App Store (share code `CMLA`), or
install the `.deb` attached to each release with
`sudo apt install ./camillia-cardputer-zero-<version>_arm64.deb`. Updates come
from the store, so the over-the-air update settings are hidden. Close the stock
Cap LoRa-1262 and meshterm apps first: only one app can use the radio, and
Camillia's radio runs only while it is open.

On the Raspberry Pi desktop (the Zero on a monitor), Camillia is under
**Radio** in the menu once it has been started from the launcher. There it is
a desktop app of its own, on the same messages, nodes and settings: three views,
**Home** (the [home dashboard](#home-dashboard), which it opens on), **Chats**
(the channels and direct messages) and **Nodes** (the node list, sortable, with
the selected node's details), switched in the header bar or with **Ctrl+1**,
**Ctrl+2** and **Ctrl+3**; **Ctrl+Q** quits. A node's menu (right-click, or its
⋮ button) holds traceroute, locate (the node on a map), line of sight and remote
admin, and the menu at the right of the header bar the Tools screen's tools,
**Node Map** (every node with a position, on a map; see
[MAPS.md](MAPS.md#cardputerzero-desktop-app)) and **Preferences**
(**Ctrl+comma**). The **New Conversation** button (**Ctrl+N**) sits to the
right of the view switcher. The window wears Camillia's own [theme](#theme), the
one the Zero's screen uses: pick it under **Preferences → Display → Theme**,
which lists the built-in themes and your custom ones, and the window repaints
at once (a theme chosen on the Zero or in Web Config shows there too). Narrow
the window below about 640 pixels and the chat list folds away behind a **#**
button at the top left, which opens it as a drop-down, and the view names turn
to icons; on Nodes, a node's details slide over the table when you click it,
and close with **×** or Esc. Widen it again and all of it comes back.
Right-click a message for the handhelds' Message Actions: Reply, a reaction
(**Other…** opens the full emoji picker), Message Info, and the sender's
Traceroute, Message, Request Node Info, Request Position and Ignore. While the window is in the
background, what would alert on the Zero shows as a desktop notification.
[BUILD.md](BUILD.md#m5stack-cardputerzero-linux) lists everything it has. Only
one copy runs at a time, so close it in one place before starting it in the
other.

On the Zero's own screen the keys are the Cardputer's above, plus:

- **Esc** goes back; **Esc twice** quickly goes to the
  [home dashboard](#home-dashboard), which this board has; **Esc held for 3
  seconds** quits, with a ring counting down while it is held
- Outside text entry the number row works like the T-Display P4's F-keys:
  **1** Home, **2** Chat, **3** DMs, **4** Nodes, **5** Tools, **6** Config,
  **0** Help
- Up, Down, Left and Right move the Config grid and grid popups the way they are
  drawn

Wi-Fi, Bluetooth and GPS belong to the system: switch and set them up in its
own settings. Camillia has no rows to turn them off or configure them (no WiFi,
Choose WiFi, Bluetooth Keyboard or GPS toggles, no GPS poll or standby
settings, and no Wi-Fi step in first-time setup); see [Web Config](#web-config)
for the port. What Camillia shares stays yours to choose: position broadcast,
its interval and precision, and the other privacy settings. A Bluetooth keyboard
paired and connected in the system's settings types into Camillia.

The display, sound and clock are the system's too. Set them in the launcher's
Settings app:
- **Brightness** and **screen timeout**: Camillia uses the launcher's values
  each time it starts and gives the screen back at the launcher's brightness
  when it quits. The **Lock Screen** rows stay Camillia's; set the lock screen's
  own brightness on the Web Config page. On the desktop, the brightness and
  the screen blanking are the monitor's and the desktop's.
- **Volume**: message alerts and the splash melody play through the system's
  sound, at the launcher's volume. **Notification Sound** and **Splash Melody**
  still choose what plays. The desktop app plays neither: its alerts are the
  desktop's notifications.
- **Clock and timezone**: these are the system's, kept by its own network time.
  **Clock Format** is still Camillia's.

Camillia has none of its own rows for these, on the device or on the Web Config
page: no Brightness, Screen Timeout, Volume, Time & Date, Time Zone, NTP
Server, Power Saving or Battery Calibration.

### Nicolai Electronics Tanmatsu (tanmatsu)

- **F1** Home, **F2** channels, **F3** DMs, **F4** Nodes, **F5** Tools, **F6**
  Config
- Arrow keys scroll and switch channel; **Fn+Up/Down** pages; **Fn+Backspace**
  is Back. In the compose box the arrow keys move the caret
- **Channel Panel** (Config → Display) docks the channel list beside the chat
  (Locked, the default) or makes it a drawer (Unlocked). Docked, Left or C moves
  into the list, Up/Down and Enter switch channel, Right returns to the chat and
  Right again undocks it. Undocked, Left opens the drawer and Left again docks it
- **Keyboard Light** (Config, and in web config) picks Low, Medium (the
  default), High or Off; the keyboard goes dark while the screen sleeps
- No Bluetooth keyboard support yet, and no GPS or touch panel

### Elecrow ThinkNode M9 (m9)

- Dedicated hardware buttons below the screen jump straight to a surface from
  anywhere, closing whatever is open first: **Messages** (chat), **Home** (the
  home dashboard), the function key below Home (DMs), the key below Back
  (Tools), and **Map** (Discovery)
- **Home** opens the **home dashboard**: the lock screen's glance header — node
  name, clock, conditions, date, battery — over the two radio-health charts,
  channel utilisation on the left and SNR/RSSI on the right. The shortcut bar
  stays along the bottom, so the key hints are still there. It is a place to
  look at the node rather than at the mesh, which is why it is separate from
  chat
- **The device boots onto the dashboard.** Chat is built underneath it and is
  one press of Messages away
- **Messages** returns to the chat screen on the first channel. Pressed when you
  are already on the chat screen with nothing over it, it opens the **channel
  list** instead, so a second press is how you change channel. With the list
  already open it closes it and stops there. This is what Home used to do
- **Nodes has no dedicated button on this board.** Five destinations and four
  buttons, and the roster is the one that is looked up rather than lived in —
  N reaches it from the keyboard, as does Tools' own list
- **The keypad light cannot be held on, and there is no shortcut for it.** The
  LEDs belong to the keyboard's companion controller, not to this firmware. That
  controller lights them for about ten seconds after a keypress and then puts
  them out again, which is the whole of the behaviour — a keypad that seems to
  light inconsistently is that timeout, not a fault. The one register the host
  can write (`KB_REG_BACKLIGHT`) sets how bright that auto-light is; writing 255
  lights nothing on its own, so there is no setting this firmware could offer
  that would keep the keypad lit. Verified on hardware against the early
  ESP32-S2 controller. The T-Deck Pro's **Alt+B** has no equivalent here
- **Keyboard Light** (Config, and in web config) sets how bright that auto-light
  is: Low, Medium, High or Off. It is the one part of the keypad light this
  firmware can control. **Off** stops the controller lighting the keypad at all,
  and it stays off until the device is next power-cycled — so turning it back up
  takes effect after a power cycle, not immediately. Every other change applies
  at once. The level is written again at each boot, because the controller comes
  up at its own default rather than yours
- **Ctrl opens the emoji tray while composing**, with the glyph inserted at the
  cursor. The key did nothing at all before. The keyboard's own symbol layer is
  the controller's business and is unaffected
- **Hold the d-pad centre to put the screen to sleep** (or raise the lock
  screen, see [Lock screen](#lock-screen)) — the same gesture as
  holding the T-Deck's trackball click. A tap of the centre is still Enter. How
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
- No touch panel and no trackball — the keyboard and d-pad are the only input

### LilyGo T-Display P4 keyboard expansion (p4-amoled-*)

- **Clip it on or take it off at any time.** The expansion is detected within a
  couple of seconds of being attached or removed, so it no longer has to be on
  at boot. Everything below applies only while it is attached; without it the
  P4 is the touch-first device it always was
- **Attaching it in portrait switches to landscape.** A dialog counts down ten
  seconds and then reboots into landscape. **Reboot now** (or Enter) skips the
  wait; **Cancel** (or Esc) stays in portrait. Taking the keyboard off changes
  nothing, because landscape works fine without it. Only putting the keyboard on
  counts: choose Portrait in Config with it attached and the device stays in
  portrait, across reboots too, until the keyboard is removed and attached
  again. The dialog waits for first-time setup to finish and for the screen to
  be on and unlocked, and closes on its own if the keyboard is removed during
  the countdown. An unsent message in the compose box is lost on the reboot
- **The F-keys follow the navigation bar from left to right:** F1 Home, F2 Chat,
  F3 DMs, F4 Nodes, F5 Tools, F6 Config. F10 opens Help. F8 and F9 do nothing.
  F2 pressed while chat is already showing slides the channel list out, and
  pressed again closes it, wherever the list is a drawer (portrait, and
  landscape with the side navigation column)
- **In landscape, each navigation bar button shows the F-key that opens it**,
  small beside its icon. Portrait has no room for the labels, but the keys work
  the same
- **The on-screen keyboard stays away.** Compose, channel editing, the Wi-Fi
  password, node name and node filter fields, the admin terminal and first-time
  setup all take typing from the expansion instead. The compose box gets the
  space back and shows twice as many lines
- **Left and Right move the cursor inside a text field.** Up and Down move
  through the channel list and wrap at either end
- **Space starts a new message on the chat screen; Enter does not.** Enter puts
  the cursor on the newest message, and a second Enter opens
  [Message Actions](#message-actions), as on the other keyboard boards. The
  on-screen New Message button still works as before
- **Enter on the channel list opens the highlighted channel.** With the list
  slid out (F2), Up and Down pick a channel and Enter closes the list onto it;
  Esc closes it the same way
- **In landscape, Right and Left move between the channel list and the chat.**
  Right from the list puts the cursor on the newest message; Up and Down then
  step through messages and Enter opens [Message Actions](#message-actions).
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
- **Keyboard Light** (Config, and in web config) picks the same levels. It sets
  how bright the light is when it is on; F7 still decides whether it is on.
  Picking a level turns the light back on if F7 had switched it off
- The expansion also carries an NFC reader, a 2.4 GHz transceiver and a sub-GHz
  transceiver, each with its own antenna. Camillia does not use them; mesh
  traffic always goes through the main board's LoRa radio and the antenna chosen
  under [Antenna (T-Display P4)](#antenna-t-display-p4)

### Attaky Mesh Deck (mesh-deck)

- **The R button is the screen key** — the rightmost of the shoulder pair along
  the top edge. It takes the same tap/hold rule as every other board: tap to put
  the device away or raise the lock screen, hold two seconds to unlock. The BOOT
  button does the same job on a pin that can also wake the CPU out of a
  light-sleep nap. See [Lock screen](#lock-screen)
- **The hardware Power button is deliberately left alone.** A long press there
  cuts power below firmware at roughly the same two seconds that unlocks, so a
  hold on that pin could only ever end as a shutdown
- Alt+H returns directly to chat from Config, filters, nested pickers, and the
  other device surfaces. It closes things; it does not open the channel list —
  a plain C on the chat screen does that (or a swipe in from the left edge of
  the touchscreen), and leaving the channel list open on this board slows the
  keyboard scan (see the note in `readKey()`, src/keyboard.cpp).
- Alt is read as a held modifier from the left keyboard expander at row 4,
  column 2; an ordinary H remains available for Home.

### Heltec WiFi LoRa 32 V4 + TFT expansion

Builds: `heltec-v4`

- Primary usage is touch (no dedicated hardware keyboard shortcuts)
- **Chat and DM transcripts survive a reboot.** This board has no card slot, so
  they go to a LittleFS partition in its own flash. Devices flashed before this
  existed need one USB flash to get the partition — the partition table is not
  part of an OTA update, so an OTA alone leaves history in RAM as before
- Bottom touch nav: Home, Chat, DM, Nodes, Tools, Config, Help — the same seven
  in the same order everywhere.
  Actions is not one of them: it acts on the channel you are reading, so it
  lives on the chat screen only
- **Under the chat: Actions on the left, New Message on the right**, splitting
  that strip one third to two thirds. Both act on the conversation you are
  reading, which is why they are together under it rather than in the nav bar.
  With a message selected the button reads Reply / New (Longpress): tap to
  reply, hold to write a new message instead
- DM delete trigger: long-press a conversation row for 3 seconds, then answer
  the Delete conversation? dialog
- Tap and hold a chat message to open Message Actions (reactions, Reply, and
  the sender's node actions). On this
  build that is the only route to the menu from chat, since Enter keeps its
  new-message binding below
- The Space/Enter remap above does **not** apply here: this build is touch-first,
  so Enter keeps its original "new message" behavior

![Chat screen (Outline)](screenshots/RiCa_screen_20260730_193708.png)
![Chat screen 2 (Bubble)](screenshots/RiCa_screen_20260730_193759.png)
![New message](screenshots/RiCa_screen_20260730_193858.png)
![Emojis](screenshots/RiCa_screen_20260730_193919.png)

## Home dashboard

Every build with a display except the ESP32 Cardputer (`cardputer-cap`) opens a
**home dashboard** — the CardputerZero app has one too: the
lock screen's glance header — node name, clock, conditions, date, battery — over
two charts of the radio's own health, channel utilisation and SNR/RSSI.

**The band under the header is a carousel of three pages.** The charts are the
first of them; the other two answer who is out there rather than how the radio
is doing, from the two ends of one ordering. (The lock screen runs the same
carousel with a messages page in front — see [Lock screen](#lock-screen).)

| Page | What it shows |
| --- | --- |
| `CHANNEL UTIL` / `SNR / RSSI` | The two charts, as before |
| `RECENTLY HEARD` | The nodes heard from most recently, newest first, by name with how long ago |
| `LONGEST SILENT` | The nodes heard from longest ago, oldest first |

A small `<` and `>` sit at the edges of the band to mark that it turns. They are
a hint, not buttons — the gesture is what drives it.

Swipe **right** to go forward and **left** to go back; it wraps both ways, so
you are never more than a swipe or two from any page. Off the touch panel it
turns on **left/right or up/down**, whichever the board has: the T-Lora Pager's
rotary wheel, the M9's and Mesh Deck's d-pads, the T-Deck's trackball. On any
build with a keyboard, **j and k** turn it too — k forward and j back, matching
the way j and k move everywhere else on this firmware (j is up, not vim's j is
down). Nothing on this band scrolls, so both axes are free to mean "turn the
page".

**On the T-Deck Pro, tap the band to turn it forward.** Swiping an e-paper panel
is awkward — the touch controller is sampling against a refresh measured in
hundreds of milliseconds, so the drag has to be slow and deliberate to register,
where a tap is one unambiguous event. A tap anywhere on the band moves one page
forward and wraps, and the keyboard's left/right still goes back, so nothing is
out of reach. The other boards keep tap free; swiping there is no trouble. The page slides
rather than cutting, so you can see which way the carousel went; the T-Deck Pro
swaps instantly instead, because every animated frame there is a full e-paper
refresh.

**On a wide enough panel the two node lists share one page**, side by side, the
same way the two charts already do — so the carousel is two pages rather than
three and twice as many nodes are on screen at once. That is the same
measurement the charts use (a panel 300 px or wider), so the T-Deck, Mesh Deck,
M9, Wio and the Heltec boards in landscape pair them up, while the T-Deck Pro
and anything in portrait keeps a page each.

**Each row is a name and an age.** The name is the node's **long name** when it
has sent one, falling back to its short name and then to its `!hex` id — the
same order the Discovery and Beacons screens use. The age sits against the right
edge and reads `45s`, `12m`, `3h`, `2d`. A name too long for the card is
ellipsized rather than clipped, and the age is never the part that gets squeezed
out: it is what the page is sorted by, so it always stays on screen.

**How many rows a node page shows depends on the panel.** The band is whatever
height is left under the header, and the pages fill it — a 480x222 Pager fits
several more rows than a portrait T-Deck Pro.

Only nodes actually **heard since boot** are listed. Node records restored from
flash at startup have no last-heard time until a packet arrives, so they are
left out rather than filling `LONGEST SILENT` with nodes the device has not
actually met this session. A page with nothing to show says **Nothing heard
yet** rather than sitting blank.

Which page you left it on is remembered until the device restarts, so pressing
Home returns you to the one you were reading rather than always to the charts.

**The dashboard follows the UI theme.** Background, header type and the chart
cards all come from the theme you picked, so it looks like the rest of the
device rather than a black slab in the middle of a light theme. The node name
takes the theme's accent colour; everything else is the theme's normal text ink.
The lock screen is deliberately not themed — it is what the device looks like
with the UI put away, and stays white-on-black (black-on-white on the T-Deck
Pro's e-paper, which has no colour to give either screen).

**The footer becomes a notification ticker.** This follows the footer rather
than the board: wherever the footer is a key-hint strip — which is every board
with the nav bar switched off, and on the M9 and T-Lora Pager that is the
default — the hints are replaced while the dashboard is up by the messages that
have arrived: newest first, as `14:32 #general Alice: body`, up to three of
them, scrolling if they do not fit. The hints name keys that belong to the chat
screen, so they were only ever noise here.

With nothing unread it reads **No new messages** and does not scroll. Leaving
the dashboard puts the key hints straight back.

Boards whose footer is the nav bar have no text row to use, so they keep the bar
as it is — including the M9 and the Pager once the bar is switched on there,
which trades the ticker away for it. The T-Deck Pro keeps the plain hidden hints,
because a scrolling label is an animation and every frame of one is a full
e-paper refresh.

GPS and Wi-Fi icons appear in the dashboard's top band **only on the touch-only
boards** (Heltec, Wio), where the bar along the bottom is icon buttons with no
room for status and the chat screen's own copy is covered by the dashboard.
Everywhere else that bar is already showing them a few centimetres below, so the
dashboard leaves them out rather than putting the same two icons on screen
twice. The key-hint strip carries the icons too, so the dashboard follows
whichever footer is actually there rather than asking which board it is on. The
shortcut bar or nav bar stays along the bottom; on keyboard builds the chat
screen's key hints are hidden while it is up, because they describe a screen you
are not looking at. **The device boots onto it.**

Where the charts sit side by side on a landscape panel, they stack on a portrait
one, and each card puts its heading and current reading on one line there to
leave the chart some height.

How you reach it depends on the board:

- **M9** — the **Home** button. **Messages** is the chat screen, and a second
  press of Messages opens the channel list
- **Touch-only boards (Heltec, Wio)** — the nav bar's **Home** cell, with a
  **Chats** cell beside it for the messages. Whichever of the two you are on is
  the lit cell
- **Keyboard boards** — **H** on the chat screen, or the **Alt+H / Sym+H**
  chord. **C** is the chat screen (a second C opens the
  [channel list](#channel-list) drawer, where the board has one rather than an
  anchored list), and **F** is Config, which
  used to be C. D, N and L are unchanged, and **P** is Help
- The **Alt+C chord** goes to chat *without* opening the channel list. That is
  deliberate: the chord is the reflexive "get me out of here" gesture, and
  binding it to the channel list is what once had the Mesh Deck dropping
  keystrokes. A plain C, typed on purpose, still opens the list
- **Every nav-bar destination has an Alt chord**, on the keyboards that have an
  Alt of their own: Alt+H (Home), Alt+C (Chat), Alt+F (Config), Alt+D, Alt+N,
  Alt+L (Tools) and Alt+P (Help). A chord reaches its destination from anywhere
  — out of a filter, a picker or a text field, where the plain letter would be
  typed instead. Plain P still means what it means on the screen you are on,
  such as (P)reset inside Discovery, because the keyboard resolves Alt before
  the letter is read
- Which boards: **T-Deck**, **Mesh Deck** and **Cardputer** share one chord
  table; the **T-Deck Pro** has its own, identical except that Config has no
  chord there (Alt+F is next-channel on that keyboard — plain F still opens
  Config, as does the nav bar). On the **Cardputer** there is no dashboard, so
  Alt+H means "close everything and get back to chat", and Config is Alt+C
  rather than Alt+F. The **Pager** has no Alt at all, and the **M9**'s keyboard
  controller resolves Alt before the firmware sees it — on those two the plain
  letters on the chat screen are the way in, plus the M9's dedicated buttons
- **T-Deck Pro exception**: Config has no Alt chord there. Alt+F is already
  next-channel on that keyboard, and the pair of channel chords straddle Alt+D
  on the physical home row. Plain F still opens Config, as does the nav bar
- **Cardputer** (`cardputer-cap`) has no dashboard. Its 240x135 panel does not build the glance
  header this is made of — so its footer is never the ticker, and the nav bar
  simply replaces the key hints there full-time

On the T-Deck Pro the charts update once a minute rather than on every packet.
A redraw there is an e-paper refresh, and this screen opens itself.

**In the CardputerZero's desktop app** on the Pi desktop (see
[above](#m5stack-cardputerzero-linux-app)), Home is the first of the three views
(**Ctrl+1**) and the one it opens on. It is the same dashboard laid out for a
window, with nothing to turn: the date along the top with the GPS icon (unless
GPS is off), the network icon and, where there is one, the battery; the node's
name, clock, ID, short name, version and role beside the [weather](#weather)
while its reading is under two hours old; the two charts side by side, then
the two node lists, and under them up to three messages not read yet, newest
first. Click a chart to open it, a node list for Nodes, the weather for
Weather and a message for its conversation. A message leaves the list once its
conversation has been read. A conversation whose messages have all been pushed
out by newer ones (sixteen are kept) shows as **Name: N new messages** instead.

## Unread indicators

Unread messages are marked in two places, and which one you get depends on
whether the bottom nav bar is showing. On every board with a keyboard the bar is
a setting (Config &rarr; **Nav Bar**), and the alert follows the setting, not the
board — turn the bar on and the mark moves onto it:

- **With the nav bar** — the **Chats** cell blinks for unread channel traffic
  and the **DM** cell blinks for unread private messages, on the same half-second
  phase, in the same amber. The alert and the way to answer it are the same
  control. **The whole cell flashes**, not just the glyph inside it: on a bar of
  icon buttons a recoloured 14 px symbol is easy to miss, and a button that
  changes colour is not
- **Without it** — two glyphs sit at the right-hand end of the key-hint footer,
  beside the GPS and Wi-Fi readouts: a **bell** for channels and an **envelope**
  for DMs. Different shapes, because they blink together and sit a few pixels
  apart

With the bar up, the status cluster at its right-hand end is now just GPS and
Wi-Fi — the envelope and bell are gone from it, since the cells say the same
thing — and the buttons grow into the width they were holding.

**On the T-Deck Pro the cell is held, not blinked**, and it is marked with a
heavier border rather than a fill. Every flip is a full e-paper refresh: at twice
a second that is visibly slow and a real cost in battery, so the cell stays
marked until the conversation is opened. The border rather than a fill because a
filled cell on a one-bit panel is a black box with the glyph buried in it.

Either way the mark clears as soon as you open the conversation, and a muted
channel raises nothing.

## Live screen

Live shows decoded RX and TX traffic with per-traffic coloring.

- **Live is reached through Tools**, which is its own destination now: **L** on
  keyboard builds, the wrench cell on the nav bar, or the **Alt+L** chord. Live
  is the first row of the Tools grid
- Scroll with Up and Down input
- Press C to clear the log (on touch builds, tap the Clear button beside Filter
  above the feed)
- Press F for the traffic filter (on touch builds, the Filter button above the
  feed) — see [Traffic filter](#traffic-filter) below
- Backing out of Live, or out of any other tool, returns to the chat screen.
  Tools closes itself on the way into whatever you picked, so there is no
  half-way house to come back to

### Traffic filter

On a busy mesh the lines worth reading — text, DMs, errors — scroll away under
position and telemetry chatter. The filter narrows the feed to one kind of
traffic.

- Press **F** to open the picker (on Heltec, tap the filter button in the Live
  header). F again closes it, as does the device close key; neither changes the
  filter
- Move with Up/Down, hop columns with Left/Right, and press Enter to apply. The
  picker opens on the filter already in force
- Options: **All** (the default), Text, DMs, Position, Telemetry, Node info,
  ACKs, Encrypted, Errors, and Other — the last one catching anything the named
  rows do not, so no line is unreachable. Each covers both directions: *Text* is
  sent and received text, not one or the other
- The active filter is shown in the Live header, e.g. `Filter: Telemetry`
- **The filter only changes what is drawn.** Nothing is dropped from the log:
  switching back to All shows everything that arrived while a filter was up, and
  C still clears the whole buffer regardless of what is on screen
- New matching traffic keeps appending live while a filter is active
- When a filter matches nothing the screen says so by name, so an empty list
  can't be mistaken for a silent radio
- The filter resets to All each time you open Live. It is a way of looking at
  the feed, not a setting, so one left on can never masquerade as a quiet mesh

### Discovery

Not available on Cardputer: the neighbor table and result buffer cost about 3 KB
of internal RAM, and first-boot onboarding there (WiFi AP plus the lite web
config) has less headroom than that. The Tools modal on Cardputer holds the two
charts and Beacons. Cardputer still broadcasts its own NeighborInfo and still
answers other nodes' discovery sweeps — it just does not keep or display the map.

Discovery answers what the Nodes screen cannot: not just who we have heard from,
but how the mesh is shaped around us. It groups every node we know of into
direct neighbors (with the SNR we measured), nodes by hop count, nodes whose
packets never said how far away they are, and — the group nothing else shows —
nodes we have only ever heard *about*, because a neighbor listed them in its own
neighbor report.

- Open from Live → Tools → Discovery
- **C stops a run early.** While a sweep or a preset scan is going, C cancels it
  and keeps whatever it has already heard — a scan also retunes the radio back
  to your own preset on the way out. With nothing running, C clears the list as
  before. Cancelling does not hand back a fresh sweep straight away: the
  broadcast has already gone out, so the usual cooldown still applies
- **Both Sweep and a preset scan open Sweep/Scan Settings first**, which asks
  how long to listen — 30 sec, 1, 2,
  5, 10, 15 or 30 min, or 1, 2 or 6 hours. **A long preset scan is not the same
  as a long sweep:** a scan parks the radio on the foreign preset for the whole
  window, so the node is deaf to its own mesh until it ends. Six hours of that
  is six hours of messages on your own channels that never arrive, and nothing
  afterwards will tell you what you missed. A sweep costs only the wait. A sweep opens on 1 min and a scan on 5, which is what they
  used to be fixed at, and each remembers what you last chose for it. The window
  cannot be changed once a run has started: it is what decides when the results
  are called final. A sweep that cannot run right now says so before it asks
- Scroll with Up and Down input
- Results are laid out to suit the panel: three columns on the T-Lora Pager
  (direct / distance / heard about), two on the T-Deck and Mesh Deck (heard
  about on the right), and a single stacked column on Heltec, which uses a
  larger result font
- Nodes show their long name when one is known, falling back to the short name
  and then the hex id. Names are clipped to the column width rather than
  wrapped, so the list stays scannable — the full name is on the Nodes screen
- Group headings (DIRECT, 1 HOP, HEARD ABOUT, …) are drawn larger and in amber
  so the groups separate at a glance
- Everything above is passive: it is built from NeighborInfo broadcasts that were
  already arriving, and costs no extra airtime
- Press W (Heltec: the Sweep button) to sweep: **one** NodeInfo broadcast asking
  nodes within 3 hops to answer, and replies are counted for the duration set in
  **Sweep/Scan Settings** (1 min by default). Never
  automatic. A sweep is refused, with the reason on screen, when one ran less
  than 60 s ago, when channel utilization is at or above 25%, or when the radio
  is not ready.
- We answer other nodes' sweeps too, at most once per requester per hour
- Press C (Heltec: the Clear button) to clear. Every group empties, and the
  screen refills from live traffic — a node reappears the moment it next
  transmits, and a neighbor report when that node next broadcasts one. That
  turns the screen into "who is out there right now" rather than everything
  this device has ever met, which is the useful question after moving.
  Clearing is not destructive and does not touch the Nodes screen: stored
  neighbor reports really are dropped, but the rest is hidden by a timestamp,
  not deleted. Node records, names and last-heard times are all untouched —
  discarding those is Config → Clear Messages/Nodes.
- Press S to save a snapshot, on boards with file storage (an SD card or
  internal flash). Writes `/camillia/discovery-YYYYMMDD-HHMMSS.json` — timestamped, so
  saves never overwrite each other, and suffixed `-2`, `-3`… if two land in the
  same second. With no clock set yet the name falls back to uptime
  (`discovery-boot-123s.json`) and the file's `generated` field is `null`
  rather than a made-up date. The JSON carries every group the screen draws
  plus the raw neighbor reports, so the graph can be rebuilt from the file.
- **Save while discovering** (Sweep/Scan Settings, under the duration; off by
  default, and Space toggles it whenever there is a keyboard, including one
  attached to a touch board) saves the run as it goes
  instead of waiting for S. The run gets one file of its own, named the same
  way, rewritten as results change (at most every 5 seconds) and once more when
  the run ends — finished, cancelled or cut short — so what was heard is on the
  card even if the device loses power mid-run. While it runs the status line
  names the file ("Sweeping... 1m/5m - saving to discovery-….json"), and it
  ends in "- saved" when it closes. The choice lasts until reboot. Only offered on
  builds with storage.
- Close with the device close key (see device sections below)

### Beacons

Beacons are advertisements from *other* meshes — see [Mesh beacons](#mesh-beacons)
for what they are and for the settings that turn listening and broadcasting on.
This screen is where the ones this device heard are shown, under a line on its
own beacon. It is available on every board,
Cardputer included: there is no neighbor table behind it, just the handful of
records the receive path fills in.

They get a screen of their own rather than a group on Discovery because of the
timing. A sender only beacons on its own schedule, minutes or hours apart, and
only while it has retuned onto your channel, preset and region — so a group on a
screen built around a 60-second sweep was empty nearly every time you looked at
it.

- Open from Live → Tools → Beacons (B), or the Beacons cell on Heltec
- Scroll with Up and Down input
- The top line reports this device's own beacon: *Your beacon: off*, or the
  target preset with when the next one is due and when the last one went
  (*Your beacon: LongFast · next in 42 min · last 14:05*). When a beacon is
  being held it says why — *held - Discovery scan*, *held - airtime*, or
  *LongFast not available in* your region
- One card per sender, newest first, holding everything that beacon carried: the
  sender (its name if this device happens to know it, otherwise the hex id), the
  message it sent, what it offered, the SNR, RSSI and hop count it arrived with,
  and when it was last heard
- The offer line reads *channel / preset / region* — whichever parts the beacon
  carried, `(nothing)` when it carried none, plus *slot N* when the sender is on
  a non-default frequency slot. A `*` after a channel name means the
  offer included a key, and `AEAD` means the channel uses Meshtastic 2.8.1's
  authenticated encryption, so joining it means turning AEAD on for that channel
  here too (see [Authenticated channels (AEAD)](#authenticated-channels-aead)).
  Nothing here is
  ever applied to your radio; acting on an offer is manual, on the Config screen
- Once a sender has beaconed twice, its card also says how many have been heard
  and roughly how far apart they have been — which is the number that tells you
  when it is worth looking again
- Eight senders are kept (four on Cardputer). A repeat from a known sender
  updates its card rather than taking a second slot; a ninth sender pushes out
  the one heard longest ago
- Press C (Heltec: the Clear button) to clear. The list refills only as senders
  beacon again, which can be a long wait — nothing else is affected
- The list also empties when Listen is switched off, so an old offer can never
  sit on screen after listening has been turned off
- Close with the device close key (see device sections below)

### Weather

Current conditions for wherever the node is: temperature and what it feels
like, the sky, humidity, and wind with its gusts and direction. Current
conditions only — no forecast.

- Open from Live → Tools → Weather (W). The title names the place the reading
  is for — "Weather - Golden, CO" — when the proxy can resolve one
- Units follow **Config → Units**; there is nothing to set separately
- The reading is fetched when you open the screen and then cached for ten
  minutes, so reopening it is free. **R** refetches inside that window — after a
  failure, or once you have moved
- **Works out of the box.** It ships pointing at a public proxy
  (`http://weather.camillia.sumat.org`), because this firmware has no TLS client
  and weather APIs are HTTPS-only, so something has to bridge the two. Point
  Web Config → **Weather Server** at your own instead, or clear the field to
  turn the screen off entirely — see [docs/WEATHER.md](WEATHER.md), which
  includes the container and the contract
- The position is **rounded to about a kilometre before it leaves the device**,
  and the screen says so. Weather is a town-resolution question. This is
  independent of Share Location, which governs what goes out over the mesh; to
  send nothing at all, leave the Weather Server field empty
- A reading that fails to refresh is kept and shown with its age rather than
  discarded, so a dropped Wi-Fi connection leaves you the last thing that worked
- **The lock screen and home dashboard show the reading beside the clock**, sky
  on the node name's row and temperature on the clock's, with a **vertical rule
  down the middle** separating the two columns. With no reading — never fetched,
  no server set, or the cached one too old to believe — that half is empty, so
  the rule disappears and the node name and clock **centre on the panel**
  instead of staying pinned to the left with dead space beside them. Both move
  back when a reading lands
- Every failure names what to change: no server set, no position, no Wi-Fi, the
  proxy unreachable, or the proxy answering with something that is not weather
- Available on every board. The server address is set in Config → Mesh
  Services → Weather Server, or in web config under Device (the lite page has
  it too, which is how the Cardputer sets it) — and the shipped default means
  it works without setting anything. Its 240x135 panel gets a compact layout: a smaller headline
  and three detail lines instead of four

### MQTT Monitor

Not available on Cardputer, for the same reasons Discovery is not: first-boot
onboarding there has no heap to spare, and a two-column list on a 240x135 panel
is not where you would want to read this.

A census of what is arriving on the broker: a scrolling grid of channels under
`<root>/2/e/#` and the number of messages seen on each, laid out two cells to a
line so the panel is not mostly empty space. It answers
"is this root actually carrying traffic, and on which channels" without spending
the RAM a message viewer would — payloads are counted and dropped, never stored
or displayed.

- Open from Live → Tools → MQTT (M), or the MQTT cell on Heltec
- Requires a build with WiFi, WiFi switched on, the MQTT bridge on, and a broker
  session. When any of those is missing the screen says which one instead of
  showing an empty list
- The title is the filter being watched, `<root>/2/e/#`
- **Rows are channels, not whole topics.** An envelope topic is
  `<root>/2/e/<channel>/<gateway>`, and the gateway is merged away, so three
  gateways relaying KAM-NET are one row reading 3 rather than three rows
  reading 1:

  ```
  msh/US/MI/2/e/KAM-NET/!699c90c8  ┐
  msh/US/MI/2/e/KAM-NET/!699c9234  ┴──▶   KAM-NET    2
  msh/US/MI/2/e/CFW/!b2a77a48      ───▶   CFW        1
  ```

- Counts uptick live as messages arrive, and only while the screen is up
- The status line reads *channels · messages · how long this session has been
  counting*, so a message count has a denominator
- Cells fill left to right, top to bottom, in first-seen order, and stay put;
  only the numbers move. Nothing is sorted or reshuffled under you while you read
- Nothing persists unless you ask it to. Counting starts when the screen opens,
  the table is freed when it closes, and reopening starts from zero. Press C
  (Heltec: the Reset button) to start over without leaving the screen
- **Press W (Heltec: the Scan button) for a timed scan that can save as it
  runs.** See [Scanning and saving](#scanning-and-saving) below
- **Press S (Heltec: the Send button) to put the top 5 channels on the mesh.**
  See [Sending a summary](#sending-a-summary) below
- Bounded on purpose, so leaving it up all day costs what one minute costs: 32
  channels are tracked and messages on channels past that are tallied together
  as `(+n off-list)` on the status line rather than evicting a row. Every counter
  stops at 999999 and prints with a `+` instead of wrapping
- It rides the subscription the bridge already holds rather than opening a
  second connection, so it neither adds broker load nor changes what the bridge
  does with downlink traffic
- Close with the device close key (see device sections below)

#### Scanning and saving

A scan is a count over a window you choose, set up the same way as a Discovery
sweep.

- Press **W** (on Heltec, the **Scan** button in the header). **MQTT Scan
  Settings** asks how long to listen — 1 minute to 6 hours, opening on whatever
  you used last — and, on boards with an SD card or internal file storage, offers
  **Save while scanning**. Space toggles the box whenever there is a keyboard,
  including one attached to a touch board; Enter starts
- Starting a scan restarts the count, so the result covers exactly that window.
  The status line counts towards it, such as `12 chans  400 msgs  5m/1h`, with
  `saving` added while a file is being written
- With Save while scanning ticked, the scan writes
  `/camillia/mqtt-<date>-<time>.json` when it starts and rewrites it at most every
  five seconds while messages keep arriving, so a scan cut short by a reboot or a
  flat battery still leaves what it had. The file holds the root and filter, the
  window and how much of it had run, the totals (including off-list messages) and
  every channel with its count, in the order the screen shows them
- When the window closes the scan ends with one last write and says so on the
  status line — `Scan done - saved mqtt-20260924-221500.json`. Counting carries on
  afterwards as normal
- Closing the screen, pressing C, or starting another scan ends the current one
  early, with the same final write first. The file's `"done"` field is true only
  for a scan that was ended this way, never for one interrupted by power loss
- Save while scanning is off at boot and remembered until the next reboot

#### Sending a summary

Puts the five busiest channels and their counts on the mesh as an ordinary text
message, for when what the broker is carrying is worth telling people who are not
standing next to you.

- Press **S** (on Heltec, the **Send** button in the header) to start
- Pick a channel from the grid — every configured channel is listed, the same
  slots the channel list shows. Move with Up/Down, hop columns with
  Left/Right, Enter picks; on Heltec, tap one
- **A confirmation follows, showing the exact text that will be transmitted** and
  the channel it is going to. Enter sends, the close key cancels (on Heltec, the
  Send and Cancel buttons). The backdrop is not a dismiss target here — this is
  the last gate before a transmission, so leaving it takes a deliberate no
- The message reads like
  `MQTT msh/US/MI 12m: KAM-NET 42, CFW 18, LongFast 7`, and is trimmed to whole
  entries if it would run past Meshtastic's 200-byte text limit
- **One send per minute.** After a successful send the action is refused for 60
  seconds and says how long is left — this is a broadcast on a shared channel and
  it should not be possible to lean on the key. A send that fails to transmit
  does not start the clock
- Refusals and results appear on the status line for a few seconds: `Sent to
  LongFast`, `Wait 43s before sending again`, or
  `Nothing recorded yet - nothing to send`

### MECP emergency codes

[MECP](https://github.com/mecp-org/MECP) (Mesh Emergency Communication Protocol,
v1.4.0) is plain text that any Meshtastic client can send: `MECP/<severity>/`
then three-character codes, then optional free text. `MECP/0/M01 M04 3pax`
means *MAYDAY: injury, unconscious person, 3 people*.

**Reading.** A channel message or DM that is MECP is drawn decoded, in the UI
language when MECP has a pack for it (English otherwise):
`MAYDAY: Injury · Unconscious person · Person count: 3`. Person counts, times,
call signs and durations in the free text are made readable too. In the
classic chat style a received MECP line is coloured by severity — red MAYDAY,
orange urgent, amber safety, blue routine. The message itself is not changed:
replies quote it as sent, and for a channel message the message action menu
shows the original text on a line under its title. Received *beacon acknowledged* (B02) and *cancel
beacon* (B03) are only displayed; Camillia does not change its own beacon rate.

**Writing.** Tools → MECP (**E**) opens one form of dropdowns: *Action*
(*Compose message*), *Severity* (it starts on routine, never MAYDAY),
*Category* and *Code*, an optional *2nd category* and *2nd code*, the person
count, *Position & time* (*Attach* adds your GPS fix, or the fixed position
set in Config, and the local time), an optional *Note* and the *Channel* to
send on. The channel is always chosen here, never taken from the chat screen;
it starts on the primary channel, then on the last one you used. *Send* sends
it. On screens too short for every row (CardputerZero, T-Deck) the form is
split into pages with *Previous* and *Next*.

With keys: Up/Down move between controls, Enter opens a dropdown, Up/Down
change it and Enter keeps it (the close key puts it back). Left/Right change a
dropdown without opening it. Enter in the note moves on. Any MAYDAY, from the
form or typed by hand, asks `Send a MAYDAY?` before it goes out.

**Beacon.** In the same form, *Action* → *Start beacon* (after a confirmation)
sends `MECP/0/B01` with position and time on the chosen channel, at once and
then every 5 minutes, every 15 after 6 hours and every 30 after 24 hours.
*Beacon drill (3 sends)* does the same at routine severity, marked D01, and
stops itself after three. While one runs, *Action* → *Stop* ends it and sends
a cancel (B03; a drill sends D03 B03). The beacon
stops when the device restarts.

MECP language packs © the MECP contributors, CC BY 4.0
(github.com/mecp-org/MECP); the protocol itself is CC0.

### Announce

Introduces this node to the mesh: a NODEINFO broadcast (with position, when
location sharing is on) and a telemetry packet, from one press. This replaces
the *Send NODEINFO Broadcast* and *Send Telemetry Now* rows that used to sit at
the bottom of the Config screen — they were always used together, so they are
one action now.

- Open from Live → Tools → Announce (**A**). It is the last cell on the grid
- It asks first: `Send NODEINFO and telemetry to the mesh now?` **Y** or Enter
  (or Yes) sends, **N** or Esc (or No) backs out and sends nothing
- After a Yes it reports back with a popup, `NODEINFO + telemetry queued.` Any
  key (or a tap) dismisses it
- Telemetry is sent whether or not periodic telemetry is enabled, matching what
  the old *Send Telemetry Now* row did
- **One announce per 30 seconds.** A press inside that window is refused and says
  how long is left — `Just announced. Try again in 12s.` Both packets are
  broadcasts, and holding the key should not be a way to flood the mesh
- The clock starts on the Yes, not on the transmission, and answering No does
  not start it. If the radio is not ready the packets stay queued and go out
  when it is, and pressing again in the meantime will not stack up more of them

![Live screen](screenshots/RiCa_screen_20260730_195834.png)

## Config screen

Config includes Web Config controls, export and import, the theme picker, and
reset actions. Announcing to the mesh has moved to Live → Tools → Announce.

- Open from the main screen (F on keyboard builds, C on the Cardputer, Config bottom-nav button on Heltec)
- **Config opens on a grid of sections**: Radio & Identity, Connections,
  Location, Channels & Security, Display, Chat, Sound & Alerts, Mesh Services,
  Device & Firmware, Data & Reset, and About. Every board has it. The grid is two
  columns, or three on a screen at least 600 px wide (the CrowPanel 5.0, and
  the T-Display P4 in landscape). Tap a section, or move to it with Up/Down
  and press Enter, to list its rows. **‹ Back** or the close key returns to the
  grid; the close key on the grid closes Config. A section with nothing in it
  on your board is left off
- **About** (last in the grid; not on the T-Lora Pager) shows the firmware
  version, who makes Camillia, and two QR codes, one for the Camillia website
  (camillia.sumat.org) and one for the maker's GitHub (github.com/oumike).
  Scroll it like Device Info; the close key closes it. Web config has the same
  page as its own **About** tab, after Remote (in the phone's More menu); the
  lite page lists the text and links without the codes
- **Every setting web config has is also on the device** (except on the
  Cardputer, whose web config has them all), in the section it belongs to: region, TX power, hop limit, device role, the custom modem
  (bandwidth, spreading factor, coding rate, frequency slot), RX boosted gain,
  node ID from key and node ID override under Radio & Identity; web config login, password and
  idle timeout, and the MQTT broker, port, credentials, root topic, encryption,
  map report, OK to MQTT and Ignore MQTT under Connections; position broadcast
  and GPS poll intervals, GPS standby and the fixed position under Location;
  rebroadcast mode, NodeInfo and telemetry intervals, neighborhood info,
  auto-favorite and the LOS and weather servers under Mesh Services; and time
  zone, NTP server, power saving, update check, auto-install and serial debug
  logging under Device & Firmware. A choice opens a picker and a text setting
  opens a text box. Region, Custom Modem, RX Boosted Gain, Node ID from Key and
  Node ID Override reboot to apply: the on/off ones ask first, and the Region
  picker's title says it reboots
- **Node ID Override** fixes this node's ID (e.g. `!1a2b3c4d`), overriding both
  the default and Node ID from Key; blank turns it off. It warns first, because
  every other node then sees a new node, existing DMs and favorites stay with
  the old ID, and two nodes with the same ID disrupt each other. Also in web
  config, and exported as `node_id_override`
- Navigate action rows with Up and Down input. The list wraps: going up from
  the first row lands on the last, and down from the last returns to the first
- Enter runs the selected action
- **On the touch-only Heltec, tapping a row runs it** — there is no Enter key to
  press, so the tap is the whole gesture. Dragging the list to scroll it does
  not count as a tap and never runs anything. On the other touch builds a tap
  moves the highlight and Enter still runs it
- Keyboard builds: I opens/focuses the info panel within Config
- Export, Import, Clear Messages/Nodes, and Factory Reset require a second Enter
  confirmation. With the clock set, Export opens a picker instead (replace
  `config.yaml` or write a dated backup), and with more than one backup on the
  card Import opens a picker and then asks, naming the file
- **Space filters the rows**. Press
  Space to arm the filter, then type to narrow the list; the header shows
  `[what you typed]` and how many rows match. Backspace edits the filter and
  disarms it once empty, Up/Down and Enter work normally on whatever is left,
  and closing Config clears the filter. The filter searches every section's
  rows at once, from the grid or from inside a section. Rows are matched on the label you can
  see, so typing part of a value works too — `on` finds every setting currently
  switched on. Keyboard builds only; the touch-only Heltec has no Space to press.

### Device role

**Role**, under Device in web config and asked once during onboarding, is how
this node tells the rest of the mesh it means to be treated. It travels in
NodeInfo, so other nodes and MQTT-fed maps see it, and it is exported as
`config: device: role:`.

Five roles are offered, using the same names and enum values as stock
Meshtastic:

- **CLIENT** (default) — an ordinary node. Sends its own traffic and relays
  everyone else's.
- **CLIENT_MUTE** — never relays other people's packets. For a node in a spot
  where relaying adds nothing but airtime, or where battery matters more than
  the mesh does.
- **TRACKER** — a node whose job is reporting where it is. It still relays like
  a CLIENT; what makes it a tracker is that its position is the point of it.
- **CLIENT_HIDDEN** — only speaks when spoken to. One difference from stock
  Meshtastic worth knowing: theirs still relays, restricted to known meshes,
  where here CLIENT_HIDDEN does not relay at all.
- **CLIENT_BASE** — a powered base station for your own nodes, such as a board
  in the attic or a window. See below. Onboarding and web config suggest it only
  on the Heltec V4 and R8, the CrowPanels, the P4 boards and the Mesh Deck; on
  any other board it is still accepted from an imported config, the customizer
  (`cfg set role CLIENT_BASE`) or remote admin.

The infrastructure roles — ROUTER, ROUTER_LATE and REPEATER — are deliberately
not offered. They change how the whole mesh routes traffic around a node, and
they are not something a handheld with a screen should claim to be. A config
imported with one of them is coerced to CLIENT rather than honoured.

#### What CLIENT_BASE does

CLIENT_BASE treats packets from or to the nodes it has **favorited** like a
ROUTER_LATE would, and everything else like a CLIENT:

- **Favorites always get relayed, once, last.** If another node is heard relaying
  a favorite's packet first, a CLIENT would stand down; a base moves its relay
  to the late window instead, after every ordinary relay has had its turn, so
  the packet still goes out from the base's better position.
- **A favorite heard directly goes first.** A packet the base hears straight
  from a favorite (no relay in between) is relayed in the early window, ahead
  of ordinary relays, rather than last.
- **Neighbour favorites are covered.** When the base would stand down from a
  broadcast but a favorite it hears directly might not have heard the relay it
  did, it moves its own relay to the late window instead of dropping it.
- **No hop spent between bases.** When the packet came through another
  router-type node (ROUTER, ROUTER_LATE or CLIENT_BASE) that this base has
  favorited, and the relay byte identifies that node unambiguously (nodes heard
  directly in the last two hours are checked first), the base
  relays it without using up a hop. A node's role is learnt from its NodeInfo
  and not saved, so for a while after a reboot the base spends the hop, which is
  the safe direction to be wrong in.
- **Favorites are a routing choice here.** Auto-favorite by distance is ignored
  while the role is CLIENT_BASE, so only nodes you favorite by hand get the
  treatment. Clearing non-favorites keeps them, as always.
- **It does not go asking for names.** A base hears many more nodes than a
  handheld; it no longer sends its NodeInfo to every unnamed node it hears.

Favorite your own handhelds on the base. A base wants mains or USB power and a
good antenna: with power saving on it naps between packets as any node does,
but a queued relay cuts the nap short so it leaves on time.

#### How relaying waits its turn

Every relaying role (CLIENT, TRACKER, CLIENT_BASE) waits before relaying, the way
stock Meshtastic does: a random number of slots, from a window that grows with
how strongly the packet was heard. A node that heard it faintly — likely further
from the sender, so its relay covers more new ground — tends to go first, and a
node that then hears that relay **stands down** rather than repeating it. Text
messages, and direct messages it cannot decrypt, take a second relay heard
before it stands down, unless the mesh is busy (channel above 10%, own
transmit above 4%, or more than ten direct neighbours). On
LongFast a relay waits between about 0.7 s and 12 s. Device Info counts both:
**Relayed** and **Stood down**.

#### What TRACKER does here

Upstream, TRACKER means two things: position packets are prioritised in the
node's own transmit queue, and — with `power.is_power_saving` on — the device
wakes, sends a position, and sleeps until the next one.

This firmware has neither mechanism. There is no priority transmit queue — a
packet is transmitted at the point it is built — and nothing puts the device to
sleep between position sends. (GPS Duty Cycle, under Position, parks the *GPS
receiver* between samples; it is not upstream's whole-device sleep and is not
tied to the role.) So setting TRACKER here **advertises the role and changes
nothing about power draw** — a tracker costs the same battery as a client. What
makes it behave like a tracker is the two settings under Position, which you set
yourself:

- **Share Location** must be on. A TRACKER with it off transmits no position at
  all, which is the whole of the role; Device Info shows the role as
  `TRACKER (not sharing location)` when that is the case.
- **GPS Broadcast Interval** decides how often the position actually goes out.
  It defaults to 1800 s, which is a client's interval, not a tracker's —
  Meshtastic suggests 60 s for a tracker. Nothing changes it for you: it is your
  airtime to spend, and a firmware that quietly shortened a broadcast interval
  on a shared channel would be a worse neighbour than one that asked.

### Location precision

**Share Location** decides whether this node puts its coordinates on the mesh at
all. **Location Precision**, the row underneath it, decides how exact those
coordinates are when it does.

Anything below Precise rounds the position to a grid before it is transmitted,
so the mesh learns roughly where you are without learning exactly where you are.
The choices run from ~50 m to ~23 km; the label is the width of the grid square,
and the transmitted point is the middle of it, so the error is never more than
half that in any direction. The device goes on using your real fix locally — the
compass, distances and the nodes list are unaffected.

Transmitted packets carry how many bits of the coordinate are real
(`Position.precision_bits`), which is the same mechanism stock Meshtastic uses,
so other clients can render an area instead of a false pinpoint.

Enter on the row opens a slider whose stops are the available precisions, so it
cannot land between two of them. The label above it names the current stop
("Precise", "Within ~350 m"). Move with the usual up/down input, Enter saves,
Backspace/Esc cancels; on touch builds drag the slider and press Save. Nothing
is applied until you save — a position broadcast that happens while the slider
is open still goes out at the precision you last committed.

The same setting is under Position in web config, and it defaults to Precise —
a firmware update never starts obfuscating a position on its own.

One difference from stock Meshtastic: theirs is a per-channel setting, so a node
can be exact on a private channel and coarse on a public one. Ours is one
device-wide value applied to every channel this node shares position on.

There is one exception, and it only ever makes the position coarser. On a
channel **anyone can decrypt** — no key at all, or one of the published default
keys every stock device ships with — the transmitted precision is capped at
about 700 m however this setting is set. An exact position on such a channel is
not shared with a group; it is broadcast to anyone in range with any radio, and
no key is protecting it. Meshtastic 2.8 applies the same ceiling and no setting
there can raise it either. Set a real key on the channel and your chosen
precision applies in full.

The same ceiling applies to the MQTT map report, whatever the channel key is,
because the map itself is public.

### Why sharing is still on by default

Meshtastic 2.8 changed its defaults so that a new or upgraded node shares no
position and broadcasts no telemetry until you turn them on. Camillia has not
followed, and that is a decision rather than an oversight.

The problem those defaults exist to solve is a node beaconing an exact position
on a channel anyone can decrypt. Camillia closes that at the point of
transmission instead: the position is capped at about 700 m on any such channel,
and on the public map report, however the precision is set. With the leak shut,
switching sharing off by default would cost you the feature without buying much
back.

So, concretely, against a stock 2.8 node: Camillia still shares position (at
~700 m on public channels, at your chosen precision on keyed ones), still sends
device telemetry — battery and channel utilisation, never location — and still
puts a coarsened location in its map report where 2.8 sends anonymous presence
only. Each of those is a switch you can turn off, under Position and Telemetry
in web config.

### How often your position goes out

**Position Broadcast Interval** sets the cadence, but a node that has not moved
sends less often than that on purpose. From 2.8 onward receivers discard a
repeat position that lands within about 90 m of the last one they have from you,
for up to five hours — the packet is transmitted, received, and thrown away. So
while your position stays inside that radius the interval stretches to six
hours, matching the floor upstream uses for a stationary node.

Moving out of that radius restores the normal interval immediately; the first
fix somewhere new is sent on the spot rather than waiting. Pressing **Announce**
always transmits regardless. If you have set an interval longer than six hours,
that is left alone — this only slows a stationary node down, never speeds one up.

### MQTT map reporting

**Map reporting**, under MQTT in Web Config, publishes a short self-description
to the broker every 15 minutes: long and short name, hardware model, firmware
version, region, modem preset, whether the primary channel still uses the
default key, how many nodes this one has heard in the last two hours, and a
position. That is what puts a node on an MQTT-fed map — it is a message to the
broker rather than mesh traffic, so it never goes out over LoRa and no other
node sees it.

- It needs the MQTT bridge switched on and connected. The report goes to
  `<root>/2/map/`, alongside the `<root>/2/e/` topics the bridge already uses.
- **Nothing is published without a position.** If Share Location is off, or
  there is no fix and no fixed position set, the report is skipped and the
  serial log says so — a map report with no coordinates has nothing to map.
- The position carries the same Location Precision as the one broadcast on the
  mesh, coarsened the same way, so map reporting can never be more revealing
  than what you already agreed to transmit.
- The 15-minute interval is fixed and not configurable. It matches the stock
  Meshtastic default, which public brokers expect as a floor.
- Everything else about the node — its telemetry, position and nodeinfo packets
  — reaches the broker through the ordinary uplink instead, which needs the
  channel's uplink flag on.

### Global channel

**Global** is an internet-only chat room shared by every Camillia node,
wherever it is. It sits at the top of the channel list and works like any other
channel -- compose, reply, tapbacks, Actions -- but it never uses LoRa. Its
messages travel over the internet on a connection of their own, encrypted with
a key built into Camillia, so only Camillia nodes can read them. Nothing heard
on Global is transmitted on the radio, and nothing from your mesh is sent to
Global. Your own MQTT settings, broker and channels are untouched; Global runs
alongside them. Global is on by default.

- **It needs internet.** Wi-Fi must be on and joined to a network; the MQTT
  Bridge setting does not matter. Without internet Global is read-only and a
  send is refused with *Offline: Global needs internet*.
- **People on Global** show in the node list like any other node, with the
  MQTT mark. Your node announces itself on Global when it connects and then at
  the nodeinfo interval.
- **Join messages.** When someone new to your node list is first heard on
  Global, the chat shows *<Long Name> has joined the chat.* The line is only
  shown on your device -- nothing is sent -- and it is neither unread nor a
  notification.
- **Direct messages** to someone you know only from Global go over the
  internet, end-to-end encrypted. Someone you can also hear on the radio is
  reached over LoRa. Licensed (ham) mode keeps Global chat but sends DMs over
  LoRa only.
- **History** is saved and restored across reboots like the other channels'.
- **Ignore MQTT Packets** does not apply to Global.
- Not available on the Cardputer ADV (`cardputer-cap`), which lacks the memory
  for it.

#### Muting, quieting and turning Global off

Open the Global channel and press **Actions**:

- **Mute** silences Global's alerts, sounds and unread glow. Messages still
  arrive. Press it again to unmute.
- **Join messages** (key **J**) turns the *has joined the chat* lines off or
  back on. They start on.
- **Location** shares your position on Global at the position interval, over
  the internet only and at reduced precision (anyone running Camillia can read
  Global). It starts off, and also needs **Share Location** on in Settings.
  Positions heard on Global show in the node list and map.
- **Disable** turns Global off: the channel leaves the list and the connection
  closes.

To turn Global back on (or off), use **Config > Channels & Security > Global
Channel** on the device, or the **Global channel** checkbox in the MQTT section
of Web Config, where its Mute, Location and Join messages options also live.
Saving those checkboxes in Web Config reboots the device. The web **Chat** tab
lists Global while it is on.

### Antenna (T-Display P4)

**Antenna: internal / external** picks which antenna the LoRa radio uses: the
board's on-board antenna (the default) or the external antenna socket. Switching
to external asks first — *transmitting with nothing in the socket can damage the
radio* — so attach the antenna, then press **Yes**; **No** changes nothing.
Switching back to internal never asks. The change is immediate, no reboot, and
it is remembered. Web Config has the same **Antenna** choice under LoRa Radio,
with the same warning. It is left out of config exports on purpose, so restoring
a backup can never select the socket on a unit without an antenna fitted.

### LoRa Module (Mesh Deck with a LoRa Pager)

On a Mesh Deck fitted with the Attaky **LoRa Pager** or **LoRa Pager 1W** in
place of the LoRa Junior, Camillia finds the Pager at boot and turns on what it
adds: the buzzer (alert sounds and the splash melody), the vibration motor (the
**Vibration** setting) and the microSD slot. The card is checked at boot, so
insert it before turning the device on. With a card in, files go to the card
instead of the internal storage (the internal files are hidden until the card
is removed), the node archive settings appear, Device Info shows the card, and
Web Config offers **Export Config to SD Card**. Without a Pager none of these
appear.

The card shares the radio's connection, so it has to let go of that connection
when it isn't in use. Some microSD cards don't, and with one inserted the radio
gets no replies: the chat shows **[radio] no reply: this microSD card blocks
the radio, remove it**. Use a different card; one that works in another device
can still fail here.

**LoRa Module: Pager / Pager 1W** says which Pager is fitted; the device cannot
tell them apart. The 1W adds an external amplifier, so every TX power on the
device and in Web Config is shown as the power leaving the antenna socket: the
radio setting plus about 8 dB. Choosing Pager 1W makes the same setting read 8
dBm higher; it does not change what the radio is told. Web Config has the same
**LoRa Module** choice under LoRa Radio. Config exports carry it as
`pagerModule`, and their `txPower` stays the radio's own setting so a backup
moves between boards unchanged.

**High Power: On / Off** appears with Pager 1W. On (the default) allows the
full 30 dBm. Off holds the 1W to the standard Pager's 22 dBm, for longer battery
life and less heat: the TX power list stops at 22 dBm, and a higher setting is
lowered to 22 dBm. Web Config has the same **High Power** choice under LoRa
Module, and config exports carry it as `pagerHighPower: true|false`.

### Language

**Language: <name>** picks the language of the on-device interface: English
(the default), Español, Français, Română, Italiano, Deutsch, Português (Brasil),
Polski, Nederlands, Čeština, Svenska, Norsk bokmål, Dansk, Suomi, Magyar,
Slovenčina, Hrvatski, Slovenščina, Türkçe, Lietuvių, Latviešu or Eesti. The
ESP32 Cardputer (`cardputer-cap`) is English-only; the CardputerZero has every
language. Activating it opens a
dropdown of the languages, each written in its own language, with Cancel and
Save. On a keyboard build, Up/Down (or the wheel/trackball) changes the choice,
Enter saves and Backspace/Esc cancels.

**Saving a different language reboots the device**, like Theme and Orientation:
the status line says `<language> - rebooting...` and the device comes back in it.
Saving the language already in use just closes the dropdown. Anything not yet
translated shows in English. Web Config's **Display** section has the same
**Language** setting (the web page itself stays in English), and an exported
config carries it as `language:` under `display:`.

**Accent suggestions.** With a language other than English selected, typing a
letter that has accented forms in that language, such as `e` in French or `s` in
Romanian, pops a small row of them above the field: the plain letter first,
then the variants. Tap one to swap the letter you just typed for it. On a
keyboard, **Tab**, the wheel/trackball or the arrow keys step through the row
and swap the letter in place as they go. Enter keeps the choice, and any other
key simply carries on typing. Spanish also offers `¿` after `?` and `¡` after
`!`. Suggestions appear in the message composer and the node name fields.

### Battery display

**Battery Display** on the Config screen (and under Display in web config)
switches the battery indicator between the two ways of reading the same cell:

- **Percent** (default) — `87%`, a state of charge derived from voltage through
  a Li-ion discharge curve.
- **Voltage** — `3.94V`, the number that curve is derived from.

Voltage is worth switching to if you have calibrated the unit under Battery
Calibration, or if you run a cell the standard curve does not describe. On the
flat middle of a Li-ion curve a tenth of a volt swings the percentage by tens of
points, so the raw reading is the steadier number to judge by there.

The setting applies to the chat header and the web `BAT` chip. It changes
nothing else:

- The colored dot beside the reading still tracks **charge**, not volts, in both
  modes — a voltage next to a green/amber/red dot is the point of the mode.
- Device Info and the Battery Calibration modal keep showing **both** numbers;
  that is what those screens are for.
- What this node **transmits** is unchanged. Telemetry carries battery level and
  voltage as it always did, so other nodes see no difference.

It applies immediately with no reboot, and travels with config export/import as
`display: battDisplay:` (`PERCENT` or `VOLTAGE`).

### Clock format

**Clock Format** on the Config screen (directly under Time and Date, and in web
config in the same **Time and Date** block) chooses how a time is written:

- **24-hour** (default) — `14:32`.
- **12-hour** — `2:32 PM`. The hour is not zero-padded, the way a clock is
  normally written; midnight reads `12:05 AM` and noon `12:00 PM`.

It applies everywhere the device shows a time to a person: the chat header
clock, message timestamps in both classic and bubble styles, the live feed, the
sleep and lock screens, the Device Info "Newest/Oldest heard" lines, and the
detail panel for an archived node.

Machine-readable output deliberately stays 24-hour, because it is read by tools
rather than people: exported config and message CSV timestamps, discovery JSON,
and export filenames.

Two things it does not change:

- **Setting the clock by hand** — the Hour field on the Time and Date modal, and
  the web form's `Time (24h)` box, stay 24-hour entry in both modes.
- **Messages already received.** A message's timestamp is part of the line as
  it was stored, written in whatever format was in force when it arrived, and
  the bubble styles read that same prefix so classic and bubbles agree. A
  transcript spanning a change therefore carries both formats; everything
  arriving after the change uses the new one.

It applies immediately with no reboot, and travels with config export/import as
`display: clockFormat:` (`H24` or `H12`).

### Theme

T-Deck Pro is the exception to this section: its e-paper UI always uses the
black-on-white Camillia Paper palette, so it does not show the Theme action or
the Web Config theme picker.

The **Theme** action opens a picker rather than cycling. Each theme/mode preset
gets a row with its name and a three-swatch preview — background, panel, and
accent color — so you can see what you're choosing. Navigate with the usual
up/down input and press Enter (or tap) to apply. Backspace/Esc (or tapping
outside) cancels. Web Config shows the same themes as a grid of swatch cards,
and previews the selected one live before you save.

**Choosing a theme reboots the device**, the same way Orientation and Chat Style
do — the status line says `Theme: <name> - rebooting...` and the device comes
back a few seconds later wearing it. Every screen is built from the palette, so
coming up in it is what guarantees the whole interface matches rather than most
of it. Re-choosing the theme already in use just closes the picker. Saving a
theme from Web Config reboots for the same reason, as every Web Config save
does.

**Scrolling wraps.** Moving up from the first theme lands on the last, and down
from the last returns to the first — with nearly thirty themes in the list, the
bottom of it is otherwise a long way from the top.

**Space filters the rows**, the same way it does on the CFG screen.
Press Space to arm the filter, then type to narrow the list to themes whose names
contain what you typed, case-insensitively — `dark` for every dark variant, `sun`
for `Sunset Ridge`. The line under the title shows `[what you typed]` and how many
themes match, with the brackets appearing as soon as the filter is armed even
before you type anything.

Arming matters because **j/k keep navigating until you press Space**. Once armed
they are letters instead — which the filter needs, since every dark theme's name
ends in `Dark`. The wheel, trackball, D-pad and arrow keys navigate either way.

Backspace edits the filter, an empty filter disarms, and the next Backspace
closes the picker as usual. The selected theme stays selected as long as it still
matches, so narrowing the list doesn't move your choice out from under you.

Web Config's theme grid has a matching **Filter themes** box above it, with a
count of how many cards are showing. Pressing Enter there with a single match
selects it.

#### Building your own theme

Web Config's theme grid ends with a **+New** card. It opens a builder where you
give the theme a name, pick its four colors, and choose Light or Dark.

Four colors is the whole theme: **Background**, **Panel**, **Panel Alt** and
**Accent**. Everything else the interface uses — dividers, selection highlights,
the unread tab tint — is derived from those four, the same way the built-in
themes are, so a custom theme behaves like a real one rather than four flat
colors.

**Light/Dark is not decoration.** It selects the text, dim-text and on-accent
colors — body copy, labels, the typing caret — which are fixed per mode. Pick the
one your background actually is, or your theme will be unreadable.

- Each color has a swatch picker and a text box; you can type a hex code like
  `#1a2230` into the box instead of using the picker.
- The builder shows a small mock of the channel screen — header, channel tabs,
  messages, a selected row, the action buttons and the bottom bar — painted in
  your colors. It updates as you change any color or the Light/Dark mode.
- **Save Theme** stores it and adds it to the grid immediately. It also appears
  in the on-device Theme picker, where it can be selected like any built-in.
- There are **4 slots**. The +New card disappears when they are full.
- Saved themes get two small buttons in the corner of their card: **✎** reopens
  the builder to modify the theme, and a red **-** deletes it (with a
  confirmation). Editing writes back to the same slot, and if you are wearing
  that theme the device repaints as soon as you save.

#### Moving themes between devices

Custom themes are written into the SD config backup (`/camillia/config.yaml`) as
`themeCustom<n>` lines, so they ride along with a config export and come back on
a restore, into the same slots they came from.

Each line's value is a share code — a short hex string like
`0101FFF2F6FFFAFFFFEAEED51C390C53756E736574` carrying the name, the four colors
and the mode. To move one theme rather than a whole config, copy that value out
of the file, paste it into the builder's **Import code** field, and click
**Load**. It fills the form rather than saving straight away, so you can rename
or adjust the theme before committing a slot; **Save Theme** keeps it.

Codes carry a checksum, so one mangled in transit is rejected rather than loaded
as the wrong colors. Spaces, dashes and lowercase are tolerated, since a code
copied out of a text file usually picks some up.

### Information panel

Firmware version, node id and identity, the radio's current settings, how many
packets this node has relayed, the newest and oldest nodes heard — and a
**storage** line saying whether the SD card is actually there.

On a board with a card slot that line reads `SD: SDHC 29.7 GB @4000 kHz` when a
card is mounted. The clock rate is the one the card answered at: a card that
mounts only at 400 kHz is working but marginal, which is worth knowing before it
starts failing writes. With no card it reads `SD: no card`, followed by a second
line saying what the probe did — `SD: all rates tried, retry 12s, 5 fails`.

"All rates tried" means the card did not answer at 4 MHz, 1 MHz or 400 kHz,
which points at an empty slot or a dead card. "One rate tried" is the damped
retry — after the first full sweep fails, later attempts try a single rate each
time rather than stalling the device for three seconds — so it does not by
itself mean the card is bad. The retry countdown is the backoff, which stretches
from 2 seconds to a minute as failures accumulate; **Export** or **Import** in
Config clears it and forces a full re-probe, which is what to press after
inserting a card.

Boards with no slot keep the same files in internal flash and show that instead:
`Storage: internal flash 1.5 MB`.

The device info panel is scrollable with the keyboard on every keyboard build:

- **T-Lora Pager** — I focuses the info panel (Wheel Click also swaps between the
  action and info panels), Wheel Up/Down scrolls it, Backspace returns to the
  action list without closing Config
- **T-Deck** — I opens the info popup, J/K (or the trackball) scroll it, and I or
  Backspace closes it
- **Cardputer** — I opens the info popup, Up/Down (or semicolon/period) scroll it,
  and I or Esc closes it
- **Heltec** — touch-only; the popup has a **Close** button beside its title.
  (Any key still dismisses it, which is what a keyboard driven over VNC sends)

### Lock screen

These builds can show a lock screen before putting the panel fully
to sleep: `tdeck`, `tlora-pager-tft`, `heltec-v4`, `mesh-deck`, `m9`,
`wio-tracker-l2`, `heltec-r8`, `crowpanel-35`, `crowpanel-50`, `tanmatsu`,
`p4-amoled-sx1262` and `p4-amoled-lr2021`. The two that cannot are `cardputer-cap` and `tdeck-pro`, for different reasons given
under [Locking and unlocking, build by build](#locking-and-unlocking-build-by-build). It uses a black background with the time and channel in
blue, node names in green, and message text in white. The current date, battery
reading and newest unread message previews remain visible while it is active.

The top band carries **GPS and Wi-Fi icons** beside the battery, reading the
same way they do on the chat screen: GPS green with a fix and showing its
satellite count, red without one; Wi-Fi green when connected, struck through
when it is not, and an upload arrow while the device is serving its own access
point. They update as the state changes rather than on the clock's minute tick,
so a device picking up a fix or coming up as an AP shows it immediately. On the
T-Deck Pro they are black like everything else on that panel, and they change
with the minute — each repaint there is a full e-paper refresh.

The lock screen always shows them, unlike the home dashboard: it covers the
whole panel, so there is no bar underneath still reporting the same thing.

**The band under the header is a carousel too, and it turns itself.** It carries
the same faces the home dashboard's does, with one more in front of them:

| Page | What it shows |
| --- | --- |
| Messages | The newest unread previews — what this band has always shown. Skipped when nothing is unread |
| `CHANNEL UTIL` / `SNR / RSSI` | The two radio-health charts |
| `RECENTLY HEARD` / `LONGEST SILENT` | The node lists, paired on a wide panel and a page each on a narrow one |

It moves on **every 30 seconds** with no input, forward only, and wraps — so a
lock screen left up cycles through everything it knows in about two minutes. It
draws **no `<` and `>` arrows**, unlike the dashboard's, because there is no
gesture for them to mark: every press on this screen dismisses it, so the band
turns on the clock or not at all.

**The messages page is only there when there is something on it.** With nothing
unread it is skipped entirely: the band opens on the charts and turns between
the faces that have something to show, rather than spending thirty seconds on a
blank rectangle. A message arriving while the screen is locked brings the page
back into the rotation at the next turn.

When there *is* something unread, that is the page it opens on — it is what this
band has always been, and what someone glancing at a locked device is most
likely to be looking for. The lock screen is arrived at rather than returned to,
so unlike the dashboard it does not resume wherever the timer had got to last
time.

The message previews keep the exact layout and the full line budget they had
before — the band is measured to the bottom edge so the last row still fits.
Very short panels skip the carousel altogether and keep the plain message list.

The T-Deck Pro has no carousel here. Its sleep screen is a static e-paper image
held without power, so a band that redrew itself every 30 seconds would be
spending battery on refreshes nobody asked for.

#### Locking: what puts it up

Locking is the middle of three display states, and a separate setting governs
each step into the next:

| From | What moves it on | To |
| --- | --- | --- |
| UI | **Screen Timeout**, or the board's screen-off gesture | Lock screen |
| Lock screen | **Lock Screen Off**, the dwell | Dark panel |
| Either | the board's unlock gesture | UI |

**Screen Timeout** is unchanged and still means what it always did — how long
the UI stays up with no input. With the lock screen enabled, what it arrives at
is the lock screen rather than a dark panel. **Lock Screen Off** then decides how
long that lit screen lasts before the panel goes out for real; on **Stay on** it
never ends on its own.

Each board's existing screen-off gesture does the same thing immediately: a tap
of the screen button, a held trackball click on the T-Deck, a held d-pad centre
on the M9. Each build's own gestures are listed under
[Locking and unlocking, build by build](#locking-and-unlocking-build-by-build).

**Nothing else raises the lock screen, and nothing but input takes it down.** A
message arriving while the device is locked never lights the panel — it only
changes what the carousel has to show the next time you look — and no timer,
packet or alert unlocks anything.

#### While it is up

- **Every input that is not that board's unlock gesture is swallowed.** Keys,
  taps, the trackball, the touch panel and the UI's action button all stop at
  the overlay rather than reaching the screen underneath, so a press in a pocket
  cannot send a message or open a surface you did not ask for.
- **Nothing is marked read.** Traffic arriving on the channel the UI happens to
  have selected underneath, or in an open DM, stays unread and still raises its
  mark — a conversation nobody can see is not one anybody is reading. Unlocking
  is what clears the mark for whatever is in front of you again.
- **The device will not light-sleep.** The panel is lit and the clock has to go
  on ticking, so the CPU stays out of the naps it would take with the screen
  dark. That cost is the whole reason **Lock Screen Off** exists, and why its
  default is five minutes rather than **Stay on**.
- **The keyboard backlight stays off** on the boards that have one — nothing on
  this screen takes typing — and comes back with the UI.
- **The keyboard-backlight unread blink waits for the panel to go out.** On
  `tdeck` and `tlora-pager-tft` a lit lock screen postpones it, and it starts
  when the dwell ends. `mesh-deck`'s RGB LEDs are unaffected and go on blinking
  for unread throughout. See [Light timeout](#light-timeout).
- **The panel runs at the lock screen's own brightness level**, not the UI's,
  and not whatever fraction the pre-sleep dim had reached on the way in — see
  [Lock screen brightness](#lock-screen-brightness).
- **Unlocking restarts the screen timeout** from zero, so the UI you come back
  to gets its full idle time instead of dropping straight onto the lock screen
  again.

#### The wake button: tap to glance, hold to unlock

**Every build with a dedicated screen button splits the two by press length.**
That is `wio-tracker-l2`'s top Wake button, `heltec-v4`'s side button on the
expansion, and the BOOT button on `tlora-pager-tft`, `cardputer-cap`,
`tdeck-pro`, `mesh-deck` and `m9` — every build where BOOT is not already the
UI's action button. The two without one are `tdeck`, which uses its trackball
click instead, and `heltec-r8`, which has only its touch panel.

| Press | Dark panel | Lock screen | UI in front of you |
| --- | --- | --- | --- |
| **Tap** | Brings the lock screen up | Nothing | Puts the device away |
| **Hold** (2 s) | Unlocks, straight to the UI | Unlocks | Nothing |

One rule in every state, so the gesture does not change with a state a dark
panel gives you no way to read. **A tap can never reach the UI** — the most a
press in a pocket can cost you is a lit lock screen that times itself back out.
The asymmetry is the point: putting the device away is cheap to undo and gets
the quick gesture, while waking it is what a pocket does by accident, and a
button held for two seconds is the one input a pocket does not produce.

With **Lock Screen** turned off, the same pair applies to the panel directly: a
tap puts it out, a hold brings it back, and a tap on a dark panel does nothing.

**`m9`'s d-pad centre follows the same rule**, because its controller reports a
tap and a hold as two different keys — so a tap raises the lock screen and only a
two-second hold reaches the UI. That matters on this build more than most: a
centre hold is also what puts the device away, and without the split the lightest
press of the same key undid it.

Everywhere else a build's existing wake input is unchanged, and still goes
straight through to the UI in one press: a tap on the panel on `heltec-v4` and
`heltec-r8`, a trackball click on `tdeck`, a wheel click or any key on
`tlora-pager-tft`. The section below gives each build in full.

#### Locking and unlocking, build by build

Every build target is listed, the two without a lock screen included. **Away** is
what puts the device away on demand; **Screen Timeout** does the same thing on
its own everywhere. **Unlock** is the complete list for that build — anything
not named under it is swallowed while the device is locked, reaching neither the
UI underneath nor the lock screen itself.

**`tdeck` — LilyGo T-Deck**

- Lock screen: **yes**.
- Away: hold the **trackball click** for 2 seconds.
- Unlock: a **trackball click**.
- Ignored: rolling the trackball, every keyboard key, and the touch panel.
- This build has no screen button, so it has no tap/hold split: the click is one
  press in both directions, and the hold on the same click is what locks.
- Its keyboard backlight's unread blink waits for the dwell to end and the panel
  to go genuinely out.

**`tdeck-pro` — LilyGo T-Deck Pro**

- Lock screen: **no**. The e-paper sleep screen *is* the sleeping state here —
  the panel holds that image at zero power, so there is nothing to time out of,
  no dwell to set and no carousel to turn.
- Away: tap **BOOT**, or hold **Space** for 2 seconds.
- Unlock: hold **BOOT** or **Space** for 2 seconds. A tap on a sleeping panel
  does nothing.
- Ignored: every other key, and the touch panel.
- Space locks only outside text entry: while typing it is an ordinary space.
  Elsewhere a Space press acts when it is released, so it can tell a tap from a
  hold; a tap still does what Space did (a new message on the chat screen). With
  power saving on, a hold that starts on a sleeping panel can take up to 1.5 s
  longer to be noticed.
- Lock Screen and Lock Screen Off are absent from Config and web config, and
  Brightness is a single slider.

**`tlora-pager-tft` — LilyGo T-Lora Pager TFT**

- Lock screen: **yes**.
- Away: tap **BOOT**.
- Unlock: hold **BOOT** 2 seconds, the **wheel click**, or **any key** on the
  keyboard.
- Ignored: rolling the wheel. It has no touch panel.
- Its keyboard backlight's unread blink waits for the dwell to end, as on the
  T-Deck.

**`cardputer-cap` — M5Stack Cardputer-Adv + Cap LoRa-1262**

- Lock screen: **no** — the 240x135 panel and this build's first-boot heap
  budget cannot carry the overlay, so the panel sleeps directly.
- Away: tap the **G0** button (BOOT).
- Unlock: hold **G0** for 2 seconds, or press **any key**.
- Lock Screen, Lock Screen Off and the lock-screen brightness slider are all
  absent from Config and web config.

**`heltec-v4` — Heltec WiFi LoRa 32 V4 + TFT expansion**

- Lock screen: **yes**.
- Away: tap the expansion's **side button**.
- Unlock: hold the side button 2 seconds, **tap the panel** anywhere, or press
  any key on a paired Bluetooth keyboard.
- Ignored while locked: the **USER button on GPIO0**. On the touch-first builds
  that button is the UI's action button — the Enter key's stand-in — not a
  screen key, so it cannot put the device away and is swallowed by the lock
  screen. From a fully dark panel it does wake the UI, since by then there is no
  glance surface left to protect.
- A tap on the panel has no tap/hold split of its own: from the lock screen it
  unlocks, and from a dark panel it goes straight to the UI.

**`mesh-deck` — Attaky Mesh Deck**

- Lock screen: **yes**.
- Away: tap the **R** shoulder button, or tap **BOOT**.
- Unlock: hold either for 2 seconds.
- Ignored: every keyboard key, and the touch panel.
- The hardware **Power** button is deliberately not bound: a hold there cuts
  power below firmware at roughly the same two seconds that would unlock, so it
  could only ever end as a shutdown.
- Its three RGB LEDs go on blinking for unread while the lock screen is lit —
  unlike the keyboard-backlight builds, they do not wait for the panel to go
  out.

**`m9` — Elecrow ThinkNode M9**

- Lock screen: **yes**.
- Away: hold the **d-pad centre**, or tap **BOOT**.
- Unlock: hold the **d-pad centre** 2 seconds, or hold **BOOT** 2 seconds.
- A centre **tap** raises the lock screen and never reaches the UI. The
  controller reports a tap and a hold as two different keys, which is what lets
  this build have the split without the firmware timing a keypress.
- Ignored: every other key. It has no touch panel.

**`wio-tracker-l2` — Seeed Wio Tracker L2**

- Lock screen: **yes**.
- Away: tap the top **Wake** button.
- Unlock: hold the **Wake** button for 2 seconds.
- Ignored: the touch panel, which is not a wake gesture on this build at all —
  neither from the lock screen nor from a dark one — and the USER button on
  GPIO0, which is the UI's action button here as on the Heltecs. That button
  still wakes a fully dark panel straight to the UI.

**`heltec-r8` — Heltec WiFi LoRa 32 V4-R8 + Expansion Kit V2**

- Lock screen: **yes**.
- Away: **Screen Timeout only.** The Expansion Kit V2 carries no side button and
  the V4's GPIO35 does not exist on the R8 mainboard, so this is the one build
  with no on-demand way to put the device away.
- Unlock: **tap the panel**, or press any key on a paired Bluetooth keyboard.
  Touch is this build's only hardware wake gesture, and it unlocks in one tap —
  from a dark panel it goes straight to the UI.
- Ignored while locked: the USER button on GPIO0 — the UI's action button here
  too. It still wakes a fully dark panel to the UI.

**`crowpanel-35`, `crowpanel-50` — Elecrow CrowPanel 3.5" and 5"**

- Lock screen: **yes**.
- Away: **Screen Timeout only** — neither board has a screen button.
- Unlock: **double-tap the panel**: the first tap wakes it, the second unlocks.
  A paired Bluetooth keyboard's keys also unlock.

**`tanmatsu` — Nicolai Electronics Tanmatsu**

- Lock screen: **yes**.
- Away: tap the **volume-down** button, the Tanmatsu's screen button.
- Unlock: hold **volume-down** for 2 seconds.
- Ignored: every keyboard key. The keyboard is read through the coprocessor, so
  it cannot wake the board either.

**A browser VNC session counts as someone looking at the screen.** While one is
connected the lock screen is dismissed and kept down, the panel and its timers
stay awake, and keys typed into VNC are exempt from the per-build restrictions
above — a remote viewer pressed them deliberately. That holds on every build
with a lock screen, since the only one without a VNC host is `cardputer-cap`,
which has no lock screen either. See [Browser VNC](#browser-vnc).

#### The first three seconds

The lock screen ignores input for **three seconds** after it appears. The press
that raised it is usually still being released, and without that window the same
press would read as the input dismissing it. The guard does not latch: a button
held through it unlocks the moment it expires rather than needing a second
press. The same three seconds cover a panel on its way out, which is why a press
landing just after the screen goes dark does not bring it straight back.

#### Lock screen brightness

The lock screen has its own backlight level, separate from the one the UI runs
at. A glance surface is read from across a room for two seconds at a time and
does not need the level you chose for reading messages — and on a lit LCD that
difference is most of what the lock screen costs in battery.

- The default is **10%**, the dimmest step there is.
- On-device: **Config → Brightness** opens two sliders, the screen level and the
  lock-screen level, both previewing live. [Brightness](#brightness) covers how
  each board moves between the two rows.
- Web config: **Lock Screen Brightness**, beside Brightness under **Display**.
- `cardputer-cap` and `tdeck-pro` have no lock screen and show one slider only.
  The other firmware builds show both.

The level is applied on the way in and again on the way out, so the lock screen
never inherits the pre-sleep dim and the UI never comes back at the glance
level.

#### The settings

- **Lock Screen** enables or disables the intermediate screen. Disabled keeps
  the previous direct-to-sleep behavior exactly: the timeout and the screen-off
  gesture both put the panel straight out, and no overlay is ever built.
- **Lock Screen Off** starts at **30 sec**, then 1 and 2 min, then 5 to 60
  minutes in five-minute steps, plus **Stay on**. The default is 5 minutes.
- All three — Lock Screen, Lock Screen Off and the lock-screen brightness — are
  available in on-device Config and in web config under **Display**.
- **Turning Lock Screen off while it is up takes it down immediately**, rather
  than at the next timeout: off means off now. That is only reachable from web
  config, since the device's own Config screen is behind the lock screen.
- All three travel with an exported config, under `display:` as `lockScreen`,
  `lockScreenOffSecs` and `lockScreenBrightness` — see
  [Backing up settings](#backing-up-settings).
- `cardputer-cap` keeps direct screen sleep and does not show these settings:
  its 240x135 panel and first-boot heap budget cannot carry the overlay.
- `tdeck-pro` keeps its existing black-on-white e-paper sleep screen. E-paper
  holds that image without a lit backlight, so it does not use the dwell timer
  and does not rotate its band.

### Scan SD Card for Malware (ThinkNode M9)

**Config &rarr; Scan SD Card for Malware**, directly under Factory Reset, and
**web config &rarr; Utilities &rarr; Diagnostics**. Nothing runs on its own — the
scan happens when you ask for it.

It walks the card looking for the files a Windows storage worm leaves behind:

| What it matches | Why |
| --- | --- |
| `autorun.inf` | Hijacks what opening the card does in Explorer |
| `.exe` `.pif` `.com` `.scr` `.bat` `.cmd` `.cpl` `.msi` `.vbs` `.vbe` `.js` `.jse` `.wsf` `.wsh` `.hta` | Windows programs and scripts |
| `.lnk` | Windows shortcuts — these masquerade as folders |
| Any file at all opening with an `MZ` header | A Windows program wearing a harmless-looking name, caught by its header rather than its extension |

Camillia's own `/camillia` folder is skipped — every file in it was written by
this firmware. The walk is bounded (4 folders deep, 4000 files) so a card full of
map tiles cannot turn this into a several-minute wait.

**A progress dialog stays up for the duration**, because the scan opens and reads
every file and that is not quick. It counts the card first — a fast pass that
only reads folder listings — so the bar has a real total to fill against rather
than just spinning. While it runs you get the file count, the percentage, the
folder currently being walked, and a running tally of matches. The same dialog
appears for the delete.

**Back cancels it** and drops you straight back on the Config screen with no
dialog — a result for a question you just withdrew is not worth reading, and
"nothing found" would be actively misleading, since a cancelled scan stopped
looking rather than finished looking. Cancelling a *delete* reports what it got
through, because stopping does not put back what has already gone.

**None of it can run on the radio.** An ESP32 cannot execute a Windows binary,
which is exactly what makes the device a useful place to look at a card that is
not safe to open anywhere else. The risk is the next PC the card goes into.

**If it finds something, it asks before deleting anything.** On the device that
is a Yes/No dialog naming the files; in web config it is a browser confirmation.
The dialog's message scrolls — **the d-pad, the arrow keys and J/K move it** —
so a long list never pushes the Yes and No buttons off the panel.
Answering yes re-walks the card and deletes only what it still recognises — the
delete is handed no list, so there is no path by which it can be pointed at map
tiles, chat history or a backup. Folders are never removed.

**It cannot promise the card is clean afterwards.** It reads names and file
headers, not contents. Formatting is the only answer that can — which is why the
dialog offers it as a third button.

#### Format

**Format** on the scan's dialog rewrites the card's filesystem from scratch. It
asks a second time first, in plainer words, because the first dialog was about a
handful of matched files and this is about everything:

> This erases EVERYTHING on it — chat and DM history, the node database, map
> tiles and your saved configuration — not just the files the scan matched.

That is a real format, not a sweep that deletes files, so nothing survives it and
a damaged filesystem is repaired along the way. The card is unmounted, rewritten,
remounted, and `/camillia` recreated.

**Afterwards it offers to write your configuration back** as
`/camillia/config.yaml`. Offered rather than done: a config export is your copy
of your own settings, and where it lives is your decision rather than a side
effect of cleaning a card. Everything else that was on the card — transcripts,
the node database, map tiles — was on the old filesystem and is gone.

This exists because of Elecrow's September 2026 advisory for the ThinkNode M9,
whose bundled cards were contaminated during factory map-data flashing — a hidden
`autorun.inf` at the card root launching a dropper when the card is opened in
Explorer. That is why the feature is on the M9 and nowhere else, though nothing
in the check is M9-specific.

If you would rather use a tool built for the job,
[wadamesh](https://github.com/ALLFATHER-BV/wadamesh) ships **SD Scan**, which is
where this approach came from.

### Remote administration

**Camillia can administer another Meshtastic node** — read its configuration,
change settings, reboot it — from a terminal opened on that node. It is a client
only: it administers others and does not serve the other half, so nothing here
lets anyone administer *your* device.

#### Before anything works

The remote must carry **this node's public key** in its `security.admin_key`.
Web config shows that key as a chip at the top of the page — click it to copy.
Without that, every command comes back `not authorized`, which is the system
working correctly.

#### The gate

A node has to be an **admin peer** before a terminal can be opened on it, and
peers are not added by hand — **favourite nodes are probed once per boot**, and
the ones that accept us turn up in **web config → Utilities → Remote Admin** on
their own.

Favourites rather than everything heard: that is a short, deliberate list, where
probing the whole node table would put an admin packet in front of every stranger
on the mesh once per reboot. Only favourites carrying our public key are asked at
all — PKI is the only path the remote accepts, so a node without a key can never
be administered from here whatever its own settings say. The sweep is sequential
and spaced, starts well after boot, and stands aside entirely while a terminal is
open.

The list shows each peer by name, a state badge — green **(C)** confirmed, the
remote answered and accepts us; yellow **(U)** unconfirmed, listed but not yet
proved — and when it last answered. A peer that has never answered, or that
answered while the device clock was unset, reads **never**. **Verify** asks again without leaving the page — the probe is a radio
round trip of up to 30 seconds, so the button reports that it asked and the badge
changes on the next reload. A node the remote has actually refused is dropped
from the list rather than shown greyed: this list answers "what can I
administer", and a row that can only ever say no is not part of that answer.

| State | Meaning | Terminal |
| --- | --- | --- |
| Not listed | — | hidden |
| `pending` | added, never proved | hidden |
| `confirmed` | a probe came back with a session key | **available** |
| `denied` | the remote refused us | hidden |

**Verify** runs the probe. It is a real authorization test rather than a guess:
an unauthorized sender gets a refusal where an authorized one gets an answer. A
refusal on any later command demotes the peer and closes the terminal; a
*timeout* never does, because out of range and "not authorized" are different
things. Confirmed peers are re-proved after a reboot — the remote may have been
reconfigured while this device was off.

#### The terminal

On the device it is the **(A)dmin** row in a node's actions menu, and in the
CardputerZero's desktop app **Remote Admin…** in a node's menu on the Nodes
view. In web config there are two ways in: the **Terminal** button beside the
peer in Utilities, and an **Admin** button on the node's card in the Nodes tab.

All of them appear for any **listed** peer the remote has not refused —
unconfirmed included. An unconfirmed peer is one nobody has asked yet, and after
a reboot that is every peer, so waiting for the sweep before the terminal
reappeared made it look broken for the first minute of every boot. Trying costs
one refused packet to a node already on your list; if the remote says no, the
session closes and the peer is recorded as refused.

They are **not** offered on unlisted nodes, and are never rendered disabled: a
greyed "Admin" on a stranger's node is an invitation to try, and trying there
means an unauthorized admin packet across the mesh.

Typing `help` in the browser or the desktop app opens the command table in a
panel beside the terminal, so it is readable while commands are being typed.
The browser and the device (or the desktop app) drive the same session, so
opening the browser on a node already open there continues that conversation
rather than starting a rival one.

Type `help` for the command table. Reads (`info`, `owner`, `config lora`,
`channel 0`) are safe; writes announce what they are doing:

```
!a1b2c3d4 [rf] > set lora hop_limit 5
· fetching lora config
· splicing hop_limit = 5
· sent id 3f2a91c4 via rf
✓ ack (rf)
```

**That read is not decoration.** Writing one setting replaces the remote's whole
configuration block, so every write reads the block first and changes one field
inside the bytes that came back — anything the remote carries that this firmware
has never heard of survives untouched. A read that fails never becomes a write.

**Destructive commands** — `reboot`, `shutdown`, `reset` — need the word
`confirm` on the next line *and* a fresh session key, and are never retried
automatically.

#### Transports

`transport rf`, `transport mqtt`, or `auto` (the default), which prefers the
radio when the node was heard on it recently and falls back to the broker. MQTT
rides Meshtastic's `PKI` pseudo-channel and needs the remote to have downlink
enabled on some channel. Replies are accepted from either transport regardless
of how the request went out.

### Notification sound

**Notification Sound** opens a picker (same navigation as Chat Style) with
Default, Chirpy, Bass, and Off. Moving the selection **plays that tone as a
preview**, so you can hear each one before committing. Enter applies the
highlighted tone; Backspace/Esc cancels and restores whatever was set before you
opened the picker, so previewing never changes your setting by accident. On
touch builds, tapping a row previews it, and **Apply** commits — tapping the
highlighted row a second time still works too. **Cancel** restores what you
opened the picker with, and so does a tap outside it.

Notification Sound and Splash Melody now sit directly under My Message Color,
with the other presentation settings.

**The three tones differ by board, because the hardware does.** The T-Deck,
Pager and Cardputer play them through a speaker or codec, and the CardputerZero
through the system's sound at the system volume. The Heltec and M9
have a passive piezo buzzer instead, which has one resonant peak around
2-4 kHz and drops off sharply below it — so their patterns sit higher, and
their Bass is the lowest register the part still projects, set apart by being
slower and longer rather than genuinely low. Until now those two boards played
a single beep for all three settings.

### Light timeout

On boards with a notification light — the Mesh Deck's Core RGB LED plus the
left and right RGB indicators when its Keyboard module is attached, and the
T-Deck and T-Lora Pager's keyboard backlight — those lights repeat once a second
for as long as anything is unread. All three Mesh Deck LEDs mirror the same
color and pattern. A message that lands overnight blinks all night, and on the
keyboard-blink boards it also keeps the device out of light sleep, so it costs
battery as well as attention.

**Light Timeout** stops that after a set time: 5 sec, 30 sec, 1 min, 5 min,
30 min, or Never. It is a single setting because no board has both lights.

- The clock restarts on every new message, so a busy channel keeps the light
  going and silence lets it lapse. A fresh message re-arms it.
- Reading the message stops the light immediately, exactly as before.
- A blink already in flight is never cut off mid-pattern; the light always
  finishes and ends dark.
- The default is **Never**, which is what every earlier build did, so an update
  changes nothing until you pick a timeout.
- The row is on the Config screen next to the other notification settings, and
  in web config under Notifications. It is absent on Cardputer and Heltec, which
  have no light to blink.
- Enter on the row opens a slider whose stops are the available timeouts, the
  same picker Location Precision uses. It runs shortest to longest left to
  right, ending at "Until read". Enter saves, Backspace/Esc cancels, and nothing
  is applied until you save.

One behaviour change on the keyboard-blink boards: a message that arrives while
the screen is awake produces no blink at the time, and previously it would start
blinking whenever the screen next slept — however many hours later. With a
timeout set, the window is measured from when the message *arrived*, so if the
screen sleeps after it has expired the light stays dark.

### Node management

The device keeps a fixed number of the most recently heard nodes: **250 on every
board except the Cardputer, which holds 50**. When that fills up, the **least
recently heard non-favorite** is dropped to make room — **favorited nodes are
never dropped, however old they are**. The only things that drop a favorite are
the two deliberate wipes: Clear Messages/Nodes with *Nodes* and *+ Favorites*
ticked, and Factory Reset. Left unticked, Clear Messages/Nodes flushes a table full of stale mesh
nodes without losing the ones you pinned.

**Why the Cardputer holds fewer.** It is the only board here with no PSRAM, so
its node table competes with Wi-Fi, the LVGL pool and the web-config page for the
same internal memory — a full 250-entry table is 41 KB of it. Fifty entries is
what leaves that board able to serve its own settings page. Nothing about the
mesh changes: it still hears, displays and routes for every node it receives. It
just remembers fewer of the ones it has not heard from lately, so on a busy mesh
expect the table to turn over sooner and **favorite the nodes you care about**.

Optionally, dropped nodes can be preserved instead of discarded. In Web Config,
**Node Management** has an *Archive dropped nodes to SD card* checkbox
(*Archive dropped nodes to storage* on the CardputerZero):

- It is **off by default** — archiving only happens if you turn it on
- It cannot be enabled on a board with no SD slot, or with no card inserted; the
  reason is shown in place of the description
- When on, each dropped node is appended to `/camillia/nodes_archive.csv`
- The CardputerZero has no SD slot but keeps the archive on its own storage, in
  `~/.config/camillia-app/fs/camillia/nodes_archive.csv` (under
  `$CAMILLIA_HOME/fs` when that is set). The hint shows the full path

The same section has an **Export Node List (CSV)** button, which downloads every
node the device currently knows about plus any previously archived nodes. A
`source` column marks each row as `live` or `archived`.

### Clearing the node database

**Clear Messages/Nodes**, on the Config screen, clears messages, nodes or both
with a single reboot. Its confirmation has four options, all unticked each time
it opens; Yes with nothing ticked clears nothing and does not reboot:

- **Messages** — every channel message and DM transcript.
- **Nodes** — drops every non-favorited node. Favorites survive with their
  names, keys, positions and favorite flag, and are still there after a power
  cycle.
- **+ Favorites** — with Nodes, empties the table completely, favorites
  included.
- **+ Archived** — with Nodes, also deletes the archived-node CSV above. Only on
  boards with an SD slot, and on the CardputerZero.

The last two are greyed out until Nodes is ticked. Up/Down (the M9's D-pad, the
Pager's wheel, `;` and `.` on the Cardputer) moves the highlight between them and
Space ticks or unticks the highlighted one; M, D, F and A toggle them directly.
On a touch screen, tap them. Web Config's Danger Zone keeps separate Clear Nodes
and Clear Messages buttons. The device
reports what happened, e.g. `Cleared 214 nodes, kept 6 favorites, SD archive
cleared` (`archive cleared` on the CardputerZero), and says so if the archive
was asked for but no card was there.

It reboots afterwards. Clearing nodes never touches DM transcripts; that is the
Messages option.
Under Discovery, stored neighbor reports are dropped too; the mesh rebuilds that
graph from the next round of broadcasts.

### Mesh beacons

Meshtastic 2.7 nodes can briefly retune their radio to advertise a *different*
mesh — a short message plus an optional offer naming a channel, preset and
region. This device can both listen for them and send its own. The **Mesh
Beacons** row on the Config screen reads *Listen*, *Broadcast*, both, or *Off*,
and opens a popup with every beacon setting; the same fields sit under Modules →
Mesh Beacons in web config, beneath "Listen for beacons".

- **Listen** — off by default. Beacons that arrive are listed on the
  [Beacons](#beacons) screen, under Live → Tools, with the sender, its message,
  whatever it offered, and how often it has repeated. An offer is **only ever
  shown, never applied** — nothing retunes your radio or adds a channel on the
  say-so of a stranger's packet. Acting on one is manual. Turning Listen off
  clears anything already collected.
- **Broadcast** — off by default. When on, this device advertises *its own*
  mesh on another preset. It is off while
  [licensed mode](#licensed-amateur-mode) is on.
- **Target preset** — the preset the beacon is sent on, LongFast by default.
  Only presets this radio can run are listed.
- **Include key** — off by default. When on, the offer carries your primary
  channel's key, and the popup warns "Anyone on *preset* can join *channel*."
  That is literal: anyone who hears the beacon can join and read your primary
  channel. Leave it off unless that is what you want.
- **Message** — optional text sent with the beacon, up to 60 bytes.
- **Interval** — 1, 2, 3, 6, 12 or 24 hours; 1 hour by default.

**What is sent.** The message plus an offer naming your primary channel, your
preset (left out when you run custom modem settings) and your region — and its
key only with Include key on. When you are on a non-default frequency slot, the
slot goes too. The beacon is a zero-hop broadcast on the target preset's public
default channel with the default key. Nobody relays it, and it is never uplinked
to MQTT.
Meshtastic nodes older than 2.7.20 may drop it, since they discard zero-hop
packets.

**How it is sent.** At send time the radio retunes to the target preset for one
packet, then goes straight back to your home preset, frequency and channel —
about a second or two off your own mesh, once per interval. If the target
matches your own radio there is no retune at all. Your saved config and channel
plan are never changed; only the time of the last beacon is stored.

**How often.** Once per interval. The first beacon goes about 2 minutes after
boot, or after you save beacon settings — but never sooner than the interval
allows, so toggling Broadcast cannot send extra beacons. Reboots don't reset
the interval: the last beacon time is remembered, and if the clock isn't set yet
the device counts the reboot as "just sent" and waits a full interval.

**When it waits.** The Beacons screen's *Your beacon* line says why:

- held during a Discovery preset scan, until the scan ends
- held for airtime in EU_433 and EU_868 only, while this device's transmit
  airtime is 5% or more; it retries after 5 minutes, doubling up to an hour
- not sent at all when the target preset cannot run in your region — another
  preset is never substituted
- never sent when the role is CLIENT_HIDDEN

Both directions travel with config export and import:

```yaml
module_config:
  mesh_beacon:
    listen_enabled: false
    broadcast_enabled: false
    target_preset: LONG_FAST
    offer_psk: false
    message: ""
    interval_hours: 1
```

A beacon is only heard by nodes on the **same preset, region and default
channel** it was sent on. Yours reaches nodes sitting on the target preset's
public channel in your region; one sent to you is only heard if the sender
retuned onto *your* channel, preset and region — so an empty list usually just
means nobody nearby is beaconing at you.

### Chat server catch-up

A **camillia chat server** is a node that keeps channel messages and replays
the ones this device missed while it was off or out of range. This device is a
*client* of one; it never stores or replays anything for anyone else. (It
replaced the Meshtastic Store and Forward client, which has been removed.)

- **Chat Server** on the Config screen, under Mesh Services, picks the mode:
  **Off**, **Automatic** (checks at boot and every 15 minutes) or **Manual
  only**. Web config has the same choice as *Catch-up* under Modules → Chat
  Server.
- **Chat Server Node** names the server it uses. With none set, the node uses
  the first one found nearby. Activating the row offers three choices:
  - **Find new servers** listens for 30 seconds, with a countdown you can
    cancel, then lists every chat server heard by name, with its hop count
    ("Rhino Camillia CS, 2 hops"); the node id appears only when the server has
    no name yet. A server that shares none of your channels is listed but
    cannot be picked. "None heard" when nothing answered. Below the list are
    the selected server's details: node id and short name, hops, the signal
    of its reply (RSSI and SNR), and which of your channels it shares
    ("Shares 2 of 3: LongFast, Camillia"). They change as you move through
    the list.
  - **Use previous servers** lists the last 8 servers this node has used,
    newest first. "No previous servers" when there are none. The details
    show the node id and short name and say "Not heard in this search".
  - **Clear known servers** empties that list, including the server in use,
    and says so in a short note; the menu stays open. A server goes back on
    the list when it is picked or the node switches to it.

  The list opens on the current server. **Select** makes the chosen server
  this node's server, set by hand; **Cancel** keeps the current one. A server
  set by hand is replaced only by Automatic Find. Web config takes a short name
  or `!aabbccdd` in the same field. The row is unavailable while the mode is
  Off or in licensed mode.
- **Automatic Find Chat Server** (Off by default, next row): when a catch-up
  gets no answer at all from the server, the node searches for 30 seconds and
  switches to the first other server that shares one of its channels. The live
  feed shows "Chat server … not answering, switched to …", or "… no other
  server found" when none did. A catch-up is either a manual one (Tools → Chat
  Server) or the Automatic mode's own, so in Manual only mode nothing switches
  until you ask for one. Web config has the same checkbox under Modules → Chat
  Server.
- **Tools → Chat Server** asks the server, after a confirmation, for anything
  missed on this node's channels, or searches for a server if none has been
  found yet. At most once
  every 5 minutes. Web config has the same button under Utilities →
  Diagnostics.
- Replayed messages are marked in the chat.
- **Cancelled by the server:** if the server's operator cancels this node's
  catch-up, the node stops asking at once and the live feed shows "Chat server
  … cancelled the catch-up". The next automatic catch-up runs 15 minutes later;
  Tools → Chat Server still works before then.
- **Off while licensed:** chat server traffic is encrypted, so the client sends
  nothing in licensed mode.
- Backed up in `config.yaml` under `module_config: chatServer:` as `mode`
  (`off`, `auto`, `manual`), `server`, `manual`, `autoFind` (`true`/`false`)
  and `known`, the previous servers on one line, newest first
  (`!a1b2c3d4 RiCs, !11223344 Bob`).

### Backing up settings

**Export Config** on the Config screen writes `/camillia/config.yaml` to the SD
card — or, on the boards with no card slot, to the internal flash partition that
stands in for one — and web config has the same export plus an upload to restore
one. When the device knows the date and time, Export asks which file: replace
`config.yaml`, or tick the **Append date** checkbox to write a new backup beside
it named after the moment, such as `config-20261115-143205.yaml`, so several can
be kept. The dialog shows the file name it will write, and remembers the
checkbox until the next reboot. Without the time, Export
writes `config.yaml` as before. What the file carries:

- Every setting in this guide, and the channel list including channel keys
- The node's **identity keypair**, so a restored device keeps the same PKI
  identity and peers holding its public key can still send it encrypted DMs
- **Not** the node ID, unless you set a Node ID Override. It is otherwise
  derived from the board's MAC address, so a backup restored onto *different*
  hardware comes up with the same name, channels and keys under a **new node
  ID** — other nodes will treat it as a new node. An override is carried, so
  restoring that backup onto a second device gives both the same ID

Because it contains the private key and your channel keys, **an exported config
is a secret, not just a settings file.** Treat it like a password.

A config can be restored three ways, all equivalent: the Import row on the
Config screen, an upload in web config, or the prompt during first-boot setup
when a `config.yaml` is already on the card. Each one reboots afterwards. With
more than one backup on the card, the Import row lists them, `config.yaml`
first and then the dated ones newest first, and asks again naming the one you
picked. First-boot setup always offers `config.yaml`.

### Backing up messages

Web Config has a **Messages** section, directly above the Danger Zone, with an
**Export Messages (CSV)** button. It downloads every channel message and direct
message the device still holds — one row each, with the channel or peer,
timestamp, sender, packet ID and delivery state.

- The file goes to the browser you are using and **nothing is written to the
  device's SD card**. Chat is already persisted so it survives a reboot; this is
  for taking a copy off the device.
- Long messages come out as a single row. The device stores them one line per
  wrap, in reverse, so the export reassembles them the way the chat view does.
- History is bounded by what the device keeps in memory — the oldest messages
  have already been dropped from the ring by the time they age out. Export
  before using Clear Messages below it.
- Web Config only, and only once the device is on your WiFi: the button and the
  endpoint are both absent from the AP-mode Lite page.

The Config info panel also shows the **Newest** and **Oldest** node heard since
boot, with the node name and the time it was last heard.

### Auto-favorite nearby nodes

Also under **Node Management** in Web Config:

- **Auto-favorite nearby nodes** — off by default, opt-in
- **Auto-favorite radius** — in km or miles, following your Units setting
  (stored internally in meters, so switching units re-displays the same distance)

When enabled, any node reporting a position within the radius is favorited
automatically. This matters beyond sorting: favorites are never dropped when the
node table fills up, so this is a way to automatically protect your local nodes.
It is worth the most on the Cardputer, whose table holds 50 rather than 250 and
therefore fills five times sooner (see [Node management](#node-management)).

Two deliberate limits:

- It only ever **adds** favorites. A node moving out of range is never
  un-favorited — otherwise it could silently undo a favorite you set by hand.
  Remove those yourself from the node Actions menu.
- It needs a known position for **both** your node and theirs. With no GPS fix
  it falls back to your configured fixed position; nodes that have never sent a
  position are skipped.

The check runs every 30 seconds, so it also picks up nodes as *you* move.

### Firmware update check on boot

Once per boot, after WiFi comes up and settles, the device asks the release
server whether a newer build exists. If one does, a dialog shows the jump:

```
Firmware Update
3.4.1 -> 3.5.0
```

**Yes** reboots into OTA minimal mode and installs it (the same path as the
Config screen's Firmware Update action, including signature verification).
**No** dismisses it for the rest of this boot — it will not ask again until you
reboot. On keyboard builds, `Y`/Enter accepts and `N`/close declines.

Web Config → **Firmware Updates** → *Check for Updates on Boot* turns the check
off. It defaults to on. The check is a single plain-HTTP request and is skipped
entirely when WiFi is off or unreachable; a failed check is not retried until
the next boot. The update source is fixed in firmware and is not configurable.

Not available on the Cardputer, where OTA is disabled altogether.

#### Automatic updates

The boot check needs someone in front of the device to answer it. A node that
sits unattended for months — a repeater on a mast, a solar node in a field —
therefore never updates, whatever the boot preference says. Web Config →
**Firmware Updates** → *Automatic Updates* is the answer to that: set it to
**Every hour**, **Every 6 hours**, **Every 12 hours** or **Every 24 hours** and
the device checks on that schedule and, if a newer release exists, downloads,
verifies and installs it **with no prompt and no keypress**, then reboots into
it. Anything in progress on the device is lost at that reboot.

It is **Off** by default, on a fresh flash and on a device upgrading from an
older build alike. A device only ever installs firmware unattended because
somebody asked it to.

- It follows the **Release Channel** setting, exactly as the boot check does.
- It is skipped while the battery is low, and while WiFi is off or
  disconnected — the cycle simply waits and runs once the condition clears.
- It is skipped on a third-party partition layout, including a
  [Launcher](#running-under-launcher) install, where there is no slot to
  install into.
- It will not reboot out from under an open dialog.
- The first cycle runs shortly after boot rather than a full period later, so a
  node coming back from a power cut catches up straight away.
- The schedule is measured on uptime, not the wall clock: a field node may never
  get an NTP sync, so a clock-based schedule would not be dependable.

While Automatic Updates is set it **supersedes** *Check for Updates on Boot* —
the device installs on its own shortly after booting instead of asking, so the
boot preference has no effect until Automatic Updates is turned back off.

If an install keeps failing on the same release — a truncated download, a
signature mismatch, a build published without this device's slug — the device
gives up on that particular version after three attempts rather than
re-downloading it every period forever. It starts trying again as soon as a
different release is published, and the reason is reported on the next boot.

The setting round-trips through `config.yaml` as `otaAutoUpdate` (`Off`, `1h`,
`6h`, `12h` or `24h`). Anything else in that field reads as `Off`.

### Running under Launcher

When [bmorcelli's Launcher](https://bmorcelli.github.io/Launcher/) installed
Camillia, Camillia recognises Launcher's partition layout and:

- **does not update itself.** The update check is skipped, the Firmware Update
  action reports **Update with Launcher (installed by Launcher)**, and web
  config's Firmware Updates section explains why. Update through Launcher.
- **clears only its own settings on Factory Reset**, because Launcher's NVS
  partition also holds Launcher's settings and the other installed apps'. On
  boards that pair a BLE keyboard this includes the shared NimBLE bond store,
  so other apps may need to pair again too.

Settings do not carry over between a Launcher install and a USB install, so
export the config first. Installing, and what Launcher can see of Camillia's
data, are covered in [BUILD.md](BUILD.md#installing-with-launcher).

### Chat style

Config has a **Chat Style** action. Selecting it opens a picker modal — navigate
with the usual up/down input and press Enter (or tap) to choose Classic,
Bubbles, Outline or IRC; Backspace/Esc cancels. Choosing a *different* style reboots
to apply it; re-choosing the current style just closes without a reboot.

- **Classic** — one flat, colored text line per message. Your sent messages
  gain a small `[A]` marker just after the timestamp once the message is
  acknowledged, and turn red on failure — in channel chat and Direct Messages
  alike. On color displays, color separates the two kinds of acknowledgement:
  **green** for an explicit routing ACK (always the case for a DM, which is
  addressed to one node), and the accent color for channel text, which goes
  out as a broadcast that usually settles for a relay confirming it carried
  the message on rather than a reply from any one recipient
- **Bubbles** — per-message rounded bubbles with a solid fill; your messages are
  right-aligned in the accent color and tagged `ME` (turning green on ACK, red on
  failure, with a small `[A]` beside `ME` once acknowledged), other nodes' are
  left-aligned in a stable per-node color with a short-name tag
- **Outline** — the same bubbles drawn as colored outlines over a transparent
  fill: the per-node/accent color becomes the border (and the ACK/fail color for
  your sent messages), the sender tag is tinted to match, and the message text
  uses the theme's normal high-contrast color for readability
- **IRC** — the lock screen's unread notices, brought into the chat: one row
  per message, reading `12:41 Alice: anyone on the summit…`. The time is in the
  lock screen's blue and sits in a column of its own, so every message's text
  starts at the same place, and a message that wraps continues under its text
  rather than back at the left edge — a wrap never looks like a new message.
  The name is green, or the sender's own color with Chat Colors on. Your own
  messages are named `ME`, and carry their state in that name's color — green
  for an ACK, the accent color for a relay, red for a failure — with a small
  `[A]` after the text once acknowledged. DMs name both sides, since there is no
  left/right alignment to tell them apart. There is no transport icon, as on
  the lock screen

T-Deck Pro defaults to Outline mode and renders black text and outlines directly
on the white Camillia Paper background. ACK and failure state remains visible in
the text marker and layout rather than color. Its selector, on the device and in
Web Config, is called **Chat Type** and offers Default, Outline and IRC; there
is no Bubbles.

In every style the acknowledgement marker is `[A]`, drawn in a face well under
the message text's so it reads as a note on the message rather than part of it.

The style applies to both **channel chat and Direct Messages**. The Web Config
**Chat Style** dropdown offers the same four choices on configurable builds.
All four styles are available on those builds, including the Cardputer.

### Emoji

Received emoji render as monochrome glyphs inline with the message text, on
every build. Coverage is broad — the firmware carries the full Noto Emoji set
(~1,500 glyphs) as a flash-resident font, drawn at the current text size. Two
notes on the monochrome approach:

- Emoji are **single-color**, matching the surrounding text — not full color.
- Multi-part sequences aren't combined: a skin-tone or variation selector is
  dropped to the base emoji, and a family/flag ZWJ sequence shows its component
  emoji side by side. Each piece still renders.

To **send** an emoji from the device, use the quick-emoji tray. On keyboard
builds (T-Deck, Pager, Cardputer), from the chat or DM screen — **not** while
composing a message — press **E**. A tray of common emoji opens: move the
selection and press Enter (or tap) to **send that emoji immediately** as a
one-glyph message, then the tray closes. On the channel view it goes to the
active channel; on the DM view it goes to the selected conversation. A close key
or a tap outside dismisses the tray without sending.

- **Keyboard builds** — press **E** on the chat/DM screen
- **Heltec / Wio (touch-only)** — the 😀 button beside Cancel / Send. The tray
  has a **Close** button along its bottom edge: it fills all but a few pixels of
  the screen, so the tap-outside gesture the other builds rely on has almost
  nothing left to aim at

To **insert** an emoji into a message you are already typing — as opposed to
sending one on its own — the tray opens in insert mode instead, and the glyph
you pick lands at the cursor. It stays open, because picking several in a row is
the usual case; a close key dismisses it.

- **T-Deck** — press the **microphone key**, between M and Enter. Nothing on
  this board records audio, so that key did nothing at all before. It is
  invisible to the ordinary key path (the keyboard's own controller swallows it,
  exactly as it swallows Alt), so the firmware reads it straight off the key
  matrix while a message is open
- **T-Deck / T-Deck Pro / Mesh Deck** — tap the 😀 button beside the message box
- **T-Lora Pager** — the same button, reached by the wheel: roll forward to walk
  the caret through what you have typed, and the detent after the last character
  steps onto the button. **Enter** there opens the tray. Rolling back, or typing
  anything at all, returns to the message
- **Mesh Deck** — also the **far-left key of the bottom row**, which had no
  meaning before. Or press the **symbol key** twice: the first press opens the
  symbol tray, the second swaps it for emoji, and a third closes it. A close key
  gets out from either tray, so there is nothing to cycle past
- **M9** — press **Ctrl**. It opens the tray and does not close it again; use
  the close key for that
- Picking an emoji leaves the tray up, because picking several in a row is the
  usual case — so a brief **😀 added** appears at the foot of the tray to confirm
  the glyph went into the message behind it
- **Touch builds** — the 😀 button beside Cancel / Send, as above

The web-config composer can also send any emoji your browser can type.

### Message Actions

Everything you can do to a single channel message lives in one menu. Open it two
ways:

- **Keyboard** — Enter to drop the cursor into the messages, scroll to one, then
  Enter again.
- **Touch** (T-Deck, Mesh Deck, Heltec) — tap and hold the message.

**Not on the Cardputer.** That board has no PSRAM and a small LVGL pool — the
same headroom that caps its emoji tray and leaves Discovery out — so Enter on a
highlighted message there opens the plain Node Actions menu instead. Reactions
are still reachable on Cardputer through the quick-emoji tray (**E**).

The menu is titled `Message Actions: <sender>` and holds:

- **A row of six reactions** — 👍 👎 ‼️ ❓ 😂 😢 — plus `...` for the full emoji
  tray. Picking one sends it immediately and closes the menu. Keys **1**–**6**
  fire the reactions, **M** opens the full tray.
- **Reply** (**R**) — opens compose quoting that message, the same thing Space
  does on a highlighted message.
- **Message Info** (**I**) — who sent it and how it reached you: over **LoRa**
  or **MQTT** (the same radio/globe mark the chat shows in front of it), and the
  node that handed it to you on the last leg. Over LoRa that is the relaying
  node, or "heard directly"; the radio header only carries the last byte of the
  relayer's id, so when several known nodes end in that byte they are all
  listed, direct neighbours first. Over MQTT it is the gateway that uplinked it.
  Names are the long name, else the short name, else the node id. Hops, SNR and
  RSSI are shown too. Details are kept for the last 64 received messages since
  boot; older ones say so.
- The node actions for the **sender**: Traceroute (**T**), Send DM (**D**),
  Request Node (**Q**), Request Position (**P**) and Ignore (**G**). Favorite is
  left to the Nodes screen.

Up/down walks the whole list including the reaction row; Esc closes and leaves
the chat cursor where it was.

A **reaction is not a new message** — it is attached to the message you picked
it on, and other clients (the web config chat tab, the Meshtastic app) show it
as a reaction on that message rather than as a new line. Reactions are only
offered on other people's messages, matching the web UI.

Note that reactions *received* from other nodes currently arrive as ordinary
one-glyph messages rather than being folded into the message they target.

The Nodes screen's Enter menu is unchanged and still titled **Node Actions** —
there is no message in that context to react to or reply to.

Node Actions also has **Share** (**H**): it transmits that node's NodeInfo — its
id, long and short names, and public key when known — once, zero-hop, so every
node within radio range of you learns it without having heard it themselves.
It goes out under the shared node's own id, the way a NodeInfo has to, with
your node as the one that transmitted it. Two things follow from that: nodes
that receive it treat the shared node as a direct neighbour at your signal until
its own traffic says otherwise, and the hardware model and role it carries are
blank, because this node does not keep them. It never goes to MQTT, is limited
to one share every 5 seconds, and is greyed for nodes with no name yet and for
your own node.

### Chat names

Config also has a **Chat Names** action, which opens a picker (same navigation as
Chat Style) to choose how sender names appear in channel chat:

- **Short** — the node's 4-character short name (e.g. `ABCD`)
- **Long** (default) — the node's full advertised name when one is known,
  otherwise it falls back to the short name / hex id

Unlike Chat Style, this applies **without a reboot**: bubble views re-render
immediately, and new classic-chat lines use the chosen style going forward. The
Web Config **Chat Names** dropdown offers the same two choices.

### New-message dots

A newly received message carries a small dot in the theme's accent colour in the
chat and DM views. In the Classic and IRC styles it sits between the time and
the sender's name; in Bubbles and Outline it sits to the left of the bubble,
centred on it. The dots go once the conversation counts as read: when it has
been on screen for 15 seconds, or when you leave it. That is also when the
channel list stops flagging it.

Messages themselves never blink. Notification lights (the keyboard blink, the
notification LED) are separate settings and work as before.

### Brightness

The **Brightness** action opens a slider covering 10%–100% in 10% steps. The
panel follows the slider as you move it, so you are judging the real level
rather than a number.

On every board except Cardputer and the T-Deck Pro there are **two** sliders:
the screen level and the lock-screen level, the latter being what the glance
surface lights to. Both preview live, and the one your keys are on is marked
three ways so it is unmistakable at a glance: a `>` caret on its label, the
label in the accent colour, and an accent outline around the slider itself. The
other row's knob and bar dim and its percentage fades, without going away —
setting a glance level is largely about comparing it against the screen level.

- **K** steps brighter, **J** steps dimmer
- Which input moves between the two rows depends on what the board has:
  - **T-Deck, Mesh Deck**: Left/Right pick the row; the trackball or scroll keys
    adjust the value alongside j/k
  - **T-Lora Pager**: rolling the **wheel** moves between the rows — it is the
    board's only vertical input — and j/k adjust
  - **ThinkNode M9**: the **d-pad Up/Down** moves between the rows, and d-pad
    Left/Right adjusts along with j/k. This is the one screen where the pad's
    Left/Right is not channel or column movement
  - **Heltec, Wio Tracker L2**: no keys are involved — drag either slider
    directly, then Save or Cancel
- **Enter** saves both levels and closes
- **Backspace/Esc/Back** (or tapping outside) cancels and restores the levels
  you opened with

The default matches whatever brightness the board has always used, so an
unconfigured device looks unchanged; the lock-screen level defaults to **10%**.
Web Config offers both as sliders under **Display** — **Brightness** and **Lock
Screen Brightness** — and they are included in YAML export/import as
`display.brightness` and `display.lockScreenBrightness`. What the second one is
for is described under [Lock screen brightness](#lock-screen-brightness).

### Web Config

Web Config serves a browser-based settings UI over Wi-Fi. **It is on by default
on a new device**, so a freshly flashed board comes up as the `camillia-mt`
access point and can be set up from a phone without touching the device screen.
Toggle it from the Config screen; the row shows the address once it is running.
On boards that can pair a Bluetooth keyboard, the row sits directly under
**Choose WiFi** — it is what most people turn Wi-Fi on for — with the two BT
keyboard rows after it. Elsewhere it stays at the head of the services group,
under the GPS row. A paired keyboard that comes back without its pairing is
refused rather than silently re-paired. The device asks **Re-pair** or **Ignore**
before pairing it again; see
[Bluetooth Keyboards](BLUETOOTH_KEYBOARDS.md#when-a-keyboard-loses-its-pairing).

There are two versions of the page:

- **Web Config Lite** — served in access-point mode. It carries the complete
  Config form (identity, Wi-Fi, LoRa, channels, MQTT, display, modules), but not
  the Utilities, Live, Chat, or Nodes tabs. Access-point mode leaves the device
  with very little memory once Wi-Fi is running, and those extras do not fit.
  The one setting that lives under Utilities on the full page, serial debug
  logging, is in Lite's Power section instead, so no setting is out of reach.
- **Full Web Config** — served once the device has joined your Wi-Fi network.
  Same Config form plus Utilities, the Live feed, Chat, and the Nodes map.

The Cardputer (`cardputer-cap`) always serves Lite, on its own network or yours,
because it has no PSRAM to spare.

**On the CardputerZero**, Web Config uses the system's Wi-Fi connection and is
served on port **18765** rather than 80 — browse to `http://<address>:18765`.
Switching it on from the Config screen pops up that address with a note about
the port, and the row keeps showing it: `Web Config: On (<address>:18765)`. It
never starts its own access point, and it serves the full page. Chat and
Bluetooth keep running while it is on. Its **WiFi** section only names the
network the system is on; networks are managed in the system's own settings
(see [Choosing a Wi-Fi network](#choosing-a-wi-fi-network)).

**Node Identity** also shows, read-only, the hardware model this build announces
to other nodes, such as `THINKNODE_M9 (131)`. Their apps turn it into the board
name they display; see
[Hardware model on the mesh](HARDWARE.md#hardware-model-on-the-mesh).

Web Config and the **MQTT Bridge** can be on together; both use your Wi-Fi
network. While the bridge is on, Web Config never falls back to its own access
point, which would cut the bridge off from the broker. If your network is out of
reach when Web Config starts, the row reads **Web Config: On (waiting for
WiFi)**, and the page comes up once the device joins the network. Choosing the
**AP** entry in Choose WiFi still switches the bridge off, since a device
serving its own network has no route to a broker.

On the **Nodes** tab, the dropdown at the top lists every node: favorites
first, separated from the rest by a dashed divider, and each group in
alphabetical order. Nodes with no name yet (`----`) come last. A favorite's
detail panel reads *(favorite)* after its long name.

Three checkboxes above the dropdown narrow it. They combine, and the line under
them says how many nodes are left. Your browser remembers which are ticked.

- **Show only known**: nodes whose NodeInfo (name) has been heard.
- **Show only with location**: nodes the map can place.
- **Show only favorites**: favorited nodes.

The checkboxes filter the dropdown only. The search always looks at every
node. Lite has no Nodes tab, so this is everywhere the
full page is served — every board except the Cardputer.

The search box under the dropdown finds nodes as you type. It matches the short
name, the long name and the node ID, with or without the leading `!`, so `1a2b`
finds `!1a2b3c4d`.

- The matches are listed under the box, with how many there are. Matches
  without a position say *no position*. The dropdown is not filtered: it
  always lists every node.
- The ones with a position are marked on the map in blue, and the map zooms to
  fit them.
- Picking a node works the same from every place: the dropdown, a match in the
  list, or a blue marker on the map. Its details fill the panel above the map,
  and the map centres on it with the same blue marker the search uses. A node with no position gets the panel
  only, and the map's status line says so.
- When only one node matches, it is shown straight away. Enter shows the first
  match, and Esc clears the search.

The top-right corner of a node's detail panel has a **Favorite** /
**Unfavorite** button. It takes effect immediately — the same flag the device's
own Nodes → Actions → Favorite sets, saved to NVS on the spot — and the page
updates in place: the label flips, the *(favorite)* tag appears or disappears,
and the node moves to its new side of the divider without a reload. Favorited
nodes are never evicted when the table fills and survive *Clear Messages/Nodes* unless
*+ Favorites* is ticked.

One caveat if **Auto-favorite nearby nodes** is on: it re-favorites any node
reporting a position inside the radius, so unfavoriting one that is still in
range only lasts until its next position packet.

**On the Cardputer (`cardputer-cap`), chat is paused while Web Config runs.** That board needs its
message memory to run Wi-Fi, so messages sent to it during a Web Config session
are not received or stored — they are lost, not queued. The device warns you
when Web Config starts, the Config row reads *chat PAUSED*, and the web page
shows a red banner. Turn Web Config off to resume messaging.

### Browser VNC

Every board except the Cardputer and the CardputerZero has an experimental **VNC Host** action on the
Config screen. It mirrors the live device UI into a browser at the panel's own
resolution — 480x222 on the Pager, 320x240 on the T-Deck, for example —
and sends browser taps and keyboard input back through the same UI paths as the
physical controls. The viewer sizes itself to whichever panel it connects to.

- The action is available only while the device is connected to a Wi-Fi network
  as a station. Saved credentials or the device's own access point are not
  enough.
- Full Web Config on those boards always includes a **Remote** tab. Use its
  **Enable VNC host** checkbox to turn the service on or off, then use the viewer
  directly below it. The on-device **VNC Host** action controls the same saved
  setting.
- This uses a compact RGB565 WebSocket protocol based on wadamesh's browser
  mirror design. It is not an RFB/noVNC endpoint and does not accept standard
  desktop VNC clients.
- VNC and Web Config run together. The viewer connects only while **Remote** is
  selected and the checkbox is on.
- **A PIN protects the mirror.** Each time VNC is turned on, from the device or
  from the web checkbox, the device draws a new random 6-digit PIN and shows it
  in a popup and on the **VNC Host** row (`VNC Host: PIN 123456 -
  http://<device-ip>/`). In the web config's **Remote** tab, enter that PIN and
  press **Unlock**. It is asked for once per browser session: the browser keeps
  the session token it receives until the tab or browser is closed.
- Turning VNC off, or rebooting, discards the PIN and every unlocked session.
  The next time it is turned on there is a new PIN, and the Remote tab asks for
  it again. Up to four browser sessions can be unlocked at once.
- Five wrong PINs in a row make the device draw a new one, which it shows in a
  popup; sessions already unlocked keep working. After each wrong PIN the next
  attempt is refused for a second.
- The viewer at `http://<device-ip>:8765/` still loads, but on its own it only
  shows *Locked*: the mirror connection needs the token the Remote tab gets for
  the PIN. Open it from the Remote tab instead.
- The **Remote** tab and its endpoints are compiled into every environment
  except `cardputer-cap`. That board is the one without them: the mirror needs a
  full-panel buffer in PSRAM, which it does not have. The other requirement is a
  Wi-Fi station.
- The Heltec has no physical keyboard of its own. Browser keystrokes are injected
  into its key handling as though one were attached, so they work wherever the
  other boards' hardware keys do. Its on-screen keyboard is a separate path into
  the text box and is unaffected.
- On the T-Deck Pro the browser shows the e-paper UI in black and white, because
  that is what the panel itself is: LVGL drives it at one bit per pixel and the
  mirror expands those bits on their way into the frame. It updates on every
  LVGL redraw rather than on every e-paper refresh, so the remote view usually
  reaches a new screen slightly ahead of the panel it is mirroring.
- On the Mesh Deck the mirror is the only way to see the screen remotely. Its
  panel has no MISO line, so it cannot be read back and the Web Config
  screenshot is unavailable there — but VNC copies the frames on their way to
  the panel rather than reading it, so the mirror is unaffected.
- The PIN keeps other people on the network out, but the traffic is still
  plain, unencrypted HTTP, so the screen and keystrokes can be read by anyone
  who can see the network traffic. Use it only on a trusted local network. One
  browser controls the device at a time.

### Web Files

A **Files** tab in the full Web Config for the device's storage. It works on
the SD card, or on internal flash on boards without a slot (Heltec V4, Mesh
Deck, CrowPanel 5.0; the CrowPanel 3.5 uses its flash when no card is in). From
it you can:

- browse folders, with the storage type and its size shown at the top
- download a file
- upload one or more files into the current folder, with a progress bar
- copy a file to another path on the device
- create a folder, and delete a file or a folder together with everything in it

**It is off by default.** Turn it on with **Web Files** on the Config screen,
just below the Web Config and VNC Host rows. The tab can read everything on the
device, including the saved config, channel keys and the WiFi password, so
switching it on is something you do on the device itself. The setting is not
part of the YAML export, so restoring a backup never turns it on.

- No reboot needed. The tab appears the next time the page loads. Turning the
  setting off locks the files at once, even on a page that is already open.
- Available on every board, but only while the device is on your WiFi
  network, never in access-point mode. On the Cardputer, which always serves
  Web Config Lite, it is a Files section at the bottom of that page rather than
  a tab.
- Uploads and copies are written to a temporary `.part` file and renamed into
  place once complete. A dropped connection or full storage leaves the old file
  as it was.
- Replacing an existing file always asks first.
- A large transfer holds the device's UI and radio until it finishes, the same
  as any other Web Config request.
- Nothing stops you deleting or replacing files the firmware itself uses under
  `/camillia`, such as message history, the node archive or map tiles. Reboot
  after changing those, so the firmware picks the new state up from scratch.

### How many channels

Ten configurable channels on every board except the **Cardputer**, which has
eight. Each channel keeps its own message history, and on the Cardputer those
buffers sit in internal RAM rather than PSRAM — two more would cost memory that
board needs to boot its Wi-Fi access point.

This is a local setting, not a protocol one. A Meshtastic packet header carries a
channel *hash*, never a slot number, so a ten-channel device and a stock
eight-channel node talk to each other exactly as before as long as they share the
key for the channel in use. Slots 8 and 9 are ordinary channels to everyone else
on the mesh; they are only extra room on this device.

Two consequences worth knowing:

- The Meshtastic phone app and `meshtastic --export-config` only understand eight
  slots, so a config exported through stock tooling will not carry channels 8-9.
  Camillia's own export does.
- Downgrading to a build with eight channels keeps the first eight and drops the
  rest, rather than resetting everything.

### Per-channel hop limit

Every channel can carry its own hop budget, so a busy local channel can be held
to a hop or two while a wide-area one keeps the full reach. Unset — the default
for every channel — means "follow the device's Hop Limit", exactly as before.

- **On the device**: Config &rarr; Channels &rarr; pick a slot &rarr; **Hops**.
  Enter cycles Default &rarr; 0 &rarr; 1 &rarr; ... &rarr; 7 &rarr; Default, and
  Left/Right steps it either way. `Default (7)` shows the device value it is
  following, so you can see what unset actually means.
- **In Web Config**: a **Hops** dropdown on each channel row, next to Name, Key
  and Role. The first entry is `Default (7)`.
- **In `config.yaml`**: `hop_limit` under the channel, written only when the
  channel has an override.

What it affects: **traffic this node originates on that channel** — text,
position, telemetry, and the acks sent for traffic heard there. Direct messages
follow the channel their conversation resolves to, falling back to the device
default when that is unknown.

What it does not affect: **anything relayed**. A packet passing through keeps
the sender's budget, decremented by one, because the difference between where a
packet started and where it is now is how every node works out how far away the
sender is — rewriting it would corrupt that for everyone downstream.

A channel value is an override, not a cap: setting a channel to 5 on a device
whose default is 3 sends 5 on that channel. "This channel needs more reach" is
the case the setting exists for.

Two things worth knowing:

- **0 means direct neighbours only.** Nothing relays it. That is a legitimate
  setting for a channel shared with someone in the same room, and a silent dead
  end for anyone further away — a packet that runs out of hops is dropped by a
  relay, not rejected back to you.
- **This is a Camillia setting.** Meshtastic has no per-channel hop field
  (`ChannelSettings` carries name, key, role, uplink, downlink and module
  settings, and nothing else), so the phone app cannot see it and a config
  exported through stock tooling will not carry it. It needs no support from
  other nodes: the hop budget travels in every packet's header and relays honour
  whatever number they receive.

### Signed packets

Meshtastic 2.8 can sign a packet with the same identity key it already uses for
direct messages, so a receiver can tell that a packet genuinely came from the
node it claims to. Camillia checks those signatures when they arrive, whether
the packet came over the radio, over MQTT, or as a direct message.

The signature covers the whole message as Meshtastic 2.8.1 defines it: who sent
it and to whom, its packet number and port, which message it replies to, whether
it is a reaction, its MQTT-consent flag, and the text itself. So a signed reply
cannot be moved under a different message, turned into a reaction, re-addressed
as a private message, or released to MQTT against its sender's wishes without
the check failing. Meshtastic 2.8.0 signed less than that and was withdrawn for
it; its signatures do not verify under 2.8.1 or here, and nothing in use still
sends them.

The node detail panel gains a **Signed** row with three states. **yes** means a
packet from that node carried a signature that verified against the key we hold
for it — that node has proved it holds the matching private key. **not seen**
means we have their key but no signed packet yet, which is the ordinary case
today: almost nothing on the mesh signs. **no key** means we have not learned
their public key at all, so there is nothing to check against.

What Camillia does with a packet once it has checked it is the **Signed
Packets** setting (Settings on the device, or Web Config under the node ID
option). It has Meshtastic 2.8.1's three signature policies and behaves exactly
as a 2.8.1 node on the same one would:

- **Compatible**, the default here as in 2.8.1, accepts unsigned packets, so it
  hears every 2.7 node.
- **Balanced** also drops an unsigned broadcast from a node that has signed
  before, when that broadcast would have fitted in a frame with a signature. A
  node that signs always signs such a broadcast, so an unsigned one claiming to
  be from it is a downgrade.
- **Strict** accepts only packets with a verified signature, or that arrived as
  an encrypted direct message. It ignores every 2.7 node, and every 2.8.1 node
  whose key you do not have yet, apart from that node's own signed node info.

Under all three, a packet is dropped if its signature fails to verify, if the
signature is malformed, or if it is a signed node info from a node we have no
key for whose key does not hash to its node ID. A failed signature means either
the key we hold is stale or something is claiming to be that node. A dropped
packet goes no further: it is not shown, relayed, uplinked to MQTT, or counted
as hearing the node. Each drop is logged on the serial console with the reason.

Camillia remembers which nodes have passed a signature check (the **Signed:
yes** row), across reboots, as Balanced needs it to. Replacing a node's key
clears it.

A node's key is never replaced silently: a different key is held as a pending
key change for you to accept or reject (see [Key changes](#key-changes)). A
signed node info that fails against the key we hold is still dropped, but if
its signature verifies under the new key it carries, that key is held for
review too, marked as signed by the new key.

Camillia also signs its own packets, by the same rule as Meshtastic 2.8.1: every
broadcast it sends — channel messages, position, node info, telemetry, neighbor
info — carries a signature whenever the signed packet still fits in one radio
frame. Direct messages are not signed, because their encryption already proves
who sent them, and nothing is signed on a node's behalf when Camillia shares
someone else's node info.

Signing is on only when your node ID is derived from your public key
(**Node ID from public key** in Web Config, or a typed ID that happens to equal
it), which is how every 2.8.1 node numbers itself. A 2.8.1 node that does not
yet have your key accepts a signed node info only if the ID matches that hash,
and drops it otherwise, whatever its policy. So with the ID taken from the
radio's MAC, Camillia signs nothing and behaves exactly like a 2.7 node: every
2.7 and 2.8.1 node hears it, except a 2.8.1 node on **Strict**.

What that means against a stock 2.8.1 node: once it has learned your key, your
broadcasts show as signed, and on any of its three signature policies it treats
your traffic exactly as it treats another 2.8.1 node's. On the default
**Compatible** policy that changes nothing. **Strict**, which drops unsigned
packets, no longer drops your broadcasts. **Balanced**, having seen a node sign,
drops an unsigned broadcast from it that would have fit with a signature — so a
Camillia build from before this change should not share a node ID with one
after it, and switching **Node ID from public key** off again gives the node a
new ID rather than an unsigned old one. A 2.8.1
node also drops any packet whose signature fails outright, as Camillia does.

### Delivery proofs

When you acknowledge a direct message from a node whose key you hold, Camillia
adds a **delivery proof** to the acknowledgement, as Meshtastic 2.8.1 does. It is
eight bytes computed from the key the two of you share, so only you could have
produced it; the sender's app can then show the message as received by you,
rather than by anyone who sent an acknowledgement with your number on it.

It works the other way too. When a node acknowledges a direct message you sent
and includes a proof, Camillia checks it and writes the result to the serial log
under `[ackproof]` — `valid`, `INVALID`, or `malformed`. The proof is advisory,
on both firmwares: a missing or failed proof does not stop the message counting
as delivered, because a node that never learned your key cannot produce one, and
that is not something either of you can see from your end.

### Relaying traffic you cannot read

The **Rebroadcast** setting in web config decides what this node relays for
others. Three of its modes now treat packets this node cannot decrypt the way Meshtastic 2.8.1
does:

- **CORE_PORTNUMS_ONLY** relays them. It filters by what a packet is for, and
  that cannot be read from a packet nobody here can decrypt. Dropping them broke
  remote administration through any node in this mode — which is the default for
  the Router role. For packets it can read, it relays the same set Meshtastic
  does: text (plain and compressed), position, node info, routing, telemetry,
  admin, alerts, key verification, waypoints, store and forward (both kinds) and
  traceroute. Neighbor info and beacons are not relayed in this mode.
- **LOCAL_ONLY** and **KNOWN_ONLY** relay a direct message between two other
  nodes when this node knows at least one of them. Direct messages, remote
  administration and key verification all travel that way, and a relay that
  drops them cuts the two nodes either side off from each other. An unreadable
  broadcast, or a direct message between two nodes this one has never heard of,
  is still dropped: ignoring foreign meshes is what those modes are for.

In every mode, a direct message that its sender routed through a particular
relay is left to that relay, as Meshtastic does. Camillia relays one only when
it names no relay or names this node, and since Camillia keeps no routing table
of its own, a packet it does relay goes on with no relay named.

### Authenticated channels (AEAD)

Meshtastic 2.8.1 can encrypt a channel with **AES-CCM** instead of AES-CTR, so
that a packet altered in flight is rejected rather than decrypted into something
the sender never wrote. It is an experimental, per-channel switch (`use_aead`),
off by default, and Camillia supports it the same way.

- **Turning it on**: on the device, Config &rarr; Channels &rarr; pick a slot
  &rarr; **AEAD**, then **Save**. In Web Config, tick **AEAD** on the channel's
  row and save. In an exported config it is the channel's `use_aead: true` line.
  It is off unless you turn it on.
- **Every node on the channel has to turn it on.** An AEAD channel goes by a
  different channel hash from the same name and key without it, so the two never
  hear each other. That includes nodes on Meshtastic older than 2.8.1 and on older
  Camillia builds: they cannot join an AEAD channel at all, and stop hearing it
  the moment it is switched over.
- **Older nodes can still relay it** if their **Rebroadcast** mode is `ALL`. In
  any other mode a node before 2.8.1 drops what it cannot decrypt, so a mesh whose
  routers run older firmware can cut AEAD traffic off.
- **It needs a key.** Saving a channel with no encryption turns AEAD back off.
- **Messages get 12 bytes shorter.** Each packet carries a 12-byte authentication
  tag. A full-length text still fits, but there is less room left over.
- **Direct messages are unaffected.** They already use their own authenticated
  encryption, whatever the channel says.

Keep the primary channel off AEAD unless every node you talk to is on 2.8.1 or
later: node names and keys are announced there, and a node that cannot hear the
primary cannot learn them or send you a direct message. A secondary channel is
the safer place to try it.

### Traffic this node no longer relays

A packet whose header claims it has travelled *more* hops than it started with
is malformed, and Meshtastic 2.8 throws it away before decrypting it. Camillia
now drops the same packets instead of relaying them, so no airtime is spent
carrying a frame every 2.8 node in range will refuse.

One case in that rule is worth naming: firmware older than Meshtastic 2.3.0
never filled the field in at all, so its packets look the same and are dropped
too. If you are the only relay for a very old node, it loses you as a hop. That
is deliberate — 2.8 refuses those frames regardless, so relaying them only
reaches nodes in a mesh with no 2.8 node anywhere in it.

Dropped frames are logged under `[fwd]` with the sender and packet ID, so this
shows up as a line in the debug monitor rather than as traffic that quietly
stops moving.

### Frequency slots corrected in six regions

Your region and preset decide a frequency, by dividing the band into slots and
hashing the channel name to pick one. The slot count was being rounded down
where the band is not a whole number of channels wide; Meshtastic rounds to
nearest. Ours now does too.

Where the two disagreed, Camillia was tuning somewhere no stock Meshtastic node
was listening. Correcting it means **your node may move to a different frequency
on upgrade** — onto the one the rest of the mesh has been using all along.

Six regions are affected, and only at some presets: **ANZ 433**, **UA 433**,
**UA 868**, **PH 433**, **PH 868** and **KZ 433**. Everywhere else — US, EU 868,
CN, JP, ANZ, KR, TW, IN, NZ, TH, MY, SG, KZ 863, NP, BR and LORA 24 — the two
methods already agreed at every preset, so nothing moves.

The one to watch is **PH 868 on Long Fast**, the default preset, which moves from
868.125 MHz to 869.375 MHz. If you run a Camillia-only mesh in one of the six,
upgrade every node together: an upgraded node and a non-upgraded one will be on
different frequencies and will not hear each other.

### Two new regions

**EU 866** (865.6–867.6 MHz) and **EU Narrow 868** (869.4–869.65 MHz) are
selectable in Config and web config. They are the first regions that space and
pad their slots rather than packing them edge to edge: EU 866 gives four
channels at 865.7, 866.3, 866.9 and 867.5 MHz, and EU Narrow 868 is a single
pinned slot rather than a hashed one.

The amateur-radio regions Meshtastic 2.8 added are licensed-only: they appear
in the region pickers only while [licensed mode](#licensed-amateur-mode) is on.

### Licensed (amateur) mode

Licensed mode lets a licensed radio amateur run the node under amateur rules
instead of licence-free ISM rules, and join a Meshtastic ham mesh as a licensed
peer. It is off by default. Turn it on from **Licensed (ham) mode** on the
Config screen, or the **Licensed (Ham) Mode** section of web config. It is
**not available on the Cardputer** (`cardputer-cap`).

**You are responsible for holding a licence for the band you use. Camillia does
not verify your licence.** The hardware is designed for ISM bands, so check
that your antenna and RF front end suit the amateur band before you transmit
on it.

**Turning it on.** Enter a call sign (1 to 15 letters, digits or `/`; it is
uppercased, and an invalid or over-long one is rejected, never shortened), an
optional long-name suffix and a TX power, then choose Enable. A confirmation
lists what will change, and the device saves and reboots. In web config, tick
Licensed mode, fill in the call sign and save; changing the call sign later
also reboots.

**What changes while it is on:**

- **Identity.** Your long name becomes `CALL//suffix`, or just `CALL` with no
  suffix, capped at 24 bytes like any long name. Your short name is left as it
  was. NodeInfo marks you as licensed, and the header shows `HAM` and your call
  sign next to the clock.
- **No encryption.** Every channel's key is removed and stays empty; the key
  fields are disabled. A channel named `admin` is disabled (except the primary).
- **DMs** go as plaintext on the primary channel, signed, rather than PKI
  encrypted. Incoming PKI-encrypted packets are not decrypted.
- **Remote admin** is refused, since it needs PKI.
- **MQTT downlink** is refused: packets from the broker are dropped, so they
  are neither shown nor relayed onto the air.
- **Relaying** is local-only (rebroadcast mode LOCAL_ONLY, whatever the role).
  The node also never relays a packet it could not decode.
- **Licensed and unlicensed nodes are kept apart**, as upstream does. A
  NodeInfo whose licensed flag does not match yours is not stored, and traffic
  to or from a node known to be unlicensed is dropped, neither shown nor
  relayed. Nodes you know nothing about yet still pass.
- **Station ID.** NodeInfo goes out every 10 minutes, whatever the configured
  interval.
- **Power** is the licensed TX power you set, from 1 dBm up to the board's
  maximum. It is fixed on the device until you turn the mode off; web config
  can change it while licensed.
- **Mesh Beacon and chat server client are off.** Both send encrypted
  traffic, so neither transmits while licensed. Listening for beacons still
  works.
- **Ham regions.** The 70 cm regions (ITU1, ITU2 and ITU3) and 1.25 m (ITU2,
  220 to 225 MHz) become selectable, with the Narrow presets their band plan
  expects. The 2 m regions are known to the firmware but never offered: no
  current board's radio tunes below 150 MHz.

**Testing with N0CALL.** Licensed mode can be entered with the call sign
`N0CALL`. The node then runs licensed but its transmitter stays off, so you can
look around without putting anything on the air.

**Turning it off.** Choose Disable (or untick Licensed mode in web config); the
device confirms, saves and reboots. Keep in mind:

- **Channel keys do not come back.** Re-enter or re-import them yourself.
- **On a ham region**, the region moves back to the board's default and
  transmit stays off until you confirm. Use **Resume transmitting** in the
  Licensed (ham) mode popup, or tick Resume transmitting in web config and
  save.
- TX power is clamped back down to the region's limit.
- **Rebroadcast mode stays LOCAL_ONLY.** If you want the node to relay as
  before, set it back under Device, Rebroadcast in web config.

### Custom LoRa modem settings

The **Modem Preset** dropdown in Web Config's LoRa section has a **Custom** entry
below the Meshtastic presets. Pick it and four fields become live:

- **Bandwidth** — 62.5, 125, 250 or 500 kHz, plus 31.25 and 15.6 kHz on boards
  whose radio supports them (the M9 and Mesh Deck stop at 31.25). The LR1121
  variant of the Pager cannot go below 62.5 kHz, so that build lists neither.
- **Spreading Factor** — SF7 to SF12.
- **Coding Rate** — 4/5 to 4/8.
- **Frequency Slot** — `0` derives the frequency from your primary channel's
  name, exactly as a preset does. Any other value pins that slot number
  (1-based), which is how most local meshes on custom settings are described.
  A slot past the end of the band at your bandwidth resets to `0`, and a
  region's own pinned slot only applies while it fits.
  The readout shows the resulting frequency and how many slots the region has at
  your bandwidth — narrow bandwidths have far more of them (62.5 kHz over the US
  band is 416 slots).

Every node you want to talk to must match on all four, plus region and channel.
Custom settings are not compatible with the presets: nothing running Long Fast
will hear a 62.5 kHz mesh, by design.

An unnamed primary channel is called `Custom` while these settings are active,
which is the name Meshtastic hashes for the frequency slot in the same
situation. Switching back to a preset restores the preset's channel name; a
channel you renamed yourself is never touched.

In YAML these live under `config.lora` as `usePreset`, `bandwidth`,
`spreadFactor`, `codingRate` and `channelNum`, using Meshtastic's convention
that a bandwidth of `31` means 31.25 kHz and `62` means 62.5 kHz. A
`meshtastic --export-config` dump from a node on custom settings imports
directly.

Camillia's own exports also carry `customBandwidth`, `customSpreadFactor`,
`customCodingRate` and `customChannelNum`: the stored custom settings, written
even while a preset is in force, so a backup made on a preset still restores
the custom setup you would switch back to.

### Choosing a Wi-Fi network

The **Choose WiFi** action lists your configured network, an **AP** entry, then
up to **five remembered networks**, plus anything found by a scan — names only.
The CardputerZero has no Choose WiFi: it uses whatever network the system is
connected to, and the WiFi switch only decides whether Camillia uses it.

**Networks are remembered across reboots.** Joining a new one does not forget
the last: whichever network you were on moves into the remembered list, so you
can switch back from the picker without re-entering its password. The list holds
five besides the current network; when it is full the least recently added one
drops off. Press **D** on a row to forget it deliberately.

**The Cardputer keeps one network at a time.** It has no room for the remembered
list, so its picker holds the configured network and the AP entry only, and
joining a new network replaces the old one. A config imported from another board
keeps that file's active network and drops the rest.

The network you are actually connected to becomes the configured one — so a
reboot comes back to where you left off, not to whatever was configured first.
A network that fails to connect never displaces one that worked.

Web Config manages the same list under **Saved Networks**, in the **WiFi**
section of the Config tab, just below the SSID and Password of the active
network.
Each remembered network gets **Use** (switch to it, keeping the current one in
the list) and **Forget**, and there is a form to add one by name and password
without switching to it. Switching re-associates the radio, so a browser reading
the page over WiFi will lose the device until it joins the new network.

Saved Networks is not on the AP-mode Lite page — that mode serves the Config
pane only. Use the on-device picker when you are connected to the device's own
access point.

The CardputerZero has neither: its **WiFi** section names the network the
system is connected to, read-only, with no SSID or Password fields and no Saved
Networks. Join, switch and forget networks in the system's own network settings.

Every network travels with config export/import, under `wifi_networks:`. The one
currently in use is flagged `active: true`:

```yaml
wifi_networks:
  - ssid: HomeNet
    pass: homesecret
    active: true
  - ssid: Office
    pass: officepass
    active: false
```

`wifi_enabled` carries the WiFi master switch, so a restore turns WiFi (and with
it MQTT, which needs it) back on or off as the backup had it.

The top-level `wifi_ssid` / `wifi_pass` keys still name the active network too,
so an older build reading the file comes up on the right one and simply ignores
the list. On import, the entry marked `active` becomes the configured network
and the rest are remembered. A file with no `wifi_networks:` section at all — an
older export, or a `meshtastic --export-config` dump — leaves the remembered
list alone rather than clearing it.

The CardputerZero leaves `wifi_ssid`, `wifi_pass` and `wifi_networks` out of its
exports and skips them on import; if the file had any, the import result says
so. `wifi_enabled` is still exported and restored.

Note this means an exported config now carries **every** network password you
have saved, not just one. It was already a secret because of the channel keys
and identity key; this is one more reason to treat it like a password.

Selecting **AP** does not join a network: it brings up the device's own
`camillia-mt` access point, so Web Config stays reachable even when a network is
configured but out of range, or when you would rather connect to the device
directly. This choice persists across reboots, so a device left on **AP** keeps
hosting its own network until you pick a real one. While it is selected the
Wi-Fi row reads *AP mode*, and features that need an internet connection (time
sync, MQTT) stay offline.

**Choosing AP switches the two settings the mode needs.** Web Config is what
raises the access point, so it is turned on, and the status line comes back with
the address to browse to (`AP mode: 192.168.4.1`). The MQTT bridge is turned off
first — it dials out to a broker, there is no route to one from a device serving
its own network, and the two cannot run together in any case. Both are ordinary
settings afterwards: turning Web Config off again drops the access point with
it. With the master **WiFi** row off nothing can start, so the picker says
*enable WiFi first* and changes nothing.

![Config screen](screenshots/RiCa_screen_20260730_193743.png)

## Nodes screen

Nodes shows your favorite nodes, and any node you search for, with detail
fields including map position details.

- Open from the main screen (N on keyboard builds, Nodes bottom-nav button on Heltec)
- **The list shows only favorites** until you search. The title reads
  `Favorites (n)`. Favorite a node from its actions menu (A, or tap it) while it
  is in search results and it joins the favorites
- **Search** is the button at the top of the list (Space on keyboard builds). It
  opens a dialog with a text field, **Cancel** and **Search**. Type part of a long
  name, a short name or a node id (`!1a2b`) and press Search (or Enter); the list
  then shows every matching node, favorite or not, and the title reads
  `Nodes [what you typed] (matches)`. Archived nodes are included only while
  **Show Archived Nodes** is on. Searching for nothing just closes the dialog
- **While search results are shown the button reads Clear search.** Tap it, or
  press Space or Backspace, to return to the favorites. Every visit to the screen
  starts on the favorites
- **All**, the button above Search, lists every node at once (live, plus
  archived while **Show Archived Nodes** is on). The title reads
  `All nodes (n)`; Clear search returns to the favorites
- **Map**, the button above All, puts every node with a position on one
  full-screen map, zoomed to fit them all: a heat map on color screens, a dot
  per node on the T-Deck Pro. A pin marks this node. The GPS button (`H` or `C`
  on keyboard builds) centers on the pin at zoom `10`, and Space goes back to
  every node. With no position of its own there is no pin, and the button
  frames every node instead. Not on the Cardputer or the Heltec V4
- **Wildcards:** `*` matches any run of characters and `?` any one character.
  A query with a wildcard must match the whole name or id, so `mi*` finds names
  starting with "mi", `*base` names ending in "base", and `!1a2b*` ids starting
  with `1a2b`. Without a wildcard a query matches anywhere in the name, as before
- **The node list is on the left, the selected node's details on the right.** The
  list gets a real share of the width — about 45% — because its rows carry the
  node's **long name**, ellipsized when it does not fit. A node with no long name
  falls back to its short name, and one that was evicted while the screen is open
  falls back to its id, so rows never shift out from under the selection
- Favorites keep their `*` marker and still sort to the top
- Navigate rows with Up and Down input (T-Deck uses J/K, since it has no Up/Down buttons)
- **Enter moves the keys into the details panel** so you can scroll through the
  fields with the same Up/Down (and Page Up/Down) you were using on the list. The
  focused panel is the one with the bright border. The close key steps back out
  to the list; from the list it closes the screen
- **A opens the actions menu** for the selected node, from either panel. (It used
  to be Enter, which now focuses the details.)
- **Locate** in that menu shows where the node is — see [Locate](#locate)
- On the T-Lora Pager the wheel click toggles between the two panels, the same
  way it swaps panels on Config and DM
- Close with the device close key

**Cardputer keeps the original layout**: a narrow column of short names on the
right with the details taking the left. Four sections of aligned fields need
width for two columns and height for roughly seventeen rows, and 240x135 has
neither. Everything else on this screen — the selection, Enter for
details focus, A for actions, Space for Search — works there the same way.

It also lists **at most 50 nodes** rather than 250, because it is the one board
with no PSRAM to keep the table in. The list is otherwise identical; it just
turns over sooner on a busy mesh. See [Node management](#node-management).

**On Heltec**, drag either panel to scroll it; there is no focus to move because
there are no navigation keys. Tapping a node opens its actions menu, and the
USER button does the same thing for whichever node is selected.

### Node details

The detail panel is a set of aligned field tables under four headings —
**Identity**, **Link**, **Position**, **Telemetry** — rather than one wrapped
paragraph. Field names form a left column and values a right column, and the two
stay lined up no matter how long a value is: a value too wide for its column
ellipsizes on its own line instead of reflowing and dragging the rows out of
step.

- **Identity** — Name, Short, ID
- **Link** — Last heard, SNR, Hops, Channel
- **Position** — Lat, Lon, Alt
- **Telemetry** — Battery, Voltage, ChUtil, AirTx, Temp, Humidity, Pressure

Every field is always listed, and anything unknown reads `n/a`. That is
deliberate: a panel whose fields come and go with the selection jumps under the
cursor as you arrow down the list, and "this node has never reported a position"
is worth reading in its own right. Temperature and pressure follow the display
units setting (F/inHg or C/hPa).

The panel scrolls when the fields outrun it, and returns to the top each time
the selection changes. Press Enter on the list to move the navigation keys into
it. On the T-Lora Pager, whose screen is wide enough, the sections sit two
abreast.

This section describes every build except the Cardputer, which keeps the older
single-block detail text described above.

### Key changes

Camillia keeps the first public key it learns for each node (trust on first
use), as upstream Meshtastic does. If node info later arrives — over the radio
or MQTT — offering a **different** key for a node we already have a key for,
the old key stays in place and the new one is held as a pending **key change**.
The node's name and other details still update as usual. Without this, anyone
who can send a node info pretending to be another node could swap in their own
key, read your direct messages to that node, and send messages that appear to
come from it.

A pending key change shows up as:

- a short toast and a `[key]` line on the Live screen when it is first seen;
- a **!** in front of the node's name in the Nodes list;
- **Signed: ! KEY CHANGED** in the node detail panel (on the Cardputer, a
  warning line at the top of the detail text);
- a line under the newest message in that node's DM thread: *Key changed -
  review in Nodes. Messages still use the old key.*

To decide, select the node on the Nodes screen and open **Node Actions** (A,
or a tap). A **Key changed** dialog opens on top of the menu, naming the node,
showing the first bytes of the new key and whether it came signed by that new
key. A signature by the new key only proves the sender holds that key, not
that it is the node it claims to be.

- **Accept new key** (**A**) replaces the stored key. Do this only if you know
  the owner reset or reflashed their device. The node's **Signed** state starts
  over, as with any key change.
- **Reject** (**R**) keeps the old key and drops the offered one. That same key
  is not raised again until the device reboots.
- The modal close key, Backspace, or a tap outside the dialog answers neither;
  the change stays pending and the dialog comes back next time you open Node
  Actions for that node.
- Your answer applies only to the key the dialog showed. If the node offers yet
  another key while the dialog is open, the dialog closes and a *Key changed
  again - review* toast appears; open Node Actions again to see the key that is
  now pending.

Up/Down (or the wheel/trackball) moves between the two buttons and Enter (or a
wheel/trackball click) presses the highlighted one; **Reject** is highlighted
first. On the touch-only Heltec build, tap the button; the USER button does
nothing while this dialog is up.

Until you accept, direct messages to the node keep using the old key, so only
the node you originally knew can read them. A node that has really been
reflashed cannot decrypt them, nor can you decrypt its new messages, until you
accept. Pending key changes are held in memory only (up to eight at a time,
the oldest dropped first) and are forgotten on reboot; a node whose key really
changed sends its node info again and raises it again.

The pin also survives the node being pushed out of a full node list. The keys
of the last 32 nodes evicted that way are kept in memory, so when such a node
is heard again its old key is put back: the same key is accepted quietly, and a
different one is raised as a key change rather than trusted as new. Deleting a
node yourself, or clearing the node list, forgets its key. This memory does not
survive a reboot, and the node archive is not consulted.

### Locate

The node actions menu has a **(L)ocate** row. With a healthy Wi-Fi connection,
it opens a live OpenStreetMap view at zoom `13` with the selected node centered
under the pin.

- **A node with no position greys the row out.** It stays visible in its usual
  place rather than disappearing, so the menu does not reshuffle from node to
  node. Pressing L or Enter on it does nothing
- Pan continuously in any direction. Longitude wraps at the antimeridian, so
  the view is not limited by a state, country, or previously downloaded area
- Zoom from `2` through `19`; the numeric value appears between the `+` and `-`
  controls. The center point stays fixed while changing zoom
- The GPS button recenters the selected node at the current zoom. Space resets
  both center and zoom to the initial zoom `13` view
- On keyboard builds, `H` or `C` recenters the selected node at the current zoom
- Locate uses cached `z/x/y` tiles first. Missing tiles remain gaps offline; with
  internet access they are downloaded, displayed, and saved for later
- It fills the whole screen. Close it with the device close key or Enter; on
  touch-only boards, the X in its top-right corner
- **Not available on the Cardputer or the Heltec V4.** Neither has the memory to
  decode a map — the Cardputer has no PSRAM at all, and the Heltec shares 2 MB
  with everything else. The row and live-map worker are compiled out entirely
  on both. See [MAPS.md](MAPS.md)

### Terrain line of sight (LOS)

A separate action on the same menu, and a different question: not *where* a node
is, but whether the ground between you and it is likely to block the path. It
samples the elevation profile along the great circle, adds earth curvature, and
reports **LINE OF SIGHT**, **MARGINAL (Fresnel)** or **NO LINE OF SIGHT** with a
cross-section showing where the tightest point is.

It needs an elevation proxy on your network — the firmware has no TLS client and
every elevation API is HTTPS-only. **See [LOS.md](LOS.md)** for the setup, which
is one small script and one Web Config field.

**See [MAPS.md](MAPS.md)** for network requirements, controls, and current
limitations. The pre-download controls still present in Web Config are legacy;
the live Locate viewport does not consume those files while the cache design is
being revisited.

### Searching nodes

- The list shows favorites only. **Search** (the button above the list, or Space
  on keyboard builds) opens a dialog with a text field, Cancel and Search
- Matching is case-insensitive on the long name, short name and node id
  (`!1a2b3c4d`). Archived nodes are searched only while Show Archived Nodes is on
- `*` (any run) and `?` (any one character) are wildcards; a query containing
  one must match the whole field (`mi*`, `*base`, `!1a2b*`). `*` alone is what
  the **All** button searches for
- **All**, above Search, shows every node; the header reads `All nodes (n)`
- Search (or Enter) shows the matches; Cancel (or the close key) leaves the list
  as it was. The header reads `Nodes [text] (matches)`
- Up/Down, Enter and A work on the results as they do on the favorites
- On keyboard builds the screen opens with the cursor on the first node. Up from
  the first node (or from an empty list) moves the cursor onto the Search /
  Clear search button, Up again onto All, Down walks back, and Enter presses
  the button
- The button reads **Clear search** while results are shown. It, Space, or
  Backspace from the list returns to the favorites. The hint line names whichever
  keys are live

![Node details screen](screenshots/RiCa_screen_20260730_194331.png)

## Direct Messages

Direct messaging:

- Open from the main screen (D on keyboard builds, DM bottom-nav button on Heltec)
- Wherever the chat's channel list is a drawer (every board but the T-Lora
  Pager and the large-panel P4 in landscape), the conversations are one too: the
  screen opens on the most recent conversation, full width, with its peer named
  in the header, and the list slides in from the left over the messages. It
  opens the way the channel list does — **C** (**H** on the Cardputer), the DM
  button again on the M9, or on touch a tap on the name in the header or a swipe
  in from the left edge. Picking a conversation (Enter, or a tap) slides it away
  again; a tap outside it, or C/H again, closes it. With no conversations yet it
  opens on the list, at New DM
- The Pager and the large-panel P4 in landscape keep the two panels side by side
- Pressing Enter on New DM opens node picker
- Enter on a conversation focuses the message panel (it stops there — Enter never
  opens compose). On the drawer boards that is the list sliding away; Backspace
  (T-Deck, T-Deck Pro) brings it back
- Space opens compose for the focused DM (Space replaced Enter for new messages)
- DM messages honor the Bubbles chat style: your messages are right-aligned in
  the accent/ack color, the other node's are left-aligned in their node color
- If the node has a pending key change, the thread ends with *Key changed -
  review in Nodes*. Messages keep using the old key until you accept the new
  one — see [Key changes](#key-changes)

![Node actions](screenshots/RiCa_screen_20260730_194240.png)
![Message view](screenshots/RiCa_screen_20260730_194306.png)

Delete behavior:
- Every keyboard build: D on the selected conversation opens a **Delete
  conversation?** dialog naming the peer and warning that the message history
  goes with it. Y or Enter confirms, N or the modal close key cancels, and the
  dialog swallows every other key while it is up. D does nothing on the New DM
  row, or while the message panel has focus (on the drawer boards: while the
  list is closed)
- Heltec touch build: long-press a conversation row for 3 seconds to raise the
  same dialog; tap (Y)es or (N)o, or tap outside it to cancel
- Deleting removes the conversation and its stored history, and cannot be
  undone. The list re-renders with the New DM row selected

## Help screen

Help explains shortcuts and transport symbols.

- Heltec: open from the bottom Help nav button
- While Help is open, D, C, N, and L jump directly into those screens

## Compose behavior

- Enter sends
- Space types a space — the Space shortcut only opens compose from the chat/DM
  screens, never while you are typing in the compose box
- Backspace deletes a character
- Cardputer: Esc closes compose
- T-Deck and T-Lora Pager: Backspace on empty compose closes
- Heltec: use on-screen controls to close compose

## Device controls

### LilyGo T-Deck (tdeck)

Primary usage is touch plus keyboard shortcuts.

- Use touch for UI buttons; tap the channel name at the top of the chat screen,
  or swipe in from its left edge, for the [channel list](#channel-list)
- Tap and hold a chat message to open Message Actions
- D, N, L open main modals and F opens Config; A opens Channel Actions
- C on the chat screen opens the channel list
- Space opens compose or reply compose; Enter moves the cursor into the channel's messages,
  and Enter again opens Message Actions for the highlighted message
- Optional Vim-style helpers in navigation views: J maps to Up and K maps to Down
- Modal close key: Backspace (Esc also works)

### LilyGo T-Lora Pager TFT (tlora-pager-tft)

Primary usage is wheel plus keyboard.

- Wheel Up and Down on chat switches channels
- Wheel Click enters/exits row cursor mode
- In row cursor mode, Wheel Up and Down moves selected chat row
- Backspace exits row cursor mode
- Space opens compose or reply compose; Enter moves the cursor into the channel's messages,
  and Enter again opens Message Actions for the highlighted message
- H opens the home dashboard; C on the chat screen toggles the channel selector
- Config modal: Wheel Click swaps focus between action list and info panel
- DM modal: Wheel Click swaps focus between conversation list and message list
- Modal close key: Backspace (Esc also works)

### M5Stack Cardputer + Cap LoRa/GPS (cardputer-cap)

Primary usage is keyboard.

- Channel switch: comma for previous, slash for next
- Navigation: semicolon and period act as Up and Down in list views
- Arrow keys map to the same directional actions
- H opens and closes the [channel list](#channel-list)
- Escape closes modals and exits chat focus mode
- Space (or Fn+Enter) opens compose; Enter confirms selected actions and moves the cursor into the channel's messages,
  and Enter again opens Message Actions for the highlighted message
- D is the DM delete trigger

### M5Stack CardputerZero (Linux app)

Primary usage is keyboard, as on the Cardputer above, plus Esc twice for Home,
Esc held 3 s to quit to the launcher, and the number row as shortcut keys
outside text entry. See
[its shortcuts](#m5stack-cardputerzero-linux-app).

### Nicolai Electronics Tanmatsu (tanmatsu)

Primary usage is keyboard: F1–F6 open the navigation bar's screens, and the
arrow keys drive the channel panel. See
[its shortcuts](#nicolai-electronics-tanmatsu-tanmatsu).

### Heltec WiFi LoRa 32 V4 + TFT expansion (heltec-v4)

Primary usage is touch.

- **Landscape or portrait is a setting, not a build.** Config → **Orientation**
  opens a picker listing **Landscape**, **Portrait** and **Portrait 180**, with
  the one in force marked *(current)*. Choosing any other asks to confirm and
  then reboots, because the panel rotation is fixed when the display comes up;
  choosing the current one just closes. A fresh device is landscape.
  The two portraits are a half turn apart: which one you want depends on where
  the cable leaves the case and which hand is holding it, so it is a choice
  rather than something the firmware picks. Web Config → **Orientation** offers
  the same three as a dropdown.
  There is no separate vertical firmware or build target any more; a unit
  coming off the old vertical build is reflashed with `heltec-v4` once
- The **Wio Tracker L2** has the same setting, in both Config → **Orientation**
  and Web Config → **Orientation**. It shares this board's 240x320 panel, so
  both shapes lay out identically; only the rotation values differ, because the
  Wio's panel carries its own rotation offset. There is no seeded
  `wio-tracker-l2-vertical` target — the setting is the only route
- The **T-Display P4** uses the same Config and Web Config selectors. Its native
  568x1232 portrait orientation is the first-boot default; choosing Landscape
  rotates the panel and GT9895 touch together after the required reboot
- Bottom touch nav provides Home, Chat, DM, Nodes, Tools, Config, and Help, in that
  order left to right
- **An unread DM lights the nav bar's DM icon**, which blinks amber until you
  open it. Boards that can turn the bar off fall back to a small envelope in the
  footer when it is off; here the bar is not optional, so the alert always sits
  on the button that answers it
- Actions is not in the nav. On the chat screen it shares the strip under the
  conversation with New Message, one third and two thirds respectively; no other
  screen offers it, since there is no conversation there for it to act on
- **The USER button is the Enter key's stand-in, and it always does what a tap
  on that screen does**: compose on the chat screen, run the highlighted row on
  Config, open a node's actions on Nodes, run the highlighted entry in an
  actions menu, send the highlighted emoji in the tray, start the DM in the New
  DM picker, mute in Channel Actions
- Use on-screen touch lists and buttons inside each modal
- Tapping a Config row runs that action; tapping a node on the Nodes screen
  opens its node actions
- **Every popup that a keyboard build closes with Backspace has an X in its
  top-right corner here instead** — the same button, in the same place, on
  every one of them: Channels, Device Info, Action Result, Release Notes,
  Bluetooth Keyboard, the emoji tray, Channel Actions, the Live Filter picker,
  Locate, Line of Sight, the traceroute progress popup, the New DM node picker
  and the hidden system-stats screen. The full-screen tools — the SNR/RSSI and
  Channel Utilization charts, Beacons, Discovery and the MQTT monitor — put the
  same X at the right end of their header bar, with their own actions to its
  left. Where a popup also dismissed on a tap outside it, that still works
- **Tools and Help are screens, not popups.** Both own a cell on the nav bar, so
  both carry the bar with their own cell lit, and every other cell still works
  from inside them. Tools used to be a picker on a dimming backdrop: the bar
  behind it was greyed out and a tap aimed at Nodes only closed Tools. That
  backdrop is gone, and with it tap-outside-to-close — Tools now closes the way
  Nodes and Config do, by the corner X, the close key, Home, or a second tap on
  the wrench. Help closes the same ways, plus a second tap on the ?
- **Every popup that stages a value before committing has a Cancel/Save row**,
  in the same place and the same shape — the Brightness, Battery Trim, Location
  Precision and Light Timeout sliders, Notification Sound (whose commit reads
  **Apply**), Channel Edit and Time & Date. On a keyboard build Enter commits
  and Backspace cancels; with neither key, the buttons are how you say which
  you meant. A tap outside is still a cancel everywhere
- The full-screen views — Config, DM, Nodes, Live — are closed by tapping their
  own button in the bottom nav, which is lit while you are on them. Their
  legends say so rather than naming a key

### Elecrow ThinkNode M9 (m9)

Primary usage is keyboard plus the d-pad and the dedicated function row.

- Dedicated buttons open Chat, Home (the dashboard), DMs, Tools and Map from
  anywhere; Chat pressed on the chat screen opens the
  [channel list](#channel-list), which slides in from the left
- Holding the d-pad centre sleeps the screen — or raises the lock screen, which
  a held centre then unlocks. A centre tap never reaches the UI; it only brings
  the lock screen up. See [Lock screen](#lock-screen)
- D-pad Up/Down navigates, Left/Right switches channels or hops columns —
  except in the New Message box, where the d-pad moves the text cursor
  (Left/Right by a character, Up/Down by a line), and on the Brightness screen,
  where Up/Down moves between the two sliders and Left/Right sets the level
- Sweep/Scan Settings and MQTT Scan Settings work the same way as Brightness:
  Up/Down moves between the duration slider and the save checkbox (the focused
  one is outlined), Left/Right moves the slider or ticks the box, and Enter
  starts the run
- In Node Actions and Message Actions the d-pad moves across the buttons as
  they are laid out: Up/Down between rows, Left/Right between the two columns.
  In Message Actions, Up from the top row reaches the reaction strip, where
  Left/Right walks the reactions and Down drops back into the column below
- H opens the home dashboard, C the chat screen (again for the
  [channel list](#channel-list)), F the configuration screen. D, N and L are unchanged — Direct
  Messages, Nodes and Tools
- Space opens compose or reply compose; Enter moves the cursor into the
  channel's messages, and Enter again opens Message Actions for the highlighted
  message
- Modal close key: Back
- The controller resolves Shift/Sym/Alt itself, so printable keys arrive already
  cased — there is no separate symbol tray on this board

## Close key summary

- Cardputer label: Esc
- T-Deck and T-Lora Pager label: Bksp
- M9 label: Bksp (the Back key)
- Heltec touch: use on-screen navigation and close controls

Esc is accepted as a close key in most keyboard flows.
