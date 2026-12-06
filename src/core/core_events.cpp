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

uint32_t wallEpochNow() {
    const time_t now = time(nullptr);
    return (now >= 1700000000) ? (uint32_t)now : 0;
}

}  // namespace core
