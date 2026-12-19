#pragma once
// Channel manager for mesh chat/LIVE views, line wrapping, and ACK tracking.
#include <Arduino.h>
#include "config.h"
#include "mesh_proto.h"

struct DisplayLine {
    char     text[MSG_CHARS + 1];
    uint16_t color;
    uint32_t packetId;    // 0 = not a sent message
    enum AckState : uint8_t { NONE, PENDING, ACKED, ACKED_RELAY, NAKED, TX_FAILED } ack;
    uint32_t epoch;       // wall-clock seconds when this line was added (0 = unknown)
    uint32_t senderNodeId; // originating node; own node = me, 0 = local/system line
    bool     fresh;        // received and not yet seen: the chat view blinks it (RAM only)
    bool     viaMqtt;      // Live feed: the packet behind it reached a broker (via_mqtt set) (RAM only)
    // Data.reply_id: the message this one answers (0 = not a reply). On a
    // reaction it is the message reacted to.
    uint32_t replyId;
    // A tapback (Data.emoji set with a reply_id): the chat draws it as a chip
    // under the message it reacts to, never as a line of its own.
    bool     reaction;
};

struct Channel {
    const char  *name;        // points into CHANNEL_KEYS[i].name
    DisplayLine *lines;       // PSRAM circular buffer
    int          count;       // total lines ever added
    int          scrollOff;   // 0 = latest at top
    uint32_t     revision;    // increments whenever visible line content changes
    uint32_t     freshSeq;    // increments whenever a fresh line is added (RAM only)
    bool         unread;
    bool         active;      // has been allocated
};

struct PendingAck {
    uint32_t packetId;
    uint32_t sentMs;
    int      chanIdx;
    int      lineIdx;         // which line in channel buffer holds this message
    uint32_t destNodeId;      // intended recipient (0xFFFFFFFF = broadcast)
    bool     active;
    // Broadcast only: the settle window has passed and the line already reads
    // ACKED_RELAY. The record deliberately stays active afterwards so a routing
    // ACK arriving later can still upgrade it — on LongFast a round trip does
    // not fit inside that window, so finalising there discarded every real ACK.
    // Left out of the aggregate initialisers on purpose; value-initialises false.
    bool     softAcked;
};

class ChannelMgr {
public:
    void    init();

    Channel &get(int idx)       { return _chans[idx]; }
    int      activeIdx() const  { return _active; }
    void     setActive(int idx);
    void     clearChannel(int idx);
    void     nextChannel();
    void     prevChannel();

    // Add a rendered message to a channel. Word-wraps to MSG_CHARS.
    // prefix: e.g. "14:32 [ABCD] " — prepended to first line only
    // Returns the line index of the first added line.
    // replyId / reaction: see DisplayLine; stamped on every wrapped line.
    int addMessage(int chanIdx, const char *prefix, const char *text,
                   uint16_t color, uint32_t packetId = 0,
                   bool trackAck = false, uint32_t senderNodeId = 0, bool fresh = false,
                   bool viaMqtt = false, uint32_t replyId = 0, bool reaction = false);

    // Chat server replays (cs_client): whether a channel already shows a message,
    // the newest message the node received from someone else, and inserting a
    // replayed message at its place in time rather than at the bottom.
    bool hasMessage(int chanIdx, uint32_t fromNodeId, uint32_t packetId) const;
    bool newestReceived(int chanIdx, uint32_t myNodeId, uint32_t &fromNodeId,
                        uint32_t &packetId) const;
    // Word-wraps like addMessage(), then moves the lines before the first message
    // whose epoch is later. epoch 0 (unknown time) appends.
    int insertMessageByEpoch(int chanIdx, const char *prefix, const char *text, uint16_t color,
                             uint32_t packetId, uint32_t senderNodeId, uint32_t epoch,
                             bool fresh = false);
    // Drop the "new" mark from every line of a channel (the user has seen it
    // and moved on). True when anything changed.
    bool clearFresh(int chanIdx);
    // Changes whenever a fresh message is added to the channel, so a caller can
    // tell a new arrival from the marks it already knows about.
    uint32_t freshSeq(int chanIdx) const {
        return (chanIdx >= 0 && chanIdx < MAX_CHANNELS) ? _chans[chanIdx].freshSeq : 0;
    }

    void setAckState(uint32_t packetId, DisplayLine::AckState state);
    // Determine ACKED vs ACKED_RELAY by comparing fromNodeId to stored destNodeId.
    // True when packetId was one of ours still waiting: the first ACK for a
    // message, since the match retires the pending record.
    bool setAckStateFrom(uint32_t packetId, uint32_t fromNodeId);
    bool expireAcks();   // call from loop(); returns true when any ACK state changed

    // Retrieve a display line for rendering (0=newest visible at current scroll).
    // Returns nullptr if out of range.
    const DisplayLine *getLine(int chanIdx, int row) const;

    // okToMqtt, on every send below, does two things: it sets the OK_TO_MQTT bit
    // in the outgoing Data so other gateways may forward the packet, and it lets
    // *this* node mirror its own frame to the broker when the channel it went out
    // on has uplink enabled. A half-duplex radio never hears its own TX, so the
    // RX-side uplink in main cannot cover self-originated traffic.

    // Build and transmit a text message on a mesh channel.
    // chanIdx: 0..MESH_CHANNELS-1, or -1 to use current active channel.
    bool sendText(uint32_t myNodeId, const char *text, bool okToMqtt = false,
                  int chanIdx = -1, uint32_t replyId = 0, uint32_t emoji = 0);

    // Global channel (src/global_channel.h): encrypted with the Global key and
    // published on the Global connection only, never the radio. False, with
    // nothing sent, while that connection is down. Global text is filed under
    // CHAN_GLOBAL (RAM only, no ack tracking: there are no relays to ack it).
    bool sendGlobalText(uint32_t myNodeId, const char *text,
                        uint32_t replyId = 0, uint32_t emoji = 0);
    // Our NODEINFO on Global: broadcast (the connect/interval announce) or a
    // unicast reply to a Global node that asked.
    bool sendGlobalNodeInfo(uint32_t myNodeId, const char *longName, const char *shortName,
                            uint32_t toNodeId = 0xFFFFFFFF, bool wantResponse = false);
    // Our POSITION on Global (the announce's Global step): same encoding as
    // sendPosition(), precision capped by gch::positionPrecision().
    bool sendGlobalPosition(uint32_t myNodeId, int32_t latI, int32_t lonI, int32_t alt,
                            uint8_t precisionBits, bool hasAlt);

    // Send a NODEINFO_APP packet. Broadcasts on LongFast by default.
    // Pass toNodeId for a unicast reply (e.g. responding to want_response).
    // For unicast, wantResponse=true can be used to request peer NODEINFO.
    // okToMqtt sets the OK_TO_MQTT bit and, on a *broadcast*, mirrors the frame
    // to the broker when LongFast has uplink enabled. Unicast replies stay off
    // the uplink: they are addressed to one node, not to the mesh.
    bool sendNodeInfo(uint32_t myNodeId, const char *longName, const char *shortName,
                      uint32_t toNodeId = 0xFFFFFFFF, bool wantResponse = false,
                      bool okToMqtt = false);

    // Node actions' Share: puts another node's NODEINFO on the air once, zero-
    // hop, so every node in radio range learns it -- the Meshtastic take on
    // wadamesh's contact share. It goes out *as* that node (from = its id),
    // because that is who a NodeInfo describes and whose id receivers decrypt
    // under; relay_node carries ours, since we are the one transmitting.
    //
    // The known cost, chosen knowingly: receivers see it as heard directly
    // (zero hops) at our signal, so for them that node looks like a neighbour
    // until its own traffic says otherwise. Zero-hop keeps that to the nodes
    // within range, and it is never sent to MQTT. Rate-limited to one per 5 s.
    bool sendSharedNodeInfo(uint32_t myNodeId, uint32_t sharedNodeId,
                            const char *longName, const char *shortName,
                            const uint8_t *pubKey32);

    // Discovery sweep: one NODEINFO_APP broadcast with want_response, so every
    // node that hears it answers with its own. This is the deliberate exception
    // to the no-want_response-on-broadcast rule above, and hopLimit (capped at
    // 3) is what bounds how much of the mesh is asked to reply. Never call it
    // automatically — the caller must rate-limit it and check channel
    // utilization first; see discoveryStartSweep() in main_lvgl.cpp.
    bool sendDiscoverySweep(uint32_t myNodeId, const char *longName, const char *shortName,
                            uint8_t hopLimit = 3);

    // MeshBeacon (port 37) broadcast. payload is the raw MeshBeacon message
    // (encodeMeshBeacon output); this wraps it in Data and encrypts it with the
    // caller's key, which must have key/keyLen/hash filled. Zero-hop, no
    // want_ack, never uplinked to MQTT. The caller owns the radio tuning.
    bool sendMeshBeacon(uint32_t myNodeId, const uint8_t *payload, size_t len,
                        const ChannelKey &key);

    // Milliseconds until a NODEINFO *broadcast* is allowed again; 0 = now. Every
    // NODEINFO broadcast shares one 15 s window, so the periodic announce — which
    // fires on the first loop pass after boot — can hold off a sweep the user just
    // asked for. Check this first if the refusal needs to read as "wait" rather
    // than "failed".
    uint32_t nodeInfoBroadcastCooldownMs() const;

    // Broadcast a POSITION_APP packet with the given coordinates. chanIdx selects
    // the channel it goes out on; the caller decides which channels share
    // position (see channelSharesLocation()), this only sends where told.
    // precisionBits is RhinoConfig::positionPrecision: 32 sends the exact fix,
    // lower values coarsen the coordinates before they leave the device and tag
    // the packet with how many bits are real. Defaulted to exact so a caller
    // that does not care cannot accidentally send a coarser position than the
    // operator asked for — but every real caller should pass the setting.
    // okToMqtt sets the OK_TO_MQTT bit and mirrors the frame to the broker when
    // the chosen channel has uplink enabled.
    // hasAlt false leaves the altitude out rather than sending 0 m.
    bool sendPosition(uint32_t myNodeId, int32_t latI, int32_t lonI, int32_t alt,
                      bool okToMqtt = false, int chanIdx = 0,
                      uint8_t precisionBits = 32, bool hasAlt = true);

    // Send a unicast POSITION_APP request to a peer (empty payload + want_response).
    // Peer should reply with its current Position broadcast.
    // okToMqtt sets the OK_TO_MQTT bit, as it does for every other outgoing frame.
    bool sendPositionRequest(uint32_t myNodeId, uint32_t toNodeId,
                             bool okToMqtt = false);

    // Broadcast TELEMETRY_APP device metrics on LongFast.
    bool sendTelemetryDevice(uint32_t myNodeId, bool okToMqtt = false);

    // Broadcast TELEMETRY_APP environment metrics on LongFast.
    bool sendTelemetryEnvironment(uint32_t myNodeId,
                                  float temperatureC, float humidityPct, float pressureHpa,
                                  bool okToMqtt = false);

    // Broadcast NEIGHBORINFO_APP on LongFast.
    bool sendNeighborInfo(uint32_t myNodeId,
                          uint32_t nodeBroadcastIntervalS,
                          const NeighborEdgeInfo *neighbors,
                          size_t neighborCount,
                          bool okToMqtt = false);

    // Clear all channel messages in memory and optionally remove persisted logs.
    void clearAllMessages(bool clearPersisted = true);

    // Cardputer (no PSRAM): free all channel line buffers to reclaim DRAM for
    // the Wi-Fi stack while web config runs; restoreBuffers() reallocates them
    // and reloads persisted history. releaseBuffers() returns bytes freed.
    // Safe to leave freed: addMessage()/getLine() no-op when lines == nullptr.
    size_t releaseBuffers();
    void   restoreBuffers();

    // SD-backed persistence for mesh chat channels (0..MESH_CHANNELS-1) and
    // the Global channel (CHAN_GLOBAL).
    void beginPersistence();
    void loadPersisted();

    // Treat chat history written under a previous node ID as still ours. Set
    // before loadPersisted() when the node ID has changed (see B2 / the
    // nodeIdFromPubKey setting): without it, our own past messages stop being
    // recognised as our own — they lose their sender identity and the message
    // action menu starts offering node actions on a stale ID that is us.
    // A no-op when either argument is zero.
    void setSenderRemap(uint32_t fromNodeId, uint32_t toNodeId);

    // Writes are debounced: a change marks its channel dirty, and the snapshot
    // is written once the channel has been quiet for kPersistQuietMs or has been
    // dirty for kPersistMaxAgeMs, whichever comes first. Call every loop pass.
    // A wrapped message therefore costs one file write instead of one per
    // rendered line, which is the whole point on LittleFS boards.
    //
    // inputIdle: false while the user is actively pressing keys or scrolling.
    // A snapshot is several KB over a bus the display shares on most boards, so
    // an ordinary flush waits for a gap in input rather than stalling the frame
    // the user is waiting on. The kPersistMaxAgeMs deadline overrides this —
    // sustained interaction delays a write, it cannot postpone it forever.
    void servicePersistence(uint32_t nowMs, bool inputIdle);

    // Write every dirty channel right now. Call before anything that ends the
    // process or takes the buffers away — reboot, factory reset, releaseBuffers()
    // — or the debounce window swallows the most recent messages.
    void flushPersistence();

    // True when at least one channel is holding unwritten changes. For shutdown
    // paths that want to know whether flushing is worth the SPI time.
    bool persistenceDirty() const;

private:
    Channel    _chans[MAX_CHANNELS];
    PendingAck _pending[MAX_PENDING_ACK];
    int        _active = 0;
    bool       _persistReady = false;
    bool       _persistLoading = false;
    bool       _persistDirReady = false;
    bool       _pushFresh = false;   // what _pushLine stamps into DisplayLine::fresh
    bool       _pushViaMqtt = false; // ... and into DisplayLine::viaMqtt
    uint32_t   _pushReplyId = 0;     // ... DisplayLine::replyId
    bool       _pushReaction = false; // ... DisplayLine::reaction
    // millis() when each channel first went dirty / was last touched. Zero in
    // _dirtySinceMs means clean. Indexed by channel slot; only the mesh slots
    // and CHAN_GLOBAL are ever marked (CHAN_DM and CHAN_LIVE stay 0).
    uint32_t   _dirtySinceMs[MAX_CHANNELS] = {0};
    uint32_t   _dirtyTouchedMs[MAX_CHANNELS] = {0};
    // Sender-ID rewrite applied while loading persisted history; see
    // setSenderRemap(). Zero means no remapping.
    uint32_t   _remapFromNodeId = 0;
    uint32_t   _remapToNodeId = 0;

    void _wordWrap(int chanIdx, const char *prefix, const char *text,
                   uint16_t color, uint32_t packetId, bool trackAck,
                   uint32_t epoch, uint32_t senderNodeId);
    void _pushLine(int chanIdx, Channel &ch, const char *text, uint16_t color,
                   uint32_t packetId, DisplayLine::AckState ack,
                   uint32_t epoch, uint32_t senderNodeId);
    void _persistChannel(int chanIdx, const Channel &ch);
    void _persistChannelNow(int chanIdx, const Channel &ch);   // on the storage writer
    // Note a change to a persisted channel. Cheap and safe to call per rendered
    // line; the actual write is servicePersistence()'s job.
    void _markPersistDirty(int chanIdx);
    // Stamp an ack state onto a message's lines without retiring its pending
    // record. Only call on a real state change — it forces a redraw and a
    // channel persist.
    void _applyAckToLines(int chanIdx, uint32_t packetId, DisplayLine::AckState state);
};

extern ChannelMgr Channels;
