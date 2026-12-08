// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's node list, on the core thread (core_thread.h): the node table
// for the Nodes view, and what the Nodes screen does with a node
// (src/ui/17_nodes_actions.inc).
#include <Arduino.h>

#include <math.h>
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
#include "mesh_radio.h"
#include "node_db.h"

namespace {

using corehost::NodeActionResult;
using corehost::NodeInfo;

// Every packet heard changes the list; once a second is enough for a table.
constexpr uint32_t kServiceIntervalMs = 1000;

bool                  s_sent = false;
std::vector<NodeInfo> s_nodes;   // as last sent
bool                  s_imperial = false;
uint32_t              s_lastServiceMs = 0;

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

}  // namespace

void nodestore::service(uint32_t nowMs) {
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
