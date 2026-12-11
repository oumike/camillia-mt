// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's node list, on the core thread (core_thread.h): the node table
// for the Nodes view, with the archived nodes after it while they are shown,
// and what the Nodes screen does with a node (src/ui/17_nodes_actions.inc).
#include <Arduino.h>

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "admin_peers.h"
#include "channel_mgr.h"
#include "config.h"
#include "config_io.h"
#include "core/core_state.h"
#include "core/mesh_rx.h"
#include "core_thread.h"
#include "gps.h"
#include "ignore_list.h"
#include "live_line.h"
#include "live_util.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "mqtt_bridge.h"
#include "node_db.h"
#include "route_discovery.h"

// nodeLosSelfPosition() (src/ui/16_node_locate.inc).
bool nodestore::selfPosition(int32_t &latI, int32_t &lonI) {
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

namespace {

using corehost::ArchivedNodeInfo;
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
std::vector<ArchivedNodeInfo> s_archived;
bool                  s_imperial = false;
// This node's position, as last sent.
bool                  s_selfHave = false;
int32_t               s_selfLatI = 0, s_selfLonI = 0;
uint32_t              s_lastServiceMs = 0;
uint32_t              s_lastShareMs = 0;   // 0: none yet
// The archive's index (node_db.h), as last read from its file: whether it
// was, the records written by then, and the nodes then on the list, sorted.
bool                  s_archiveRead = false;
uint32_t              s_archiveWritten = 0;
std::vector<uint32_t> s_listedAtRead;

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
    const bool haveSelf = nodestore::selfPosition(selfLat, selfLon);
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
        n.adminPeer = AdminPeerList.mayOpenTerminal(e->nodeId);
        out.push_back(std::move(n));
    }
    return out;
}

// Whether the archived nodes are listed (nodesArchiveVisible(),
// src/ui/15_nodes_list_map.inc): Show Archived Nodes, with storage for the
// archive. Archiving need not be on: what it kept before stays listed.
bool archiveShown() {
    return nodeArchiveSlotExists() && nodeArchiveAvailable() && s_cfg.nodeArchiveShow;
}

// The index is read from the file again only when that may change it: a
// record written since, or a node gone from the list, which it skipped while
// the node was on it. The LVGL apps read it as the Nodes screen opens.
// `listed`: the ids on the list now, sorted.
void readArchive(const std::vector<uint32_t> &listed) {
    if (!archiveShown()) {
        if (s_archiveRead) nodeArchiveIndexClear();
        s_archiveRead = false;
        return;
    }
    const bool gone = !std::includes(listed.begin(), listed.end(), s_listedAtRead.begin(), s_listedAtRead.end());
    if (s_archiveRead && !gone && nodeArchiveWritten() == s_archiveWritten) return;
    s_archiveRead = true;
    s_archiveWritten = nodeArchiveWritten();
    s_listedAtRead = listed;
    nodeArchiveIndexBuild();
}

// The archive's 0 is a clock not yet set, and so is anything before it was.
uint32_t archiveEpoch(long epoch) {
    return epoch >= 1700000000L && (unsigned long)epoch <= 0xFFFFFFFFul ? (uint32_t)epoch : 0;
}

// As chat_store.cpp's clockFor() writes a time.
std::string clockText(uint32_t epoch) {
    if (!epoch) return {};
    const time_t t = (time_t)epoch;
    struct tm tmv;
    localtime_r(&t, &tmv);
    char buf[LIVE_CLOCK_BUF];
    liveFormatClock(tmv, buf, sizeof buf);
    return buf;
}

template <size_t N>
std::string fixedString(const char (&s)[N]) {
    return std::string(s, strnlen(s, N));
}

std::vector<ArchivedNodeInfo> archivedList(const std::vector<uint32_t> &listed) {
    std::vector<ArchivedNodeInfo> out;
    if (!s_archiveRead) return out;
    for (int i = 0; i < nodeArchiveIndexCount(); i++) {
        const ArchivedNode *a = nodeArchiveIndexAt(i);
        // Heard again since the index was read: it is on the list.
        if (!a || a->nodeId == s_myNodeId || std::binary_search(listed.begin(), listed.end(), a->nodeId)) continue;
        ArchivedNodeInfo n;
        n.name.id = a->nodeId;
        n.name.longName = fixedString(a->longName);
        if (liveShortNameUsable(a->shortName)) n.name.shortName = fixedString(a->shortName);
        n.heardEpoch = archiveEpoch(a->lastHeardEpoch);
        n.heardClock = clockText(n.heardEpoch);
        n.archivedEpoch = archiveEpoch(a->archivedEpoch);
        n.archivedClock = clockText(n.archivedEpoch);
        out.push_back(std::move(n));
    }
    return out;
}

void refresh() {
    std::vector<NodeInfo> nodes = nodeList();
    std::vector<uint32_t> listed;
    listed.reserve(nodes.size());
    for (const NodeInfo &n : nodes) listed.push_back(n.name.id);
    std::sort(listed.begin(), listed.end());
    readArchive(listed);
    std::vector<ArchivedNodeInfo> archived = archivedList(listed);
    const bool imperial = s_cfg.displayUnits != 0;
    int32_t selfLatI = 0, selfLonI = 0;
    const bool selfHave = nodestore::selfPosition(selfLatI, selfLonI);
    // A fix wandering by a few metres does not send the list again.
    if (selfHave && s_selfHave && distanceM(s_selfLatI, s_selfLonI, selfLatI, selfLonI) <= 10) {
        selfLatI = s_selfLatI;
        selfLonI = s_selfLonI;
    }
    if (s_sent && nodes == s_nodes && archived == s_archived && imperial == s_imperial && selfHave == s_selfHave &&
        selfLatI == s_selfLatI && selfLonI == s_selfLonI)
        return;
    s_nodes = nodes;
    s_archived = archived;
    s_imperial = imperial;
    s_selfHave = selfHave;
    s_selfLatI = selfLatI;
    s_selfLonI = selfLonI;
    s_sent = true;
    corehost::NodesChanged ev;
    ev.nodes = std::move(nodes);
    ev.archived = std::move(archived);
    ev.nowMs = millis();
    ev.imperial = imperial;
    ev.selfHasPosition = selfHave;
    ev.selfLatI = selfLatI;
    ev.selfLonI = selfLonI;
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
        const char *name = liveline::routingErrorName(r.errorReason);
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

namespace {

// nodeFriendlyName() (src/ui/27_rx_relay.inc).
std::string friendlyName(uint32_t nodeId) {
    if (nodeId == s_myNodeId && s_cfg.nodeLong[0]) return std::string(s_cfg.nodeLong) + " (this node)";
    const NodeEntry *e = Nodes.find(nodeId);
    if (e && e->longName[0]) return e->longName;
    if (e && e->shortName[0]) return e->shortName;
    char id[16];
    snprintf(id, sizeof(id), "!%08lx", (unsigned long)nodeId);
    return id;
}

// describeRelayByte() (src/ui/27_rx_relay.inc): the known nodes whose id ends
// in the byte the header carries, directly heard ones first.
std::string relayName(uint8_t relay) {
    std::vector<uint32_t> direct, other;
    for (int i = 0; i < Nodes.count(); i++) {
        const NodeEntry *e = Nodes.at(i);
        if (!e || e->nodeId == 0 || e->nodeId == s_myNodeId || (uint8_t)(e->nodeId & 0xFF) != relay) continue;
        auto &list = e->hasHops && e->hops == 0 ? direct : other;
        if (list.size() < 4) list.push_back(e->nodeId);
    }
    direct.insert(direct.end(), other.begin(), other.end());
    if (direct.empty()) {
        char text[48];
        snprintf(text, sizeof(text), "unknown node (id ends ..%02x)", (unsigned)relay);
        return text;
    }
    std::string text = direct.size() > 1 ? "one of: " : "";
    for (size_t i = 0; i < direct.size(); i++) text += (i ? ", " : "") + friendlyName(direct[i]);
    return text;
}

}  // namespace

// openMsgSenderInfoModal() (src/ui/27_rx_relay.inc), line for line.
void nodestore::messageInfo(uint32_t from, uint32_t packetId) {
    corehost::MessageInfo info;
    info.from = from;
    info.packetId = packetId;
    auto &lines = info.lines;
    char id[24];
    snprintf(id, sizeof(id), "!%08lx", (unsigned long)from);
    lines.push_back("From: " + friendlyName(from));
    lines.push_back(std::string("Node id: ") + id);
    const MsgRxInfo *rx = findMsgRxInfo(from, packetId);
    if (from == s_myNodeId) {
        lines.push_back("Sent by this node.");
    } else if (!rx) {
        lines.push_back("Delivery details not recorded: received before Camillia started, or too many "
                        "messages ago.");
    } else {
        const bool viaMqtt = (rx->flags & 0x10) != 0;
        const int hopLimit = rx->flags & 0x07;
        const int hopStart = (rx->flags >> 5) & 0x07;
        const int hopsTaken = hopStart >= hopLimit ? hopStart - hopLimit : -1;
        lines.push_back(std::string("Received over: ") + (viaMqtt ? "MQTT" : "LoRa"));
        if (viaMqtt) {
            uint32_t gw = 0;
            if (mqttBridgeGatewayFor(from, packetId, gw)) {
                lines.push_back("Uplinked by: " + (gw == from ? std::string("the sender itself") : friendlyName(gw)));
            } else if (rx->relayNode != 0) {
                lines.push_back("Relayed to us by: " + relayName(rx->relayNode) + " (from MQTT)");
            } else {
                lines.push_back("Gateway: not known");
            }
        } else {
            if (hopStart > 0 && hopsTaken == 0) {
                lines.push_back("Relayed to us by: nobody, heard directly");
            } else if (rx->relayNode == 0) {
                // Firmware before Meshtastic 2.6 leaves relay_node unset.
                lines.push_back("Relayed to us by: not reported by the relaying node");
            } else if (rx->relayNode == (uint8_t)(from & 0xFF)) {
                lines.push_back("Relayed to us by: the sender itself");
            } else {
                lines.push_back("Relayed to us by: " + relayName(rx->relayNode));
            }
            char text[64];
            if (hopsTaken >= 0 && hopStart > 0) {
                snprintf(text, sizeof(text), "Hops: %d of %d", hopsTaken, hopStart);
                lines.push_back(text);
            }
            snprintf(text, sizeof(text), "Signal: SNR %.1f dB, RSSI %.0f dBm", (double)rx->snr, (double)rx->rssi);
            lines.push_back(text);
        }
    }
    corehost::push(info);
}

// nodesArchivedDetail() (src/ui/15_nodes_list_map.inc): what the index does
// not hold, for the node's details.
void nodestore::loadArchived(uint32_t nodeId) {
    corehost::ArchivedDetail d;
    d.id = nodeId;
    NodeEntry rec = {};
    d.found = nodeArchiveLoadFull(nodeId, rec);
    // (0, 0) is a place, but as a stored position it means never set.
    if (d.found && rec.hasPosition && (rec.latI != 0 || rec.lonI != 0)) {
        d.hasPosition = true;
        d.latI = rec.latI;
        d.lonI = rec.lonI;
        d.alt = rec.alt;
    }
    d.hasKey = d.found && rec.hasPubKey;
    corehost::push(d);
}

// The Nodes screen's Restore (src/ui/21_dm.inc): the whole record, read again
// rather than taken from the index, as the position and the key are what
// make it worth restoring.
void nodestore::restoreNode(uint32_t nodeId) {
    using Outcome = NodeActionResult::Outcome;
    NodeActionResult res{nodeId, NodeActionResult::Action::Restore, Outcome::Done};
    NodeEntry rec = {};
    if (Nodes.find(nodeId)) {
        // Heard again since it was listed: back already, and newer than the
        // archive's record.
    } else if (!nodeArchiveLoadFull(nodeId, rec)) {
        res.outcome = Outcome::Failed;
    } else if (NodeEntry *live = Nodes.upsert(nodeId)) {
        // A full list drops a node to make room, archived as any other is.
        *live = rec;
        live->nodeId = nodeId;   // upsert() owns the slot's identity
        Nodes.markRankingDirty();
        // upsert() saved the blank record it made; this saves the one put in it.
        Nodes.persist(nodeId);
    } else {
        res.outcome = Outcome::Full;
    }
    refresh();
    corehost::push(res);
}

void nodestore::acceptKey(uint32_t nodeId, const corehost::PublicKey &key) {
    decideKey(nodeId, key, true);
}

void nodestore::rejectKey(uint32_t nodeId, const corehost::PublicKey &key) {
    decideKey(nodeId, key, false);
}
