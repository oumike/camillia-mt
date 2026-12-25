### New
- **Chat server picker.** Config → Mesh Services → Chat Server Node now gives you four choices: Find new servers, Use previous servers, Clear known servers and Cancel. Before, activating the row only cleared the server. This is on all boards.
- **Find new servers.** The node listens for 30 seconds and shows a countdown you can cancel. It then lists every chat server it heard by name and hop count, or shows "None heard". Below the list you see the selected server's node id, short name, hops, signal (RSSI/SNR) and which of your channels it shares. You can't pick a server that shares none of your channels. On the T-Deck Pro the countdown redraws every 5 seconds. On the Cardputer the layout is compact so everything fits.
- **Use previous servers.** Pick from the last 8 chat servers this node has used, newest first.
- **Clear known servers.** This empties the list of previous servers, including the server in use. A server goes back on the list when you pick it or the node switches to it.
- **Automatic Find Chat Server.** This new setting is Off by default. You can also set it with a checkbox in web config under Modules → Chat Server. When a catch-up gets no answer at all from the current chat server, the node searches for 30 seconds and switches to the first other server that shares one of your channels. The live feed shows "not answering, switched to …" or "no other server found".
- Config backups (config.yaml) now include the Automatic Find setting (`chatServer: autoFind`) and the list of previous servers (`chatServer: known`). Restoring an older backup that doesn't have them leaves your current values unchanged.

### Changed
- If Automatic Find is on, it can now replace a chat server you set by hand. Before, a server set by hand was never replaced.
- The Chat Server Node and Automatic Find Chat Server rows can't be used while Chat Server mode is Off ("Turn Chat Server on first") or in licensed mode.
- A catch-up now counts as failed only when the chat server answered nothing at all, and the node asks again once before giving up. Because of this, "Can't reach chat server" may appear a little later than before.
- Saved settings use slightly more storage to hold the list of previous servers. Existing settings carry over unchanged. On devices with a very full node database, check that settings still save after updating.
- A search can now list several chat servers at once when the servers run the latest camillia-chat-server. With older server versions, a search usually lists only one.

### Fixed
- In the Export Config popup on D-pad boards (Attaky Mesh Deck, Elecrow ThinkNode M9, Cardputer with the LoRa hat), Up/Down no longer toggle "Append date". Left/Right and Space still do.

Pull request: #194
