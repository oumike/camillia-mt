### Changed
- Compatible with Meshtastic 2.8.4: Camillia now handles packets the same way upstream does where the two used to differ.
- Packets whose signature doesn't match the key this device holds for the sender are now passed on to the rest of the mesh instead of dropped, so nodes with the right key can still get them. These packets are not shown on this device and get no acknowledgement or MQTT uplink.
- In the Client Base role, the device relays less. Fill-in relaying now only covers favorited client nodes heard directly over radio, and skips favorited routers, other base stations and nodes heard over MQTT. A favorite that already relayed a copy of the packet counts as covered, and favorited routers no longer get the early relay slot.
- If a direct message to this device can't be decrypted, it replies as Meshtastic 2.8.4 does. It reports an unknown key only when it holds no key for the sender, reports a key mismatch when the key it holds didn't work, and stays silent for channel messages it has no key for.
- If a node you message replies that it doesn't have your key, your device now sends it your node info so the next try can be decrypted.
- Received radio frames without an error check (CRC) are now dropped as noise. Every Meshtastic sender includes one.

### Fixed
- Telemetry requests, for example from the iOS app, no longer reset a node's battery and sensor readings to zero.
- Attaky Mesh Deck: in the channel drawer, the arrow keys now move only the cursor, Enter switches channel and closes the drawer, and Esc closes it without switching. Before, every arrow press switched channel, which made the drawer slow and left the cursor and current channel looking swapped.
- Importing a config now restores the vibration style (T-Display P4, Attaky Mesh Deck) and the pager module and high-power settings (Attaky Mesh Deck). Before, vibration came back as Pulse, a 1W pager module as standard and high power as off.

Pull request: #201
