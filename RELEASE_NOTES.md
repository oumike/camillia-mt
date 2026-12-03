### Changed
- Relayed text messages, and direct messages this node can't decrypt, now go out more often on quiet meshes. A queued relay now waits until it hears two other nodes repeat the message before cancelling, instead of one. On a busy mesh it still cancels after the first. A mesh counts as busy when channel use is above 10%, this node's own transmit time is above 4%, or it has more than ten direct neighbours.
- In the CLIENT_BASE role, when a favourite's packet comes straight from that favourite, the node relays it early, ahead of ordinary relays.
- In the CLIENT_BASE role, the node no longer always drops its relay of a broadcast when it hears another node repeat it. If a favourite it hears directly might have missed that repeat, it relays the broadcast late instead.
- The node now checks recently heard direct neighbours first when working out which node relayed a packet. A favourite or router relay now keeps its free hop more reliably.
- Admin requests sent to this node over the mesh are now refused with a "not authorized" error instead of being acknowledged.
- A pinned frequency slot that doesn't exist at the current bandwidth now resets to slot 0 instead of moving to the last slot. This applies on the device and in web config.
- A region's built-in frequency slot is now used only when it exists at the current bandwidth. Otherwise the slot is picked from the channel name, as on stock Meshtastic nodes.

### Fixed
- Position broadcasts no longer report an altitude of 0 m when the altitude is unknown. A GPS altitude is now sent only if it is less than 5 seconds old.
- Fixed watchdog reboots and reboot loops after light sleep. They happened when the radio, trackball or touch interrupt kept firing after waking.
- On short screens, including the Elecrow ThinkNode M9, the Tools screen now scrolls. Before, its hint line was hidden under the header and the bottom buttons ran under the nav bar. Moving through the tools keeps the selected one on screen.

Pull request: #171


### Update (v6.15.1)
### Fixed
- When device storage is full, first-boot setup now shows a "storage full" message instead of rebooting, which had sent the device back into setup on every boot. Devices installed through Launcher have hit this most, because they share storage with Launcher and its other apps.
- When device storage is full, saving on the web configuration page or in web setup now shows a "storage full" message instead of rebooting. Before, the device restarted on its old settings and the changes were lost.
