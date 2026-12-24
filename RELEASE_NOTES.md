### New
- Your node now stops its chat-server catch-up as soon as the server's operator cancels it. The live feed shows "Chat server … cancelled the catch-up", and the next automatic catch-up runs 15 minutes later. You can still use Tools → Chat Server before then. This needs a camillia-chat-server release with cancel support. Older servers never send a cancel, and older firmware ignores it and stops after one unanswered retry. The new live-feed message is in English only until it is translated. All boards.

Pull request: #193
