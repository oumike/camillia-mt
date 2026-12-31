### New
- Quick settings: a panel of five icon tiles slides down from the top of the screen. The defaults are WiFi, Bluetooth keyboard, GPS, Web Config and MQTT, and a board without one of these shows another setting in its place.
- Open Quick settings by swiping down from the top edge on touchscreens, or from Tools → **Quick Settings** on any board.
- Quick settings keys: **Alt+Q** (T-Deck, Mesh Deck, Cardputer, Tanmatsu), **F6** (T-Display P4 keyboard, Tanmatsu), **6** (CardputerZero), **Symbol+Space** (T-Lora Pager) and the **Map** button (ThinkNode M9).
- Tap a Quick settings tile, or select it and press Enter, to switch it. Settings that ask for confirmation in Config, such as MQTT, still ask first.
- Long-press a Quick settings tile, or press **R**, to replace it with another on/off setting your board supports. Your choice is kept across reboots.
- A Chat Server tile can be added to Quick settings to check for missed messages on demand.
- Your Quick settings tiles are included in the YAML config as `quickToggles`. Existing configs load with the default tiles, and no migration is needed.

### Changed
- Direct messages now live in the channel list and open in the chat view, with the other person's name in the header. The list shows Global, then your DMs (favorites first, then most recent), then the channels, then **New DM...** to start a conversation.
- The separate DM screen is gone, and **D** and **Alt+D** no longer open anything.
- To delete a DM conversation, open it, choose **Actions** (**A** on keyboards), then **Delete conversation**.
- The Chats icon in the navigation bar now signals unread DMs as well as unread channel messages. On the T-Deck Pro it stays lit instead of blinking.
- T-Display P4 keyboard and Tanmatsu: the function keys after Chat moved one to the left, so **F3** is Nodes, **F4** is Tools and **F5** is Config.
- CardputerZero: the number keys after Chat moved one to the left, so **3** is Nodes, **4** is Tools and **5** is Config.
- ThinkNode M9: the **Map** button opens Quick settings instead of Nodes, and the key below Home now opens Nodes.
- T-Lora Pager: the wheel steps through DMs as well as channels, and the channel panel keeps the active conversation in view.

### Fixed
- Touch boards: the on-screen keyboard now spans the full screen width in text pop-ups such as WiFi password, MQTT server, channel name and key, and node name. It was previously squeezed into a small card and nearly unusable on the T-Display P4 in portrait.

Pull request: #204
