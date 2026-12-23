### New
- Mesh Deck: supports the Attaky LoRa Pager and LoRa Pager 1W expansions, detected automatically at boot. Units with the LoRa Junior work as before.
- Mesh Deck with a Pager: the buzzer plays alert sounds and the splash melody, and their settings appear on the device and in Web Config.
- Mesh Deck with a Pager: the vibration motor works, and the Vibration setting appears.
- Mesh Deck with a Pager: the microSD slot works. Insert the card before turning the device on. With a card in, files are stored on it instead of internal storage, and Device Info shows the card type, size and speed. Without a card, files stay in internal storage.
- Mesh Deck with a Pager and a microSD card: node archive settings appear and the archive is saved to the card. Web Config offers Export Config to SD Card and refuses the export when no card is mounted.
- Mesh Deck: new **LoRa Module: Pager / Pager 1W** setting on the device and in Web Config. On a Pager 1W, set it to Pager 1W so every TX power shown matches what leaves the antenna (about 8 dB above the radio setting). Config backups save it as `pagerModule`.
- Mesh Deck with a Pager 1W: new **High Power: On / Off** setting on the device and in Web Config. On, the default, allows full output. Off holds the 1W to the standard Pager's 22 dBm for longer battery life and less heat, and lowers any higher TX power to 22 dBm. Config backups save it as `pagerHighPower`.
- Mesh Deck: some microSD cards block the Pager's radio. When that happens the chat shows "[radio] no reply: this microSD card blocks the radio, remove it". Use a different card.
- Nodes screen: L now selects the All filter, and the hint reads "Space=Search  M=Map  L=All". * still works. Useful on Attaky keyboards, where * is only on the symbol table. Applies to all boards with a keyboard.

Pull request: #192
