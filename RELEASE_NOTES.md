### New
- **Global channel**: an internet-only chat room shared by every Camillia node, wherever it is. It appears at the top of the channel list and is on by default whenever Wi-Fi is on and connected. It never uses LoRa. Nothing heard on Global goes out on the radio, and nothing from your mesh or your own MQTT broker is sent to Global. Your own MQTT settings, broker and channels keep working as before. Available on all boards except the Cardputer ADV. The CardputerZero desktop chat app does not show it yet.
- Global needs internet but not the MQTT Bridge setting. Without internet, the channel is read-only and sends are refused with "Offline: Global needs internet".
- People on Global show up in the node list and on the map like any other node. Your node announces itself on Global when it connects, then again at the nodeinfo interval.
- When someone new is first heard on Global, the chat shows "<Long Name> has joined the chat." This line only appears on your device: it is never sent, and it does not count as unread or trigger a notification.
- Direct messages to someone you only know from Global are end-to-end encrypted and sent over the internet. Someone you can also hear on the radio is still messaged over LoRa. In licensed (ham) mode, Global chat stays on but DMs always go over LoRa.
- Global's Actions screen has four options: Mute, Join messages (key J), Location and Disable. Location shares your position over the internet only, at reduced precision, and also needs Share Location turned on. To turn Global back on (or off), use Config > Channels & Security > Global Channel, or the Global channel options in the MQTT section of Web Config. Saving them in Web Config reboots the device.
- Global chat history is saved across reboots, like the other channels'. It is stored in a new file under `/camillia/channels/`, which older firmware ignores.
- Chinese (Simplified) text now appears in messages, node names, channel previews and sender names instead of empty boxes. This covers the 3,755 most common characters plus Chinese punctuation. Available on T-Deck/T-Deck Plus, T-Deck Pro, T-LoRa Pager, Heltec V4/R8, Mesh-Deck, ThinkNode M9, Wio Tracker L2 and CrowPanel 3.5"/5". Not on P4-AMOLED, Tanmatsu, Cardputer or CardputerZero. Firmware images are about 1.1 MB larger.

### Changed
- The saved config adds four Global settings, and older configs load with their defaults: Global on, join messages on, mute off, location off. The YAML export adds `global_enabled`, `global_mute`, `global_share_location` and `global_join_messages` under `mqtt`.
- "Ignore MQTT Packets" does not apply to Global.
- While Global is on, your own MQTT broker ignores Global's topics under the Global root, including its encrypted DMs.
- The display library is updated to LovyanGFX 1.2.35 on T-Deck, T-Deck Pro, T-LoRa Pager, Heltec V4/R8, Mesh-Deck, ThinkNode M9 and CrowPanel 3.5". The Cardputer ADV moves to M5GFX 0.2.36.

### Fixed
- ThinkNode M9: keys typed while the device is busy are no longer lost, for example right after sending a message.
- ThinkNode M9: fast double letters, such as the "ll" in "hello", now register instead of being dropped as key bounce.

Pull request: #188
