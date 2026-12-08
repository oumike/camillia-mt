// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's node list, on the core thread (core_thread.h): the node table
// for the Nodes view, and what the Nodes screen does with a node
// (src/ui/17_nodes_actions.inc).
#include <Arduino.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "channel_mgr.h"
#include "config.h"
#include "config_io.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "gps.h"
#include "ignore_list.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "node_db.h"
#include "route_discovery.h"

namespace {

using corehost::NodeActionResult;
using corehost::NodeInfo;
using corehost::TraceUpdate;

// Every packet heard changes the list; once a second is enough for a table.
constexpr uint32_t kServiceIntervalMs = 1000;
// kTracerouteTimeoutMs: long enough for a round trip of several hops with the
// relays' backoff.
constexpr uint32_t kTraceTimeoutMs = 45000;
// ChannelMgr::sendSharedNodeInfo()'s kShareGapMs, which it does not say it is
// waiting out.
constexpr uint32_t kShareGapMs = 5000;

bool                  s_sent = false;
std::vector<NodeInfo> s_nodes;   // as last sent
bool                  s_imperial = false;
uint32_t              s_lastServiceMs = 0;
uint32_t              s_lastShareMs = 0;   // 0: none yet

// The traceroute going, as the Nodes screen's modal has one: waiting for the
// routing answer to it, then for the reply. One started ends the last.
struct Trace {
    uint32_t token = 0;
    uint32_t nodeId = 0;
    uint32_t packetId = 0;
    uint32_t startMs = 0;
    bool     awaitingRouting = false;
    bool     awaitingReply = false;
};
Trace s_trace;

// What came off the air may not be a number; NaN would never compare equal,
// and the list would go out every second.
float finite(float v) {
    return isfinite(v) ? v : 0.0f;
}

// Where we are: the GPS fix, else the position set in the settings
// (nodeLosSelfPosition(), src/ui/17_nodes_actions.inc).
bool selfPosition(int32_t &latI, int32_t &lonI) {
#if HAS_GPS
    if (gpsHasFix() && (gpsLatI() != 0 || gpsLonI() != 0)) {
        latI = gpsLatI();
        lonI = gpsLonI();
        return true;
    }
#endif
    if (s_cfg.latI != 0 || s_cfg.lonI != 0) {
        latI = s_cfg.latI;
        lonI = s_cfg.lonI;
        return true;
    }
    return false;
}

// Great-circle distance in metres, to the nearest 10: closer than the
// positions are good for, and a fix that wanders by a metre does not send the
// list again.
float distanceM(int32_t lat1I, int32_t lon1I, int32_t lat2I, int32_t lon2I) {
    constexpr double kRad = 1e-7 * M_PI / 180.0;
    const double lat1 = lat1I * kRad, lat2 = lat2I * kRad;
    const double sinLat = sin((lat2 - lat1) / 2);
    const double sinLon = sin(((double)lon2I - (double)lon1I) * kRad / 2);
    const double a = sinLat * sinLat + cos(lat1) * cos(lat2) * sinLon * sinLon;
    const double m = 2 * 6371000.0 * asin(std::min(1.0, sqrt(a)));
    return (float)(round(m / 10) * 10);
}

std::vector<NodeInfo> nodeList() {
    int32_t selfLat = 0, selfLon = 0;
    const bool haveSelf = selfPosition(selfLat, selfLon);
    std::vector<NodeInfo> out;
    out.reserve(Nodes.count());
    for (int i = 0; i < Nodes.count(); i++) {
        const NodeEntry *e = Nodes.getByRank(i);
        if (!e || e->nodeId == 0 || e->nodeId == s_myNodeId) continue;
        NodeInfo n;
        n.name = corehost::nodeName(*e);
        n.favorite = e->favorite;
        n.ignored = Ignored.contains(e->nodeId);
        n.hasKey = e->hasPubKey;
        if (n.hasKey) memcpy(n.key.data(), e->pubKey, n.key.size());
        n.signer = e->xeddsaVerified;
        n.keyChanged = Nodes.pendingKey(e->nodeId, n.newKey.data(), &n.newKeySigned, nullptr);
        n.role = e->hasRole ? e->role : -1;
        n.licensed = e->licensedKnown ? (e->isLicensed ? 1 : 0) : -1;
        n.heardMs = e->lastHeardMs;
        n.viaMqtt = e->lastHeardViaMqtt;
        n.hops = e->hasHops ? e->hops : -1;
        n.snr = finite(e->snr);
        if (e->chanIdx >= 0 && e->chanIdx < MESH_CHANNELS) n.channel = e->chanIdx;
        // (0, 0) is a place, but as a stored position it means never set.
        if (e->hasPosition && (e->latI != 0 || e->lonI != 0)) {
            n.hasPosition = true;
            n.latI = e->latI;
            n.lonI = e->lonI;
            n.alt = e->alt;
            if (haveSelf) n.distanceM = distanceM(selfLat, selfLon, e->latI, e->lonI);
        }
        if (e->hasDeviceTelemetry) {
            n.hasDevice = true;
            n.battery = finite(e->battPct);
            n.voltage = finite(e->voltage);
            n.chUtil = finite(e->chUtil);
            n.airUtil = finite(e->airUtil);
        }
        if (e->hasEnvironmentTelemetry) {
            n.hasEnvironment = true;
            n.temperatureC = finite(e->temperatureC);
            n.humidityPct = finite(e->humidityPct);
            n.pressureHpa = finite(e->pressureHpa);
        }
        out.push_back(std::move(n));
    }
    return out;
}

void refresh() {
    std::vector<NodeInfo> nodes = nodeList();
    const bool imperial = s_cfg.displayUnits != 0;
    if (s_sent && nodes == s_nodes && imperial == s_imperial) return;
    s_nodes = nodes;
    s_imperial = imperial;
    s_sent = true;
    corehost::NodesChanged ev;
    ev.nodes = std::move(nodes);
    ev.nowMs = millis();
    ev.imperial = imperial;
    corehost::push(std::move(ev));
}

// The Nodes screen sends a request only with the radio up and an identity.
void request(uint32_t nodeId, NodeActionResult::Action action) {
    using Outcome = NodeActionResult::Outcome;
    Outcome outcome = Outcome::Failed;
    if (!Radio.isReady()) {
        outcome = Outcome::NoRadio;
    } else if (s_myNodeId != 0 && nodeId != 0 && nodeId != s_myNodeId) {
        const bool sent = action == NodeActionResult::Action::RequestInfo
            ? Channels.sendNodeInfo(s_myNodeId, s_cfg.nodeLong, s_cfg.nodeShort, nodeId,
                                    /*wantResponse=*/true, s_cfg.okToMqtt)
            : Channels.sendPositionRequest(s_myNodeId, nodeId, s_cfg.okToMqtt);
        outcome = sent ? Outcome::Done : Outcome::Failed;
    }
    corehost::push(NodeActionResult{nodeId, action, outcome});
}

// The key review's Accept and Reject (src/ui/21_dm.inc): of the key shown
// only, and of nothing once another has come since.
void decideKey(uint32_t nodeId, const corehost::PublicKey &key, bool accept) {
    using Outcome = NodeActionResult::Outcome;
    const bool done = accept ? Nodes.acceptKeyChange(nodeId, key.data()) : Nodes.rejectKeyChange(nodeId, key.data());
    Outcome outcome = Outcome::Done;
    if (!done) outcome = Nodes.hasKeyConflict(nodeId) ? Outcome::Stale : Outcome::Failed;
    refresh();
    corehost::push(NodeActionResult{
        nodeId, accept ? NodeActionResult::Action::AcceptKey : NodeActionResult::Action::RejectKey, outcome});
}

// A traceroute's nodes by name: this node's from the settings, as the LVGL apps
// name it there.
corehost::NodeName hopName(uint32_t id) {
    return id != 0 && id == s_myNodeId ? corehost::selfName() : corehost::nodeName(id);
}

bool tracing() {
    return s_trace.awaitingRouting || s_trace.awaitingReply;
}

TraceUpdate traceUpdate(TraceUpdate::Stage stage) {
    TraceUpdate u;
    u.token = s_trace.token;
    u.stage = stage;
    return u;
}

void endTrace(TraceUpdate u) {
    s_trace.awaitingRouting = false;
    s_trace.awaitingReply = false;
    corehost::push(std::move(u));
}

std::vector<corehost::TraceHop> traceHops(const std::vector<routediscovery::Hop> &hops) {
    std::vector<corehost::TraceHop> out;
    out.reserve(hops.size());
    for (const auto &h : hops) out.push_back({hopName(h.node), h.viaMqtt, h.hasSnr, h.snr});
    return out;
}

// The reply, in a routing answer or a traceroute packet of its own.
void traceReplied(uint32_t from, const uint8_t *payload, size_t len, bool viaMqtt) {
    TraceUpdate u = traceUpdate(TraceUpdate::Stage::Replied);
    u.by = hopName(from);
    const uint32_t elapsedMs = millis() - s_trace.startMs;
    u.seconds = elapsedMs / 1000;
    const routediscovery::Path path = routediscovery::read(payload, len, s_myNodeId, s_trace.nodeId, viaMqtt);
    u.towards = traceHops(path.towards);
    u.back = traceHops(path.back);
    endTrace(std::move(u));
}

// serviceTracerouteTimeout(). millis() of its own, as there: a time taken
// before the traceroute started would wrap, and time it out at once.
void serviceTrace() {
    if (!tracing()) return;
    const uint32_t elapsedMs = millis() - s_trace.startMs;
    if (elapsedMs < kTraceTimeoutMs) return;
    TraceUpdate u = traceUpdate(TraceUpdate::Stage::TimedOut);
    u.acked = s_trace.awaitingReply;
    u.seconds = elapsedMs / 1000;
    endTrace(std::move(u));
}

}  // namespace

void nodestore::service(uint32_t nowMs) {
    serviceTrace();
    if (s_sent && nowMs - s_lastServiceMs < kServiceIntervalMs) return;
    s_lastServiceMs = nowMs;
    refresh();
}

// Each action shows in the list at once, not at the next second.
void nodestore::setFavorite(uint32_t nodeId, bool favorite) {
    Nodes.setFavorite(nodeId, favorite);
    refresh();
}

void nodestore::setIgnored(uint32_t nodeId, bool ignored) {
    using Outcome = NodeActionResult::Outcome;
    Outcome outcome = Outcome::Done;
    if (ignored && !Ignored.contains(nodeId) && !Ignored.add(nodeId)) {
        outcome = Ignored.count() >= IgnoreList::kMax ? Outcome::Full : Outcome::Failed;
    } else if (!ignored) {
        Ignored.remove(nodeId);
    }
    refresh();
    corehost::push(NodeActionResult{nodeId, NodeActionResult::Action::Ignore, outcome});
}

void nodestore::requestNodeInfo(uint32_t nodeId) {
    request(nodeId, NodeActionResult::Action::RequestInfo);
}

void nodestore::requestPosition(uint32_t nodeId) {
    request(nodeId, NodeActionResult::Action::RequestPosition);
}

// sendTracerouteToNode(): a request wanting an ack, on the primary channel.
void nodestore::traceroute(uint32_t nodeId, uint32_t token) {
    s_trace = Trace{};
    s_trace.token = token;
    s_trace.nodeId = nodeId;
    if (!Radio.isReady()) {
        endTrace(traceUpdate(TraceUpdate::Stage::NoRadio));
        return;
    }
    bool sent = false;
    if (s_myNodeId != 0 && nodeId != 0 && nodeId != 0xFFFFFFFF && nodeId != s_myNodeId) {
        s_trace.packetId = nextMeshPacketId();
        s_trace.startMs = millis();
        s_trace.awaitingRouting = true;
        uint8_t      proto[64];
        uint8_t      cipher[96 + MESH_AEAD_OVERHEAD];
        const size_t protoLen = encodeTracerouteRequest(proto, sizeof proto, true, s_cfg.okToMqtt ? 0x01 : 0);
        const ChannelKey &ck = CHANNEL_KEYS[0];
        const size_t cipherLen = protoLen ? encryptChannelPayload(ck, s_trace.packetId, s_myNodeId, nodeId, proto,
                                                                  protoLen, cipher, sizeof cipher)
                                          : 0;
        if (cipherLen) {
            MeshHdr hdr = {};
            hdr.to = nodeId;
            hdr.from = s_myNodeId;
            hdr.id = s_trace.packetId;
            hdr.channel = ck.hash;
            hdr.flags = meshOriginHopFlagsForChannel(0, 1 << 3);   // want_ack
            hdr.relay_node = (uint8_t)(s_myNodeId & 0xFF);
            uint8_t frame[sizeof(MeshHdr) + sizeof cipher];
            memcpy(frame, &hdr, sizeof hdr);
            memcpy(frame + sizeof hdr, cipher, cipherLen);
            sent = Radio.transmit(frame, sizeof hdr + cipherLen);
        }
    }
    if (sent) corehost::push(traceUpdate(TraceUpdate::Stage::Sent));
    else endTrace(traceUpdate(TraceUpdate::Stage::Failed));
}

// tracerouteProgressOnRouting(): the request's ack, a refusal, or the reply.
void nodestore::traceRouting(const core::RoutingResult &r) {
    if (!tracing() || r.requestId == 0 || r.requestId != s_trace.packetId) return;
    if (r.errorReason != 0) {
        TraceUpdate u = traceUpdate(TraceUpdate::Stage::Refused);
        u.by = hopName(r.from);
        const char *name = corehost::routingErrorName(r.errorReason);
        char error[40];
        if (name) snprintf(error, sizeof error, "%s (%lu)", name, (unsigned long)r.errorReason);
        else snprintf(error, sizeof error, "error %lu", (unsigned long)r.errorReason);
        u.error = error;
        endTrace(std::move(u));
    } else if (r.routeReply && r.routeReplyLen > 0) {
        traceReplied(r.from, r.routeReply, r.routeReplyLen, r.viaMqtt);
    } else {
        s_trace.awaitingRouting = false;
        s_trace.awaitingReply = true;
        TraceUpdate u = traceUpdate(TraceUpdate::Stage::Acked);
        u.by = hopName(r.from);
        corehost::push(std::move(u));
    }
}

// tracerouteProgressOnResponse(): the node's reply.
void nodestore::traceReply(const MeshPacket &pkt) {
    if (!tracing() || pkt.hdr.from != s_trace.nodeId || pkt.hdr.to != s_myNodeId) return;
    if (pkt.requestId != s_trace.packetId) return;
    traceReplied(pkt.hdr.from, pkt.payload, pkt.payloadLen, (pkt.hdr.flags & 0x10) != 0);   // via_mqtt
}

// The Nodes screen's Share: of a node that has named itself, and not this one.
void nodestore::shareNode(uint32_t nodeId) {
    using Outcome = NodeActionResult::Outcome;
    NodeActionResult res{nodeId, NodeActionResult::Action::Share, Outcome::Failed};
    const NodeEntry *node = Nodes.find(nodeId);
    const uint32_t sinceMs = millis() - s_lastShareMs;
    if (!Radio.isReady()) {
        res.outcome = Outcome::NoRadio;
    } else if (s_lastShareMs != 0 && sinceMs < kShareGapMs) {
        res.outcome = Outcome::TooSoon;
        res.seconds = (kShareGapMs - sinceMs + 999) / 1000;
    } else if (node && node->hasName && s_myNodeId != 0 && nodeId != s_myNodeId &&
               Channels.sendSharedNodeInfo(s_myNodeId, nodeId, node->longName, node->shortName,
                                           node->hasPubKey ? node->pubKey : nullptr)) {
        s_lastShareMs = millis();
        res.outcome = Outcome::Done;
    }
    corehost::push(res);
}

void nodestore::removeNode(uint32_t nodeId) {
    Nodes.remove(nodeId);
    refresh();
}

void nodestore::acceptKey(uint32_t nodeId, const corehost::PublicKey &key) {
    decideKey(nodeId, key, true);
}

void nodestore::rejectKey(uint32_t nodeId, const corehost::PublicKey &key) {
    decideKey(nodeId, key, false);
}
