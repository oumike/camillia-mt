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

// mesh_proto.h; only referenced here, so the host-built events stay free of it.
struct MeshPacket;
struct MeshBeaconPayload;
struct TelemetryInfo;
struct UserInfo;

namespace core {

enum class Transport : uint8_t { Radio, Mqtt, ChatServer };

enum class AckState : uint8_t { None, Pending, Acked, AckedRelay, Naked, TxFailed };

struct TextMessage {
    uint32_t    packetId;
    uint32_t    from;
    uint32_t    to;        // 0xFFFFFFFF = broadcast
    int         chanIdx;   // channel slot it arrived on; a PKI DM reports 0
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

// A Routing packet answering one of ours: an ack, a NAK, or a traceroute's
// route reply. The core has already updated the channel and DM ack states.
struct RoutingResult {
    uint32_t       from;
    uint32_t       requestId;      // the packet it answers
    uint32_t       errorReason;    // 0 = ack
    const uint8_t *routeReply;     // Routing.route_reply, or null
    size_t         routeReplyLen;
    bool           viaMqtt;
    bool           dmMatched;      // answered a DM of ours
    bool           chanMatched;    // first ack for a channel message of ours
};

class Listener {
public:
    virtual ~Listener() = default;
    virtual void onTextMessage(const TextMessage &) {}
    virtual void onAckChanged(const AckChange &) {}
    virtual void onNodeUpdated(uint32_t /*nodeId*/) {}

    // Every packet the core accepts (past dedupe, licensing and the signature
    // policy), decrypted or not, once the node list has seen it.
    virtual void onPacket(const MeshPacket &) {}
    virtual void onTelemetry(uint32_t /*from*/, const TelemetryInfo &) {}
    virtual void onRouting(const RoutingResult &) {}
    // A traceroute packet that is not a request to us: someone's reply.
    virtual void onTracerouteReply(const MeshPacket &) {}
    // A PKI ADMIN_APP reply addressed to us (HAS_ADMIN_TERMINAL builds).
    virtual void onAdminReply(const MeshPacket &) {}
    // A key different from the pinned one is parked for the user to judge.
    virtual void onKeyConflict(uint32_t /*nodeId*/) {}
    // The signature policy kept a signed node's name and role over an unsigned
    // NodeInfo's; `claimed` is what it tried to change them to.
    virtual void onIdentityRefused(uint32_t /*nodeId*/, const UserInfo & /*claimed*/) {}
    // A mesh beacon, decoded with beacon listening on, once it is in the list
    // of those heard (beacon_offers.h).
    virtual void onBeacon(const MeshPacket &, const MeshBeaconPayload &, int /*chanIdx*/) {}
    // A broadcast text with beacon listening on: maybe a legacy-split beacon's
    // text half, which the list has taken by now if so. Sent before the text's
    // own onTextMessage.
    virtual void onBeaconText(uint32_t /*from*/, int /*chanIdx*/, const char * /*text*/) {}
    // A chat-server catch-up batch filed `count` (> 0) messages, each already
    // sent as an onTextMessage with via == ChatServer.
    virtual void onChatServerBatch(int /*chanIdx*/, int /*count*/) {}
};

// At most kMaxListeners at once; adding returns false beyond that.
constexpr size_t kMaxListeners = 4;
bool addListener(Listener *l);
void removeListener(Listener *l);

void emitTextMessage(const TextMessage &m);
void emitAckChanged(uint32_t packetId, bool direct, AckState state);
void emitNodeUpdated(uint32_t nodeId);
void emitPacket(const MeshPacket &pkt);
void emitTelemetry(uint32_t from, const TelemetryInfo &t);
void emitRouting(const RoutingResult &r);
void emitTracerouteReply(const MeshPacket &pkt);
void emitAdminReply(const MeshPacket &pkt);
void emitKeyConflict(uint32_t nodeId);
void emitIdentityRefused(uint32_t nodeId, const UserInfo &claimed);
void emitBeacon(const MeshPacket &pkt, const MeshBeaconPayload &b, int chanIdx);
void emitBeaconText(uint32_t from, int chanIdx, const char *text);
void emitChatServerBatch(int chanIdx, int count);

// Wall-clock seconds, or 0 until the clock has been set (same rule as the
// channel and DM stores).
uint32_t wallEpochNow();

}  // namespace core
