// SPDX-License-Identifier: GPL-3.0-or-later
#include "core_events.h"
#include <time.h>

namespace core {

static Listener *s_listeners[kMaxListeners];

bool addListener(Listener *l) {
    if (!l) return false;
    for (Listener *&slot : s_listeners) {
        if (slot == l) return true;
    }
    for (Listener *&slot : s_listeners) {
        if (!slot) {
            slot = l;
            return true;
        }
    }
    return false;
}

void removeListener(Listener *l) {
    for (Listener *&slot : s_listeners) {
        if (slot == l) slot = nullptr;
    }
}

void emitTextMessage(const TextMessage &m) {
    for (Listener *l : s_listeners) {
        if (l) l->onTextMessage(m);
    }
}

void emitAckChanged(uint32_t packetId, bool direct, AckState state) {
    if (!packetId) return;
    const AckChange c{packetId, direct, state};
    for (Listener *l : s_listeners) {
        if (l) l->onAckChanged(c);
    }
}

void emitNodeUpdated(uint32_t nodeId) {
    for (Listener *l : s_listeners) {
        if (l) l->onNodeUpdated(nodeId);
    }
}

void emitPacket(const MeshPacket &pkt) {
    for (Listener *l : s_listeners) {
        if (l) l->onPacket(pkt);
    }
}

void emitTelemetry(uint32_t from, const TelemetryInfo &t) {
    for (Listener *l : s_listeners) {
        if (l) l->onTelemetry(from, t);
    }
}

void emitRouting(const RoutingResult &r) {
    for (Listener *l : s_listeners) {
        if (l) l->onRouting(r);
    }
}

void emitTracerouteReply(const MeshPacket &pkt) {
    for (Listener *l : s_listeners) {
        if (l) l->onTracerouteReply(pkt);
    }
}

void emitAdminReply(const MeshPacket &pkt) {
    for (Listener *l : s_listeners) {
        if (l) l->onAdminReply(pkt);
    }
}

void emitKeyConflict(uint32_t nodeId) {
    for (Listener *l : s_listeners) {
        if (l) l->onKeyConflict(nodeId);
    }
}

void emitIdentityRefused(uint32_t nodeId, const UserInfo &claimed) {
    for (Listener *l : s_listeners) {
        if (l) l->onIdentityRefused(nodeId, claimed);
    }
}

void emitBeacon(const MeshPacket &pkt, const MeshBeaconPayload &b, int chanIdx) {
    for (Listener *l : s_listeners) {
        if (l) l->onBeacon(pkt, b, chanIdx);
    }
}

void emitBeaconText(uint32_t from, int chanIdx, const char *text) {
    for (Listener *l : s_listeners) {
        if (l) l->onBeaconText(from, chanIdx, text);
    }
}

void emitChatServerBatch(int chanIdx, int count) {
    for (Listener *l : s_listeners) {
        if (l) l->onChatServerBatch(chanIdx, count);
    }
}

uint32_t wallEpochNow() {
    const time_t now = time(nullptr);
    return (now >= 1700000000) ? (uint32_t)now : 0;
}

}  // namespace core
