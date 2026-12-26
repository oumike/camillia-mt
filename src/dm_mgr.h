#pragma once
// Direct-message storage, rendering model, send path, and SD persistence.
#include <Arduino.h>
#include "config.h"

#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define MAX_DM_CONVS    10
#else
#define MAX_DM_CONVS    16
#endif
// One DmLine holds one full logical message (prefix + body). The UI label uses
// LVGL's wrap mode to break the text to the actual pane pixel width, so we no
// longer pre-wrap to a character grid (which produced awkward, mismatched
// breaks against the real font width).
#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define MAX_DM_LINES    16   // RAM-limited (no PSRAM)
#define DM_LINE_LEN    200
#else
#define MAX_DM_LINES    60   // PSRAM-backed; covers typical DM history
#define DM_LINE_LEN    240   // covers max Meshtastic text payload + prefix
#endif

#define MAX_DM_PENDING_TX 12

struct DmLine {
    char     text[DM_LINE_LEN + 1];
    uint16_t color;
    uint32_t packetId;  // 0 = not a locally-sent DM line
    enum AckState : uint8_t { NONE, PENDING, ACKED, ACKED_RELAY, NAKED, TX_FAILED } ack;
    uint32_t epoch;     // wall-clock seconds when this line was added (0 = unknown)
    bool     fresh;     // received and not yet seen: the DM view blinks it (RAM only)
};

struct DmConv {
    uint32_t nodeId;
    char     shortName[5];
    int      count;           // total lines pushed (may exceed MAX_DM_LINES)
    int      scrollOff;       // 0 = latest visible at top
    DmLine  *lines;           // circular buffer [MAX_DM_LINES]
    char     lastText[DM_LINE_LEN + 1];  // most recent message (list preview)
    uint32_t lastMs;
    bool     unread;          // true if there are messages not yet viewed
    uint32_t freshSeq;        // increments whenever a fresh line is added (RAM only)
    uint16_t unreadCount;     // unread message count for this conversation
    int      rxChanIdx;       // channel index last message was received on (-1 = unknown)
    // Debounced persistence. Held per conversation rather than in a side table
    // keyed by slot because _sort() moves these structs around the array; kept
    // here they travel with the conversation they describe. RAM only — saveConv()
    // does not write them. Zero in dirtySinceMs means clean.
    uint32_t dirtySinceMs;
    uint32_t dirtyTouchedMs;
};

class DmMgr {
public:
    void      init();

    DmConv   *find(uint32_t nodeId);
    DmConv   *findOrCreate(uint32_t nodeId, const char *shortName);
    DmConv   *getByRank(int idx);     // favorites first, then most recently messaged
    int       count() const { return _count; }
    bool      hasUnread() const;
    int       unreadMessageCount() const;
    void      markRead(uint32_t nodeId);
    bool      deleteConversation(uint32_t nodeId);
    void      clearAll(bool clearPersisted = true);

    // Add a message (word-wrapped) to a conversation.
    // markUnread: set to false for outgoing or seed messages.
    // chanIdx: channel index the message was received on (-1 for outgoing/unknown).
    // packetId: set for locally-sent DM lines so routing ACK/NAK can recolor them.
    void addMessage(uint32_t nodeId, const char *shortName,
                    const char *prefix, const char *text, uint16_t color,
                    bool markUnread = false, int chanIdx = -1,
                    uint32_t packetId = 0, bool fresh = false);
    // Drop the "new" mark from a conversation's lines. True when anything changed.
    bool      clearFresh(uint32_t nodeId);
    // Changes whenever a fresh message is added to the conversation (0 if none).
    uint32_t  freshSeq(uint32_t nodeId);

    // Build and transmit a unicast DM. Adds outgoing message to conversation.
    // replyId: optional Data.reply_id (message being replied to).
    // emoji: non-zero marks this as a tapback reaction.
    bool sendDm(uint32_t myNodeId, uint32_t toNodeId, const char *text,
                uint32_t replyId = 0, uint32_t emoji = 0);
    // True when a DM to this node would go over Global (it is only heard
    // there) and Global is down, so sendDm() refuses: the UI shows
    // gch::kOfflineHint rather than a generic failure.
    static bool globalOfflineFor(uint32_t toNodeId);

    // Apply routing ACK/NAK result to the matching DM TX context.
    // Returns true when requestId matched a tracked DM transmit.
    // fromAddressee (optional): set when the answer came from the node the DM
    // went to, not a relay.
    bool handleRoutingResult(uint32_t fromNodeId, uint32_t requestId, uint32_t errorReason,
                             bool *fromAddressee = nullptr);

    // Time out DM transmits that were never answered, mirroring
    // ChannelMgr::expireAcks(). Call from loop(); returns true when any line
    // changed state, so the caller knows to redraw.
    bool expireAcks();

    // Scroll-aware line fetch for rendering.
    // visibleRow: 0 = newest line at top. visibleRows = total rows available.
    const DmLine *getLine(const DmConv *conv, int visibleRow, int visibleRows) const;

    // Persistence (SD card)
    void saveConv(const DmConv *c);
    void loadAll();

    // Debounced counterparts to saveConv(), mirroring ChannelMgr. Every save is
    // a full rewrite of the conversation, so a run of messages is coalesced into
    // one write instead of one per message. Call servicePersistence() every loop
    // pass; call flushPersistence() before reboot or anything that frees the
    // line buffers.
    //
    // inputIdle: see ChannelMgr::servicePersistence(). It matters more here —
    // a full conversation is ~14.6 KB on PSRAM boards, well over twice a channel
    // snapshot, because every record is written at full DM_LINE_LEN width.
    void servicePersistence(uint32_t nowMs, bool inputIdle);
    void flushPersistence();
    bool persistenceDirty() const;

private:
    struct PendingTx {
        uint32_t packetId;
        uint32_t nodeId;
        uint32_t sentMs;
        bool     usedPki;
        bool     active;
    };

    DmConv _convs[MAX_DM_CONVS];
    int    _count = 0;
    PendingTx _pendingTx[MAX_DM_PENDING_TX];

    void _sort();
    void _markPersistDirty(DmConv &c);
    void _pushLine(DmConv &c, const char *text, uint16_t color,
                   uint32_t packetId, DmLine::AckState ack,
                   uint32_t epoch);
    void _setAckState(uint32_t packetId, DmLine::AckState state);
};

extern DmMgr DMs;
