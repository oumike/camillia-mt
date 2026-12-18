### New
- New Display setting, **On-screen Buttons: Show / Keyboard only**. Keyboard only hides the action-button rows while a keyboard is connected. This covers a built-in keyboard, a plugged-in keyboard module or a Bluetooth keyboard. The hidden rows are Actions / New Message in chat, Map / All / Search on Nodes, and the buttons on the Live, Beacons and MQTT monitor tools. The lists use the freed space. With no keyboard connected, the buttons always show. Changes apply immediately, with no reboot.
- The On-screen Buttons setting works on LilyGo T-Display P4, Attaky Mesh Deck, Heltec V4 with the expansion, Seeed Wio Tracker L2, Elecrow CrowPanel Advance 3.5 and the CardputerZero desktop build. Other boards show it greyed out with "No on-screen buttons on this device".
- The On-screen Buttons setting is also on the web config page and in YAML config import and export (`onScreenButtons: show` or `keyboard`).
- Nodes screen keys on all boards: **M** opens the Map and **\*** shows All nodes. Space still opens Search.

### Changed
- When the on-screen buttons are hidden, the Nodes keyboard cursor no longer stops on the hidden Map / All / Search buttons. The hint line at the bottom lists their keys instead.
- On the Live tool, the C key clears the list without asking first, unlike the Clear button. When the buttons are hidden, the C key is the only way to clear the list.
- The text for the On-screen Buttons setting and the new Nodes hint is English-only for now. Translations will follow.

Pull request: #186
