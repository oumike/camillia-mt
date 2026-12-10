### New
- CardputerZero: a new native desktop app, `camillia-gtk`, replaces the old LVGL desktop window on the Raspberry Pi desktop. It works on the same messages, nodes and settings as the Zero's own screen, and it is much lighter: 5 MB where the old window was 53 MB.
- CardputerZero desktop app: there are three views, switched in the header bar or with Ctrl+1, Ctrl+2 and Ctrl+3: Home, Chats and Nodes. The window opens on Home, Ctrl+Q quits, and Ctrl+N starts a new conversation.
- CardputerZero desktop app: Home is a dashboard. It shows the date, the GPS, network and battery status, this node's name, clock and role, and the current weather. It also has the Channel Util and SNR / RSSI charts, the nodes heard most recently and longest ago, and up to three unread messages. Click any of them to open it.
- CardputerZero desktop app: Chats lists the channels and direct messages in a sidebar with unread counts. Conversations show day headers, sender colours, replies, reactions, clickable links, decoded MECP and delivery marks. The composer sends text, replies and reactions, asks before sending a MAYDAY, counts bytes and keeps a draft for each channel.
- CardputerZero desktop app: Nodes is a sortable, searchable table of nodes, with the selected node's link, position and telemetry shown beside it. From a node you can:
  - message it, favourite it, ignore it or delete it
  - request its node info or position
  - run a traceroute and see the path both ways, with each hop's SNR
  - share it with nodes in range
  - review a changed encryption key
  - see it on a map, or check the line of sight to it
  - administer it remotely
- CardputerZero desktop app: with Show Archived Nodes turned on, archived nodes appear dimmed after the live ones and can be restored to the node list.
- CardputerZero desktop app: Preferences (Ctrl+comma) has eight pages: Radio & Identity, Channels, Location, Mesh Services, MQTT, Web Config, Display and Data. They include licensed (ham) mode, a channel editor, community presets, mesh beacon settings, config export and import, Clear Messages/Nodes and Factory Reset. Most changes take effect at once; changes that need a restart ask first.
- CardputerZero desktop app: the header bar's menu has the Tools screen's tools, each in its own window: Check Chat Server, Announce, MECP messages and beacons, Live Feed, SNR / RSSI and Channel Use charts, Discovery sweeps and preset scans, Node Map, Beacons, Weather and MQTT Monitor.
- CardputerZero desktop app: Node Map shows every node with a position on an OpenStreetMap heat map. It uses the same tile cache as the Zero's screen.
- CardputerZero desktop app: when the window is in the background, incoming messages appear as desktop notifications. A MAYDAY stays on screen until it is dismissed. Notifications can be turned off under Preferences → Display.
- CardputerZero desktop app: the window uses Camillia's own themes, chosen under Preferences → Display → Theme. A theme picked on the Zero or in web config shows here too.
- CardputerZero desktop app: below about 640 px wide, the chat list folds into a drop-down behind a # button and the view buttons become icons.
- CardputerZero desktop app: on first start, a setup dialog asks for the node's names, region and role, or offers to import a saved config, before anything else. Quit postpones it to the next start. An install that is already set up is not asked.
- CardputerZero desktop app: serves the web config page on port 18765. Its remote admin terminal shares one session with the app's Remote Admin window.
- CardputerZero desktop app: the MQTT bridge connects to the broker.

### Changed
- CardputerZero: the Pi desktop's Internet menu entry now opens `camillia-gtk`. `camillia-desktop` is no longer installed; a `camillia-desktop` link to the new app takes its place, so menu entries copied by earlier versions still work. The Zero's own screen still runs the LVGL app.
- CardputerZero: the taskbar now shows Camillia's icon for the desktop app's window.
- CardputerZero: the .deb now depends on the GTK 3 and gtkmm libraries instead of SDL2, and installs about half as much as before. `apt install ./<deb>` brings in these libraries; a bare `dpkg -i` does not, and `install.sh` does not check for them.
- CardputerZero desktop app: web config is on from the first start with no login, as on the device. Anyone on the network can open it on port 18765 until it turns itself off after 10 minutes unused. Login can be turned on under Preferences → Web Config or on the page itself.
- CardputerZero desktop app: web config still shows the LVGL screens' display, font size and chat colour settings, which do nothing in the desktop app. The theme setting does apply. Most saves from web config restart Camillia, as they restart the device.
- All boards: the mesh engine has been reorganised internally. Receiving, sending, ACKs and saving settings are meant to behave exactly as before.

### Fixed
- CardputerZero: when a settings write fails because the data folder is full or unwritable, the setting is no longer kept as if it were saved. Only then is there a difference: the save reports that it failed and can be tried again, instead of seeming to succeed and losing the change at the next restart. This applies to all three Linux apps.
- All boards: a PKI direct message that arrives over the MQTT downlink now shows in the conversation straight away.

Pull request: #181
