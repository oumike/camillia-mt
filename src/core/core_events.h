// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// UI-neutral events from the mesh core. A front end (the LVGL UI, the GTK
// desktop app) subscribes with a Listener; the core never knows who listens.
//
// Events fire synchronously on the thread running the core -- loop() on the
// ESP32 boards. A listener on another thread must hand the event over itself
// (the GTK app queues it to its main loop). Pointers in an event are valid only
// for the duration of the callback.
//
// The LVGL UI keeps its own pre-rendered line stores (ChannelMgr, DmMgr); these
// events carry the structured message so other front ends can keep theirs.
#include <stddef.h>
#include <stdint.h>

namespace core {

enum class Transport : uint8_t { Radio, Mqtt, ChatServer };

enum class AckState : uint8_t { None, Pending, Acked, AckedRelay, Naked, TxFailed };

struct TextMessage {
    uint32_t    packetId;
    uint32_t    from;
    uint32_t    to;        // 0xFFFFFFFF = broadcast
    int         chanIdx;   // channel slot it arrived on (-2 = PKI)
    bool        direct;    // addressed to this node: a DM
    Transport   via;
    uint32_t    epoch;     // wall-clock seconds; 0 = unknown
    uint32_t    replyId;   // message answered (0 = none)
    uint32_t    emoji;     // non-zero with replyId: a tapback on replyId
    float       rssi;      // radio only
    float       snr;       // radio only
    const char *text;      // UTF-8
};

struct AckChange {
    uint32_t packetId;
    bool     direct;       // a DM (DmMgr) rather than a channel message
    AckState state;
};

class Listener {
public:
    virtual ~Listener() = default;
    virtual void onTextMessage(const TextMessage &) {}
    virtual void onAckChanged(const AckChange &) {}
    virtual void onNodeUpdated(uint32_t /*nodeId*/) {}
};

// At most kMaxListeners at once; adding returns false beyond that.
constexpr size_t kMaxListeners = 4;
bool addListener(Listener *l);
void removeListener(Listener *l);

void emitTextMessage(const TextMessage &m);
void emitAckChanged(uint32_t packetId, bool direct, AckState state);
void emitNodeUpdated(uint32_t nodeId);

// Wall-clock seconds, or 0 until the clock has been set (same rule as the
// channel and DM stores).
uint32_t wallEpochNow();

}  // namespace core
