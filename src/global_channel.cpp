// SPDX-License-Identifier: GPL-3.0-or-later
#include "global_channel.h"

#include <stdio.h>
#include <string.h>

namespace gch {

static bool fits(int n, size_t cap) { return n > 0 && (size_t)n < cap; }

bool buildPublishTopic(char *out, size_t cap, const char *chan, uint32_t nodeId) {
    if (!out || cap == 0 || !chan) return false;
    const int n = snprintf(out, cap, "%s/2/e/%s/!%08lx", kRoot, chan, (unsigned long)nodeId);
    if (fits(n, cap)) return true;
    out[0] = 0;
    return false;
}

bool buildSubscription(char *out, size_t cap, const char *chan) {
    if (!out || cap == 0 || !chan) return false;
    const int n = snprintf(out, cap, "%s/2/e/%s/#", kRoot, chan);
    if (fits(n, cap)) return true;
    out[0] = 0;
    return false;
}

static bool underChannel(const char *topic, const char *chan) {
    char prefix[48];
    const int n = snprintf(prefix, sizeof(prefix), "%s/2/e/%s/", kRoot, chan);
    if (!fits(n, sizeof(prefix))) return false;
    return strncmp(topic, prefix, (size_t)n) == 0;
}

bool isGlobalTopic(const char *topic) {
    if (!topic || !topic[0]) return false;
    return underChannel(topic, kChannelName) || underChannel(topic, kPkiChannel);
}

Envelope classifyEnvelope(const char *channelId, uint32_t to, uint32_t myNode,
                          uint32_t from, bool encrypted) {
    if (!channelId || !myNode || !encrypted || from == myNode) return Envelope::Drop;
    if (!strcmp(channelId, kChannelName)) return Envelope::Channel;
    if (!strcmp(channelId, kPkiChannel) && to == myNode) return Envelope::PkiToUs;
    return Envelope::Drop;
}

bool shouldRun(const Gate &g) {
    return g.compiled && g.wifiEnabled && g.globalEnabled && g.haveNodeId && g.haveSsid && g.staUp;
}

DmRoute dmRoute(bool lastHeardViaGlobal, bool licensed, bool globalUp) {
    if (!lastHeardViaGlobal || licensed) return DmRoute::Lora;
    return globalUp ? DmRoute::Global : DmRoute::GlobalOffline;
}

bool markViaGlobal(uint32_t nowMs, uint32_t lastRadioHeardMs) {
    if (lastRadioHeardMs == 0) return true;
    return (uint32_t)(nowMs - lastRadioHeardMs) > kRadioGraceMs;
}

bool nodeInfoDue(bool connectedEdge, uint32_t nowMs, uint32_t lastSentMs,
                 uint32_t intervalS, bool everSent) {
    if (connectedEdge || !everSent) return true;
    if (intervalS == 0) return false;
    return (uint32_t)(nowMs - lastSentMs) >= intervalS * 1000UL;
}

int wrapChatTab(int candidate, int meshCount, int globalSlot, bool globalShown) {
    if (candidate >= 0 && candidate < meshCount) return candidate;
    if (globalShown) {
        if (candidate == globalSlot) return globalSlot;
        if (candidate == meshCount) return globalSlot;          // up from the last mesh slot
        if (candidate == -1) return globalSlot;                 // down from slot 0
        if (candidate > globalSlot) return 0;                   // up from Global
        return meshCount - 1;                                   // down from Global
    }
    if (candidate < 0) return meshCount - 1;
    if (candidate == globalSlot - 1) return meshCount - 1;     // down from a hidden Global
    return 0;
}

int chatTabAtRow(int row, int meshCount, int globalSlot, bool globalShown) {
    (void)meshCount;
    if (!globalShown) return row;
    return row == 0 ? globalSlot : row - 1;
}

bool sharesLocation(bool masterShare, bool globalEnabled, bool globalShare, bool connected) {
    return masterShare && globalEnabled && globalShare && connected;
}

uint8_t positionPrecision(uint8_t bits, uint8_t publicMax) {
    return bits > publicMax ? publicMax : bits;
}

bool persistsHistory(int chanIdx, int meshCount, int globalSlot) {
    if (chanIdx >= 0 && chanIdx < meshCount) return true;
    return globalSlot >= 0 && chanIdx == globalSlot;
}

}  // namespace gch
