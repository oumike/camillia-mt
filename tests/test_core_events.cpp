// SPDX-License-Identifier: GPL-3.0-or-later
// test-deps: core/core_events.cpp
#include "../src/core/core_events.h"

#include <stdio.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); g_fail = 1; } } while (0)

struct Rec : core::Listener {
    int texts = 0, acks = 0, nodes = 0;
    uint32_t lastPacket = 0, lastNode = 0;
    bool lastDirect = false;
    core::AckState lastAck = core::AckState::None;
    char lastText[32] = {};
    void onTextMessage(const core::TextMessage &m) override {
        texts++;
        lastPacket = m.packetId;
        snprintf(lastText, sizeof(lastText), "%s", m.text);
    }
    void onAckChanged(const core::AckChange &c) override {
        acks++;
        lastPacket = c.packetId;
        lastDirect = c.direct;
        lastAck = c.state;
    }
    void onNodeUpdated(uint32_t id) override {
        nodes++;
        lastNode = id;
    }
};

// Every registered listener hears each event; one removed hears no more.
static void testFanOut() {
    Rec a, b;
    CHECK(core::addListener(&a));
    CHECK(core::addListener(&b));
    core::TextMessage m{};
    m.packetId = 7;
    m.text = "hello";
    core::emitTextMessage(m);
    CHECK(a.texts == 1 && b.texts == 1 && strcmp(b.lastText, "hello") == 0);
    core::emitAckChanged(7, true, core::AckState::Acked);
    CHECK(a.acks == 1 && a.lastDirect && a.lastAck == core::AckState::Acked);
    core::removeListener(&a);
    core::emitNodeUpdated(42);
    CHECK(a.nodes == 0 && b.nodes == 1 && b.lastNode == 42);
    core::removeListener(&b);
}

// Re-adding is not a second subscription, and packet id 0 is never an ACK.
static void testDuplicateAndZeroAck() {
    Rec a;
    CHECK(core::addListener(&a));
    CHECK(core::addListener(&a));
    core::emitNodeUpdated(1);
    CHECK(a.nodes == 1);
    core::emitAckChanged(0, false, core::AckState::Naked);
    CHECK(a.acks == 0);
    core::removeListener(&a);
}

// The table is fixed; a listener past it is refused, and a freed slot is reused.
static void testCapacity() {
    Rec r[core::kMaxListeners + 1];
    for (size_t i = 0; i < core::kMaxListeners; i++) CHECK(core::addListener(&r[i]));
    CHECK(!core::addListener(&r[core::kMaxListeners]));
    CHECK(!core::addListener(nullptr));
    core::removeListener(&r[0]);
    CHECK(core::addListener(&r[core::kMaxListeners]));
    for (Rec &x : r) core::removeListener(&x);
}

int main() {
    testFanOut();
    testDuplicateAndZeroAck();
    testCapacity();
    printf(g_fail ? "FAILED\n" : "ok\n");
    return g_fail;
}
