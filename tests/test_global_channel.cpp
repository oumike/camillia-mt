// SPDX-License-Identifier: GPL-3.0-or-later
// Host tests for src/global_channel.h: topics, gating and routing rules for the
// internet-only Global channel.
#include "../src/global_channel.h"

#include <stdio.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); g_fail = 1; } } while (0)

using namespace gch;

static void testConstants() {
    CHECK(!strcmp(kHost, "mqtt.sumat.org"));
    CHECK(kPort == 1883);
    CHECK(!strcmp(kRoot, "msh/US/Camillia"));
    CHECK(!strcmp(kChannelName, "Global"));
    // Not the Meshtastic default key, and not all zeros.
    bool allZero = true;
    for (size_t i = 0; i < sizeof(kPsk); i++) allZero = allZero && kPsk[i] == 0;
    CHECK(!allZero);
    CHECK(sizeof(kPsk) == 32);
}

static void testTopics() {
    char buf[80];
    CHECK(buildPublishTopic(buf, sizeof(buf), kChannelName, 0x1234abcdu));
    CHECK(!strcmp(buf, "msh/US/Camillia/2/e/Global/!1234abcd"));
    CHECK(buildPublishTopic(buf, sizeof(buf), kPkiChannel, 0x00000001u));
    CHECK(!strcmp(buf, "msh/US/Camillia/2/e/PKI/!00000001"));
    CHECK(buildSubscription(buf, sizeof(buf), kChannelName));
    CHECK(!strcmp(buf, "msh/US/Camillia/2/e/Global/#"));
    CHECK(buildSubscription(buf, sizeof(buf), kPkiChannel));
    CHECK(!strcmp(buf, "msh/US/Camillia/2/e/PKI/#"));

    char small[16];
    CHECK(!buildPublishTopic(small, sizeof(small), kChannelName, 1));
    CHECK(small[0] == 0);
    CHECK(!buildSubscription(small, sizeof(small), kChannelName));
    CHECK(!buildPublishTopic(nullptr, 0, kChannelName, 1));
}

static void testIsGlobalTopic() {
    CHECK(isGlobalTopic("msh/US/Camillia/2/e/Global/!1234abcd"));
    CHECK(isGlobalTopic("msh/US/Camillia/2/e/PKI/!1234abcd"));
    CHECK(!isGlobalTopic("msh/US/Camillia/2/e/LongFast/!1234abcd"));
    CHECK(!isGlobalTopic("msh/US/Camillia/2/e/Globalx/!1234abcd"));
    CHECK(!isGlobalTopic("msh/US/2/e/Global/!1234abcd"));
    CHECK(!isGlobalTopic("msh/US/Camillia/2/e/Global"));
    CHECK(!isGlobalTopic(""));
    CHECK(!isGlobalTopic(nullptr));
}

static void testClassify() {
    const uint32_t me = 0x11111111u, peer = 0x22222222u, bcast = 0xFFFFFFFFu;
    CHECK(classifyEnvelope("Global", bcast, me, peer, true) == Envelope::Channel);
    CHECK(classifyEnvelope("Global", me, me, peer, true) == Envelope::Channel);
    CHECK(classifyEnvelope("Global", bcast, me, peer, false) == Envelope::Drop);   // plaintext
    CHECK(classifyEnvelope("Global", bcast, me, me, true) == Envelope::Drop);      // our echo
    CHECK(classifyEnvelope("PKI", me, me, peer, true) == Envelope::PkiToUs);
    CHECK(classifyEnvelope("PKI", 0x33333333u, me, peer, true) == Envelope::Drop);
    CHECK(classifyEnvelope("PKI", bcast, me, peer, true) == Envelope::Drop);
    CHECK(classifyEnvelope("PKI", me, me, me, true) == Envelope::Drop);
    CHECK(classifyEnvelope("PKI", me, me, peer, false) == Envelope::Drop);
    CHECK(classifyEnvelope("LongFast", bcast, me, peer, true) == Envelope::Drop);
    CHECK(classifyEnvelope("", bcast, me, peer, true) == Envelope::Drop);
    CHECK(classifyEnvelope(nullptr, bcast, me, peer, true) == Envelope::Drop);
    CHECK(classifyEnvelope("Global", bcast, 0, peer, true) == Envelope::Drop);     // no identity yet
}

static void testGate() {
    Gate g{true, true, true, true, true, true};
    CHECK(shouldRun(g));
    Gate x = g; x.compiled = false;      CHECK(!shouldRun(x));
    x = g; x.wifiEnabled = false;        CHECK(!shouldRun(x));
    x = g; x.globalEnabled = false;      CHECK(!shouldRun(x));
    x = g; x.haveNodeId = false;         CHECK(!shouldRun(x));
    x = g; x.haveSsid = false;           CHECK(!shouldRun(x));
    x = g; x.staUp = false;              CHECK(!shouldRun(x));
}

static void testDmRoute() {
    CHECK(dmRoute(false, false, false) == DmRoute::Lora);
    CHECK(dmRoute(false, false, true) == DmRoute::Lora);
    CHECK(dmRoute(true, false, true) == DmRoute::Global);
    CHECK(dmRoute(true, false, false) == DmRoute::GlobalOffline);
    // Licensed: PKI is off, so the radio path stays.
    CHECK(dmRoute(true, true, true) == DmRoute::Lora);
    CHECK(dmRoute(true, true, false) == DmRoute::Lora);
}

static void testMarkViaGlobal() {
    CHECK(markViaGlobal(1000, 0));                                   // never heard on radio
    CHECK(!markViaGlobal(kRadioGraceMs, 1));                         // inside the grace
    CHECK(markViaGlobal(kRadioGraceMs + 2, 1));                      // just past it
    CHECK(!markViaGlobal(5000, 4000));
    // millis() wrap: heard 1 s before the wrap, now 1 s after it.
    CHECK(!markViaGlobal(1000, 0xFFFFFFFFu - 999));
}

static void testNodeInfoDue() {
    CHECK(nodeInfoDue(true, 10, 5, 900, true));                       // connect edge
    CHECK(nodeInfoDue(false, 10, 0, 900, false));                     // never sent while up
    CHECK(!nodeInfoDue(false, 100000, 50000, 900, true));             // 50 s of 900 s
    CHECK(nodeInfoDue(false, 950000, 50000, 900, true));              // 900 s elapsed
    CHECK(!nodeInfoDue(false, 950000, 50000, 0, true));               // interval off
    CHECK(nodeInfoDue(false, 5000, 0xFFFFFFFFu - 1000, 5, true));     // wrap, 6 s elapsed
}

static void testWrapChatTab() {
    // 8 mesh slots, Global at 10 (MESH_CHANNELS + 2), shown.
    CHECK(wrapChatTab(3, 8, 10, true) == 3);
    CHECK(wrapChatTab(8, 8, 10, true) == 10);    // up from 7 -> Global
    CHECK(wrapChatTab(11, 8, 10, true) == 0);    // up from Global -> 0
    CHECK(wrapChatTab(9, 8, 10, true) == 7);     // down from Global -> 7
    CHECK(wrapChatTab(-1, 8, 10, true) == 10);   // down from 0 -> Global
    CHECK(wrapChatTab(10, 8, 10, true) == 10);
    // Hidden: the mesh slots wrap on their own.
    CHECK(wrapChatTab(8, 8, 10, false) == 0);
    CHECK(wrapChatTab(-1, 8, 10, false) == 7);
    CHECK(wrapChatTab(10, 8, 10, false) == 0);
    CHECK(wrapChatTab(9, 8, 10, false) == 7);
}

static void testPersistsHistory() {
    // 8 mesh slots, DM at 8, Live at 9, Global at 10.
    CHECK(persistsHistory(0, 8, 10));
    CHECK(persistsHistory(7, 8, 10));
    CHECK(!persistsHistory(8, 8, 10));    // DM
    CHECK(!persistsHistory(9, 8, 10));    // Live
    CHECK(persistsHistory(10, 8, 10));    // Global
    CHECK(!persistsHistory(11, 8, 10));
    CHECK(!persistsHistory(-1, 8, 10));
    // Gate off: CHAN_GLOBAL is a negative sentinel, only mesh slots persist.
    CHECK(!persistsHistory(-100, 8, -100));
    CHECK(persistsHistory(3, 8, -100));
}

static void testChatTabAtRow() {
    // Global is listed first, above channel 0.
    CHECK(chatTabAtRow(0, 8, 10, true) == 10);
    CHECK(chatTabAtRow(1, 8, 10, true) == 0);
    CHECK(chatTabAtRow(8, 8, 10, true) == 7);
    // Hidden: rows are the mesh slots.
    CHECK(chatTabAtRow(0, 8, 10, false) == 0);
    CHECK(chatTabAtRow(7, 8, 10, false) == 7);
    // Stepping down the list from each row lands on the next row's tab, and
    // the last row wraps to the first: wrapChatTab follows the list order.
    for (int row = 0; row < 9; row++) {
        int here = chatTabAtRow(row, 8, 10, true);
        int next = chatTabAtRow((row + 1) % 9, 8, 10, true);
        CHECK(wrapChatTab(here + 1, 8, 10, true) == next);
        CHECK(wrapChatTab(next - 1, 8, 10, true) == here);
    }
}

static void testSharesLocation() {
    // master switch, Global on, Global's own Location flag, connected
    CHECK(sharesLocation(true, true, true, true));
    CHECK(!sharesLocation(false, true, true, true));   // master switch wins
    CHECK(!sharesLocation(true, false, true, true));   // Global disabled
    CHECK(!sharesLocation(true, true, false, true));   // Location off for Global
    CHECK(!sharesLocation(true, true, true, false));   // no internet: nothing sent
}

static void testPositionPrecision() {
    // Global's key ships in the source, so it gets the public-key ceiling.
    CHECK(positionPrecision(32, 13) == 13);
    CHECK(positionPrecision(13, 13) == 13);
    CHECK(positionPrecision(10, 13) == 10);
    CHECK(positionPrecision(0, 13) == 0);
}

static void testJoinStep() {
    // A node new to the node DB whose nodeinfo names it: announce with the name.
    CHECK(joinStep(true, false, false, false, JoinKind::NodeInfo, true) == JoinStep::AnnounceName);
    // Already known (LoRa or an earlier Global sighting): never announced, so
    // reboots and reconnects don't flood the chat.
    CHECK(joinStep(true, false, true, false, JoinKind::NodeInfo, true) == JoinStep::Ignore);
    CHECK(joinStep(true, false, true, false, JoinKind::Text, false) == JoinStep::Ignore);
    // Never ourselves, and nothing while join messages are off.
    CHECK(joinStep(true, true, false, false, JoinKind::NodeInfo, true) == JoinStep::Ignore);
    CHECK(joinStep(false, false, false, false, JoinKind::NodeInfo, true) == JoinStep::Ignore);
    CHECK(joinStep(false, false, true, true, JoinKind::Text, false) == JoinStep::Ignore);
    // New but unnamed: wait for its nodeinfo...
    CHECK(joinStep(true, false, false, false, JoinKind::Other, false) == JoinStep::Wait);
    CHECK(joinStep(true, false, false, false, JoinKind::NodeInfo, false) == JoinStep::Wait);
    // ...which, once it names the node (now known, still pending), announces it.
    CHECK(joinStep(true, false, true, true, JoinKind::NodeInfo, true) == JoinStep::AnnounceName);
    CHECK(joinStep(true, false, true, true, JoinKind::Other, false) == JoinStep::Wait);
    // A text with no name yet: the !hex id, so the join line precedes it.
    CHECK(joinStep(true, false, false, false, JoinKind::Text, false) == JoinStep::AnnounceId);
    CHECK(joinStep(true, false, true, true, JoinKind::Text, false) == JoinStep::AnnounceId);
    CHECK(joinStep(true, false, true, true, JoinKind::Text, true) == JoinStep::AnnounceName);
}

static void testJoinPending() {
    JoinPending p;
    CHECK(!p.contains(0x10));
    p.add(0x10);
    p.add(0x10);
    CHECK(p.contains(0x10));
    p.remove(0x10);
    CHECK(!p.contains(0x10));
    // Full: the oldest makes room.
    for (uint32_t i = 1; i <= JoinPending::kCap + 1; i++) p.add(i);
    CHECK(!p.contains(1));
    CHECK(p.contains(2));
    CHECK(p.contains(JoinPending::kCap + 1));
    p.add(0);   // never a node
    CHECK(!p.contains(0));
}

static void testFormatJoinLine() {
    char buf[64];
    CHECK(formatJoinLine(buf, sizeof(buf), "Alice Base", 0x1234abcdu));
    CHECK(!strcmp(buf, "Alice Base has joined the chat."));
    CHECK(formatJoinLine(buf, sizeof(buf), nullptr, 0x1234abcdu));
    CHECK(!strcmp(buf, "!1234abcd has joined the chat."));
    CHECK(formatJoinLine(buf, sizeof(buf), "", 0x0000000fu));
    CHECK(!strcmp(buf, "!0000000f has joined the chat."));
    char tiny[8];
    CHECK(!formatJoinLine(tiny, sizeof(tiny), "Alice", 1));
    CHECK(tiny[0] == 0);
}

int main() {
    testConstants();
    testTopics();
    testIsGlobalTopic();
    testClassify();
    testGate();
    testDmRoute();
    testMarkViaGlobal();
    testNodeInfoDue();
    testWrapChatTab();
    testPersistsHistory();
    testChatTabAtRow();
    testSharesLocation();
    testPositionPrecision();
    testJoinStep();
    testJoinPending();
    testFormatJoinLine();
    if (!g_fail) printf("global_channel: all tests passed\n");
    return g_fail;
}
