// Host test for src/cs_client.cpp: the camillia chat server client's
// decisions (discovery, scheduling, cursors, notices). Build and run with
// tests/run.sh.
// test-deps: cs_proto.cpp sha256_portable.cpp
#include "../src/cs_client.h"

#include <stdio.h>
#include <string.h>

using namespace csc;

static int g_fail = 0;
static int g_run = 0;

static void ok(bool cond, const char *what) {
    g_run++;
    if (!cond) {
        g_fail++;
        printf("  FAIL  %s\n", what);
    }
}

static const uint32_t ME_IDS[3] = {0x1111, 0, 0x3333};   // local channels 0 and 2 in use
static const uint32_t SERVER = 0xC5C5C5C5;
static const uint32_t MIN = 60UL * 1000;

static csp::Type typeOf(const Send &s) {
    csp::Type t = csp::DISCOVER;
    csp::peekType(s.payload, s.len, t);
    return t;
}

static Anchor anchorFor(int chanIdx) { return Anchor{0xA000u + (uint32_t)chanIdx, 0xB000u + (uint32_t)chanIdx}; }

static csp::Announce announce(const char *shortName, std::initializer_list<uint32_t> ids) {
    csp::Announce a{};
    strncpy(a.shortName, shortName, 4);
    for (uint32_t id : ids) a.ch[a.count++].id = id;
    return a;
}

static void batch(Client &c, uint32_t from, int chanIdx, uint32_t epoch, uint8_t flags,
                  std::initializer_list<uint32_t> seqs, uint32_t nowMs, int *returned = nullptr) {
    csp::BatchHeader h{epoch, flags, 0, (uint8_t)seqs.size()};
    csp::Item items[16] = {};
    int n = 0;
    for (uint32_t s : seqs) { items[n].seq = s; items[n].from = 0x77; items[n].packetId = s; n++; }
    int r = c.onBatch(from, chanIdx, h, items, (uint8_t)n, nowMs);
    if (returned) *returned = r;
}

// A client with SERVER known and its channels learned (hops 2, channels 0 and 2).
static void knownServer(Client &c, Mode mode, uint32_t nowMs = 0) {
    ChannelState saved[3] = {{7, 40}, {0, 0}, {0, 0}};
    c.begin(mode, SERVER, false, ME_IDS, 3, saved, nowMs);
    c.onAnnounce(SERVER, 2, announce("RiCs", {0x1111, 0x3333}), nowMs);
}

static void testOffModeSendsNothing() {
    Client c;
    c.begin(MODE_OFF, 0, false, ME_IDS, 3, nullptr, 0);
    Send s;
    bool any = false;
    for (uint32_t t = 0; t <= 120 * MIN; t += MIN) any |= c.poll(t, anchorFor, s);
    ok(!any, "off: nothing sent in 2 h");
}

static void testNoServerDiscoversAtBootAndHourly() {
    Client c;
    c.begin(MODE_AUTO, 0, false, ME_IDS, 3, nullptr, 0);
    Send s;
    ok(c.poll(0, anchorFor, s), "discover at boot");
    ok(s.to == 0xFFFFFFFF && s.chanIdx == -1 && s.hopLimit == DISCOVERY_HOPS && typeOf(s) == csp::DISCOVER,
       "boot discover is a broadcast on the discovery channel, hop 3");
    bool early = false;
    for (uint32_t t = MIN; t < 60 * MIN; t += MIN) early |= c.poll(t, anchorFor, s);
    ok(!early, "no second discover within the hour");
    ok(c.poll(60 * MIN, anchorFor, s) && typeOf(s) == csp::DISCOVER, "discover again at 60 min");
}

static void testAdoptsFirstMatchingAnnounce() {
    Client c;
    c.begin(MODE_AUTO, 0, false, ME_IDS, 3, nullptr, 0);
    c.onAnnounce(0xAAAA, 1, announce("NOPE", {0x9999}), 0);
    ok(c.serverId() == 0, "announce without a matching channel ignored");
    ok(c.takeNotice() == NOTICE_NONE, "no notice for an ignored announce");
    c.onAnnounce(0xBBBB, 1, announce("GOOD", {0x9999, 0x3333}), 0);
    ok(c.serverId() == 0xBBBB && !c.manual(), "first matching announce adopted, not manual");
    ok(c.takeNotice() == NOTICE_FOUND, "found notice");
    ok(c.serverHasChannel(2) && !c.serverHasChannel(0), "server channels matched by id");
    c.onAnnounce(0xCCCC, 0, announce("LATE", {0x1111}), 0);
    ok(c.serverId() == 0xBBBB, "a later announce does not replace the server");
}

static void testManualServerUnreachableNoticeOnceNeverReplaced() {
    Client c;
    c.begin(MODE_AUTO, 0, false, ME_IDS, 3, nullptr, 0);
    c.setServer(0xDEAD, true, 0);
    ok(c.manual(), "manual flag set");
    c.onAnnounce(0xBEEF, 0, announce("OTHR", {0x1111}), 0);
    ok(c.serverId() == 0xDEAD, "manual server not replaced by another announce");

    Send s;
    uint32_t t = 0;
    int notices = 0;
    for (int attempt = 0; attempt < 4; attempt++) {
        ok(c.poll(t, anchorFor, s) && s.to == 0xDEAD && typeOf(s) == csp::DISCOVER && s.hopLimit == MAX_HOPS,
           "unicast discover to the manual server, hop 7");
        t += REPLY_TIMEOUT_MS;
        c.poll(t, anchorFor, s);          // registers the first timeout
        ok(c.poll(t, anchorFor, s) && s.to == 0xDEAD && typeOf(s) == csp::DISCOVER, "discover re-asked once");
        t += REPLY_TIMEOUT_MS;
        c.poll(t, anchorFor, s);          // the re-ask times out too
        if (c.takeNotice() == NOTICE_UNREACHABLE) notices++;
        t += AUTO_INTERVAL_MS;            // next automatic attempt
    }
    ok(notices == 1, "unreachable notice raised exactly once after 3 misses");
    ok(c.serverId() == 0xDEAD, "manual server kept after misses");
    c.onAnnounce(0xDEAD, 1, announce("DEAD", {0x1111}), t);
    ok(c.takeNotice() == NOTICE_REACHABLE, "reachable notice when it answers again");
}

static void testAutoBootSync() {
    Client c;
    ChannelState saved[3] = {{7, 40}, {0, 0}, {0, 0}};
    c.begin(MODE_AUTO, SERVER, false, ME_IDS, 3, saved, 0);
    Send s;
    ok(c.poll(0, anchorFor, s) && s.to == SERVER && typeOf(s) == csp::DISCOVER && s.hopLimit == MAX_HOPS,
       "persisted server with unknown channels: unicast discover first");
    c.onAnnounce(SERVER, 2, announce("RiCs", {0x1111, 0x3333}), 1000);
    ok(c.poll(1000, anchorFor, s), "request after announce");
    csp::Request r{};
    ok(typeOf(s) == csp::REQUEST && csp::decodeRequest(s.payload, s.len, r), "it is a REQUEST");
    ok(s.to == SERVER && s.chanIdx == 0 && s.hopLimit == 3, "channel 0 first, hop = hops + 1");
    ok(r.epoch == 7 && r.cursor == 40 && r.anchorFrom == 0xA000 && r.anchorId == 0xB000,
       "carries saved epoch/cursor and the anchor");
    ok(!c.poll(2000, anchorFor, s), "waits for the reply");
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {41, 42}, 3000);
    ok(c.poll(3000, anchorFor, s) && s.chanIdx == 2 && typeOf(s) == csp::REQUEST, "then channel 2");
}

static void testMoreReasksAfter30s() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    c.poll(0, anchorFor, s);
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST | csp::FLAG_MORE, {41}, 1000);
    ok(!c.poll(1000 + MORE_DELAY_MS - 100, anchorFor, s), "not before 30 s");
    ok(c.poll(1000 + MORE_DELAY_MS, anchorFor, s) && s.chanIdx == 0, "same channel again at 30 s");
    csp::Request r{};
    csp::decodeRequest(s.payload, s.len, r);
    ok(r.cursor == 41, "with the advanced cursor");
}

static void testAutoResyncEvery15Min() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    c.poll(0, anchorFor, s);
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {}, 1000);
    c.poll(1000, anchorFor, s);
    batch(c, SERVER, 2, 3, csp::FLAG_FIRST | csp::FLAG_LAST, {}, 2000);   // round done at 2000
    ok(!c.poll(2000 + AUTO_INTERVAL_MS - 1000, anchorFor, s), "no round before 15 min");
    ok(c.poll(2000 + AUTO_INTERVAL_MS, anchorFor, s) && typeOf(s) == csp::REQUEST, "round at 15 min");
}

static void testManualModeNoAutoSync() {
    Client c;
    knownServer(c, MODE_MANUAL);
    Send s;
    bool any = false;
    for (uint32_t t = 0; t <= 60 * MIN; t += MIN) any |= c.poll(t, anchorFor, s);
    ok(!any, "manual-only: nothing sent on its own, boot included");
    const char *why = nullptr;
    uint32_t t = 61 * MIN;
    ok(c.checkNow(t, &why), "check now accepted");
    ok(c.poll(t, anchorFor, s) && typeOf(s) == csp::REQUEST, "check now sends a request");
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {}, t);
    c.poll(t, anchorFor, s);
    batch(c, SERVER, 2, 3, csp::FLAG_FIRST | csp::FLAG_LAST, {}, t);
    ok(!c.checkNow(t + 4 * MIN, &why) && why && strcmp(why, "cooldown") == 0, "second check within 5 min refused");
    ok(c.checkNow(t + CHECK_COOLDOWN_MS, &why), "accepted again at 5 min");
}

static void testCheckNowReasons() {
    Client c;
    const char *why = nullptr;
    c.begin(MODE_OFF, SERVER, false, ME_IDS, 3, nullptr, 0);
    ok(!c.checkNow(0, &why) && strcmp(why, "off") == 0, "off");
    knownServer(c, MODE_AUTO);
    Send s;
    c.poll(0, anchorFor, s);
    ok(!c.checkNow(1000, &why) && strcmp(why, "busy") == 0, "busy during a round");
}

// With no server yet, a check pulls the hourly DISCOVER forward instead of
// being refused, and shares the 5-minute cooldown with ordinary checks.
static void testCheckNowSearchesWithNoServer() {
    Client c;
    c.begin(MODE_MANUAL, 0, false, ME_IDS, 3, nullptr, 0);
    Send s;
    ok(c.poll(0, anchorFor, s) && typeOf(s) == csp::DISCOVER && s.to == 0xFFFFFFFF, "boot discover");
    const uint32_t t = 10 * MIN;
    ok(!c.poll(t, anchorFor, s), "next discover is an hour out");
    const char *why = nullptr;
    ok(c.checkNow(t, &why) && why && strcmp(why, "searching") == 0, "check with no server searches");
    ok(c.poll(t, anchorFor, s) && typeOf(s) == csp::DISCOVER && s.to == 0xFFFFFFFF
           && s.hopLimit == DISCOVERY_HOPS, "search broadcasts a discover now");
    ok(!c.poll(t + MIN, anchorFor, s), "then back to the hourly schedule");
    ok(!c.checkNow(t + 4 * MIN, &why) && why && strcmp(why, "cooldown") == 0, "search shares the cooldown");
    ok(c.checkNow(t + CHECK_COOLDOWN_MS, &why) && why && strcmp(why, "searching") == 0, "allowed again at 5 min");

    c.setServer(SERVER, true, t + CHECK_COOLDOWN_MS);
    ok(!c.checkNow(t + CHECK_COOLDOWN_MS + MIN, &why) && strcmp(why, "cooldown") == 0, "cooldown carries over to a found server");
    ok(c.checkNow(t + 2 * CHECK_COOLDOWN_MS, &why) && why == nullptr, "with a server, why is null on success");
}

static void testGapStopsCursor() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    c.poll(0, anchorFor, s);
    int r1 = 0, r2 = 0, r3 = 0;
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST, {1, 2, 3}, 100, &r1);
    batch(c, SERVER, 0, 7, 0, {4, 5}, 200, &r2);
    batch(c, SERVER, 0, 7, csp::FLAG_LAST | csp::FLAG_MORE, {8, 9}, 300, &r3);   // 6-7 lost
    ok(c.state(0).cursor == 5, "cursor stops before the gap");
    ok(r1 + r2 + r3 == 7, "every received item is returned for posting");
    ok(c.poll(300 + MORE_DELAY_MS, anchorFor, s), "re-request after MORE");
    csp::Request r{};
    csp::decodeRequest(s.payload, s.len, r);
    ok(r.cursor == 5, "re-request starts after the gap");
}

static void testBatchItemsReturnedEvenOnGap() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    c.poll(0, anchorFor, s);
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST, {1}, 100);
    int r = 0;
    batch(c, SERVER, 0, 7, csp::FLAG_LAST, {5, 6}, 200, &r);
    ok(r == 2, "gap packet's items still returned");
}

static void testNewEpochResetsCursor() {
    Client c;
    knownServer(c, MODE_AUTO);   // saved {7, 40}
    Send s;
    c.poll(0, anchorFor, s);
    batch(c, SERVER, 0, 9, csp::FLAG_FIRST | csp::FLAG_LAST, {1, 2}, 100);
    ok(c.state(0).epoch == 9 && c.state(0).cursor == 2, "new epoch adopted, cursor from the batch");
    ok(c.takeStatesDirty(), "state change flagged for saving");
}

static void testIgnoresBatchFromOtherNodeOrUnmatchedChannel() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    c.poll(0, anchorFor, s);
    c.takeStatesDirty();
    batch(c, 0x1234, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {41}, 100);
    batch(c, SERVER, 1, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {41}, 100);   // channel 1 not shared
    ok(c.state(0).cursor == 40 && !c.takeStatesDirty(), "no state change");
    ok(!c.poll(200, anchorFor, s), "still waiting: those did not answer the request");
}

static void testEmptyBatchCountsAsAnswered() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    c.poll(0, anchorFor, s);
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {}, 100);
    ok(c.poll(100, anchorFor, s) && s.chanIdx == 2, "empty LAST batch moves on to the next channel");
    ok(c.takeNotice() == NOTICE_NONE, "no unreachable notice");
}

static void testSetServerResetsStates() {
    Client c;
    knownServer(c, MODE_AUTO);
    c.takeStatesDirty();
    c.setServer(0x4444, true, 0);
    ok(c.state(0).epoch == 0 && c.state(0).cursor == 0 && c.state(2).cursor == 0, "states reset");
    ok(c.takeStatesDirty(), "reset flagged for saving");
    c.clearServer(0);
    ok(c.serverId() == 0 && !c.manual(), "cleared");
}

static void testDisplayEpochFromAge() {
    ok(displayEpoch(1000, true, 100) == 900, "now - age");
    ok(displayEpoch(1000, true, csp::AGE_UNKNOWN) == 0, "unknown age → 0");
    ok(displayEpoch(1000, false, 100) == 0, "clock not set → 0");
    ok(displayEpoch(50, true, 100) == 0, "age beyond the epoch → 0");
}

static void testHoldOwnTxWhileAwaitingReply() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    ok(!c.holdOwnTx(0), "nothing outstanding: no hold");
    ok(c.poll(0, anchorFor, s) && typeOf(s) == csp::REQUEST, "request sent");
    ok(c.holdOwnTx(1000), "hold just after the request");
    ok(c.holdOwnTx(HOLD_OWN_TX_MS - 1), "hold until the window ends");
    ok(!c.holdOwnTx(HOLD_OWN_TX_MS), "hold released after the window, reply or not");
    ok(c.poll(2000, anchorFor, s) == false, "still waiting");
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {}, 2000);
    ok(!c.holdOwnTx(2000), "reply in: hold released");
}

static void testRequestTimeoutRetriesSameChannelOnce() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    ok(c.poll(0, anchorFor, s) && s.chanIdx == 0, "request channel 0");
    uint32_t t = REPLY_TIMEOUT_MS;
    c.poll(t, anchorFor, s);   // registers the timeout
    ok(c.poll(t, anchorFor, s) && s.chanIdx == 0 && typeOf(s) == csp::REQUEST,
       "first timeout: channel 0 asked again");
    ok(c.takeNotice() == NOTICE_NONE, "a retried miss raises no notice");
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {41}, t + 1000);
    ok(c.state(0).cursor == 41, "retry's reply accepted");
    ok(c.poll(t + 1000, anchorFor, s) && s.chanIdx == 2, "round carries on to channel 2");

    t += 1000 + REPLY_TIMEOUT_MS;
    c.poll(t, anchorFor, s);   // channel 2 times out
    ok(c.poll(t, anchorFor, s) && s.chanIdx == 2, "channel 2 retried");
    t += REPLY_TIMEOUT_MS;
    c.poll(t, anchorFor, s);   // the retry times out too
    ok(!c.poll(t, anchorFor, s), "second miss on the same channel ends the round");
}

static void testDiscoveryAndDeadlineRollover() {
    const uint32_t start = UINT32_MAX - 1000u;
    Client c;
    c.begin(MODE_AUTO, 0, false, ME_IDS, 3, nullptr, start);
    Send s;
    ok(c.poll(start, anchorFor, s), "discover before millis rollover");
    uint32_t ids[csp::MAX_DISCOVER_CHANNELS] = {};
    uint8_t count = 0; bool hasList = false;
    ok(csp::decodeDiscover(s.payload, s.len, ids, count, hasList)
       && hasList && count == 2 && ids[0] == 0x1111 && ids[1] == 0x3333,
       "discovery contains only enabled channel IDs");
    ok(!c.poll(start + DISCOVERY_INTERVAL_MS - 1, anchorFor, s),
       "discovery waits the entire interval across rollover");
    ok(c.poll(start + DISCOVERY_INTERVAL_MS, anchorFor, s), "discovery deadline survives rollover");

    knownServer(c, MODE_AUTO, start);
    ok(c.poll(start, anchorFor, s), "request before rollover");
    ok(c.holdOwnTx(start + HOLD_OWN_TX_MS - 1) && !c.holdOwnTx(start + HOLD_OWN_TX_MS),
       "TX hold deadline survives rollover");
    const uint32_t deadline = start + REPLY_TIMEOUT_MS;
    ok(!c.poll(deadline - 1, anchorFor, s), "request does not time out early across rollover");
    ok(!c.poll(deadline, anchorFor, s), "deadline registers timeout without sending twice");
    ok(c.poll(deadline, anchorFor, s) && s.chanIdx == 0, "rollover timeout retries same channel");
}

static void testCheckCooldownRollover() {
    const uint32_t start = UINT32_MAX - 1000u;
    Client c;
    c.begin(MODE_MANUAL, 0, false, ME_IDS, 3, nullptr, start);
    const char *why = nullptr;
    ok(c.checkNow(start, &why), "manual search starts before rollover");
    ok(!c.checkNow(start + CHECK_COOLDOWN_MS - 1, &why) && !strcmp(why, "cooldown"),
       "manual search cooldown not shortened by rollover");
    ok(c.checkNow(start + CHECK_COOLDOWN_MS, &why), "manual search allowed at wrapped deadline");
}

static void testDisableCancelsInFlightAndResumeStartsFresh() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    ok(c.poll(0, anchorFor, s), "request in flight");
    c.setMode(MODE_OFF, 100);
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {41}, 200);
    ok(c.state(0).cursor == 40 && !c.holdOwnTx(200), "off mode ignores late reply and releases TX");
    ok(!c.poll(AUTO_INTERVAL_MS, anchorFor, s), "off mode does not resume a pending round");
    c.setMode(MODE_AUTO, AUTO_INTERVAL_MS);
    ok(c.poll(AUTO_INTERVAL_MS, anchorFor, s) && s.chanIdx == 0,
       "auto resumes with a new request for the original channel");
    csp::Request request{};
    ok(csp::decodeRequest(s.payload, s.len, request) && request.cursor == 40,
       "late reply did not move the persisted cursor");
}

static void testHopCapAndAbsentAnchor() {
    Client c;
    c.begin(MODE_AUTO, SERVER, false, ME_IDS, 3, nullptr, 0);
    c.onAnnounce(SERVER, 255, announce("FAR", {0x1111}), 0);
    Send s;
    ok(c.poll(0, {}, s) && s.hopLimit == 7, "unknown or excessive hop count is capped");
    csp::Request r{};
    ok(csp::decodeRequest(s.payload, s.len, r) && r.anchorFrom == 0 && r.anchorId == 0,
       "absent history callback sends an empty anchor");
}

static void testServerCancelEndsRoundUntilNextSchedule() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    c.poll(0, anchorFor, s);                                   // asks for channel 0
    c.onCancel(0x9999, 1000);                                  // not our server
    ok(c.takeNotice() == NOTICE_NONE, "cancel from another node ignored");
    c.onCancel(SERVER, 1000);
    ok(c.takeNotice() == NOTICE_CANCELLED, "cancel noticed");
    ok(!c.holdOwnTx(1000), "no longer waiting for a reply");
    bool any = false;
    for (uint32_t t = 1000; t < 1000 + AUTO_INTERVAL_MS; t += 5000) any |= c.poll(t, anchorFor, s);
    ok(!any, "no request until the next scheduled round");
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {41}, 2000);
    ok(c.state(0).cursor == 40, "a late batch is not taken");
    ok(c.poll(1000 + AUTO_INTERVAL_MS, anchorFor, s) && typeOf(s) == csp::REQUEST && s.chanIdx == 0,
       "next round 15 min after the cancel");
    c.onCancel(SERVER, 1000 + AUTO_INTERVAL_MS + 100);
    c.takeNotice();
    c.onCancel(SERVER, 1000 + AUTO_INTERVAL_MS + 200);         // a repeat: nothing left to cancel
    ok(c.takeNotice() == NOTICE_NONE, "repeat cancel not noticed twice");
}

static void testServerCancelDuringMoreDelay() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    c.poll(0, anchorFor, s);
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST | csp::FLAG_MORE, {41}, 1000);
    c.onCancel(SERVER, 2000);                                  // between requests
    ok(c.takeNotice() == NOTICE_CANCELLED, "cancel between requests noticed");
    ok(!c.poll(1000 + MORE_DELAY_MS, anchorFor, s), "no MORE re-ask after cancel");
    ok(c.state(0).cursor == 41, "cursor kept");
    const char *why = nullptr;
    ok(c.checkNow(3000, &why) && c.poll(3000, anchorFor, s), "Check now still works");
}

// A DISCOVER sent to a known server is a request like any other: a missed
// ANNOUNCE gets one re-ask before the round counts as unanswered.
static void testDirectedDiscoverIsRetriedOnce() {
    Client c;
    c.begin(MODE_AUTO, SERVER, true, ME_IDS, 3, nullptr, 0);
    Send s;
    ok(c.poll(0, anchorFor, s) && s.to == SERVER && typeOf(s) == csp::DISCOVER, "directed discover");
    uint32_t t = REPLY_TIMEOUT_MS;
    c.poll(t, anchorFor, s);   // registers the timeout
    ok(c.poll(t, anchorFor, s) && s.to == SERVER && typeOf(s) == csp::DISCOVER,
       "first miss: discover sent again");
    ok(c.failedRounds() == 0, "not a failed round yet");
    t += REPLY_TIMEOUT_MS;
    c.poll(t, anchorFor, s);
    ok(!c.poll(t, anchorFor, s), "second miss ends the round");
    ok(c.failedRounds() == 1, "round with no answer failed");
}

// One channel answered, the next timed out twice: the server is alive, the
// round is not a failure.
static void testPartialRoundIsNotFailure() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    ok(c.poll(0, anchorFor, s) && s.chanIdx == 0, "channel 0 asked");
    batch(c, SERVER, 0, 7, csp::FLAG_FIRST | csp::FLAG_LAST, {41}, 1000);
    ok(c.poll(1000, anchorFor, s) && s.chanIdx == 2, "channel 2 asked");
    uint32_t t = 1000 + REPLY_TIMEOUT_MS;
    c.poll(t, anchorFor, s);
    ok(c.poll(t, anchorFor, s) && s.chanIdx == 2, "channel 2 retried");
    t += REPLY_TIMEOUT_MS;
    c.poll(t, anchorFor, s);
    ok(!c.poll(t, anchorFor, s), "round ended");
    ok(c.failedRounds() == 0, "partial round is not a failure");
}

static void testScanSendsTwoDiscovers() {
    Client c;
    knownServer(c, MODE_MANUAL);
    Send s;
    c.startScan(0);
    ok(c.scanActive() && c.scanEndsAtMs() == SCAN_MS, "scan running, ends at 30 s");
    ok(c.poll(0, anchorFor, s) && s.to == 0xFFFFFFFF && s.chanIdx == -1 && s.hopLimit == DISCOVERY_HOPS
           && typeOf(s) == csp::DISCOVER, "first broadcast discover at 0 s");
    ok(!c.poll(14000, anchorFor, s), "nothing at 14 s");
    ok(c.poll(SCAN_SECOND_MS, anchorFor, s) && s.to == 0xFFFFFFFF && typeOf(s) == csp::DISCOVER,
       "second broadcast discover at 15 s");
    ok(!c.poll(20000, anchorFor, s), "nothing more");
    c.poll(SCAN_MS, anchorFor, s);
    ok(!c.scanActive() && c.scanDone(), "done at 30 s");
}

static void testScanHitKeepsSharedNamesAndSignal() {
    Client c;
    knownServer(c, MODE_MANUAL);
    Send s;
    c.startScan(0);
    c.poll(0, anchorFor, s);
    csp::Announce a1 = announce("ONE", {0x3333, 0x1111});
    strcpy(a1.ch[0].name, "Second");
    strcpy(a1.ch[1].name, "First");
    c.onAnnounce(0xAAAA, 1, a1, 1000, -91, 6.5f);
    ScanHit h[SCAN_CAP];
    c.scanResults(h, SCAN_CAP);
    ok(h[0].shared == 2 && !strcmp(h[0].sharedNames[0], "First") && !strcmp(h[0].sharedNames[1], "Second"),
       "shared names in local channel order");
    csp::Announce a2 = announce("ONE", {0x1111});
    strcpy(a2.ch[0].name, "Renamed");
    c.onAnnounce(0xAAAA, 2, a2, 2000, -80, -3.25f);
    c.scanResults(h, SCAN_CAP);
    ok(h[0].shared == 1 && !strcmp(h[0].sharedNames[0], "Renamed"), "newest announce's names kept");
    ok(h[0].rssi == -80 && h[0].snr == -3.25f, "newest announce's signal kept");
}

static void testScanHitSharedNameElevenChars() {
    Client c;
    knownServer(c, MODE_MANUAL);
    Send s;
    c.startScan(0);
    c.poll(0, anchorFor, s);
    csp::Announce a = announce("ONE", {0x1111});
    memset(a.ch[0].name, 'x', sizeof(a.ch[0].name));   // no terminator on the wire copy
    c.onAnnounce(0xAAAA, 1, a, 1000);
    ScanHit h[SCAN_CAP];
    c.scanResults(h, SCAN_CAP);
    ok(strlen(h[0].sharedNames[0]) == 11, "full-width name stays terminated");
}

static void testScanCollectsServers() {
    Client c;
    knownServer(c, MODE_MANUAL);
    Send s;
    c.startScan(0);
    c.poll(0, anchorFor, s);
    c.onAnnounce(0xAAAA, 1, announce("ONE", {0x1111}), 1000);
    c.onAnnounce(0xBBBB, 4, announce("TWO", {0x9999}), 2000);
    c.onAnnounce(0xAAAA, 2, announce("UNO", {0x1111, 0x3333}), 16000);
    ScanHit h[SCAN_CAP];
    int n = c.scanResults(h, SCAN_CAP);
    ok(n == 2, "two servers heard");
    ok(h[0].node == 0xAAAA && !strcmp(h[0].shortName, "UNO") && h[0].hops == 2 && h[0].shared == 2,
       "newest announce from a node kept");
    ok(h[1].node == 0xBBBB && h[1].hops == 4 && h[1].shared == 0, "server sharing none still listed");
    ok(c.serverId() == SERVER, "scan never changes the server");
}

static void testScanEndsActiveRoundQuietly() {
    Client c;
    knownServer(c, MODE_AUTO);
    Send s;
    ok(c.poll(0, anchorFor, s) && typeOf(s) == csp::REQUEST, "round in progress");
    c.startScan(1000);
    bool req = false;
    for (uint32_t t = 1000; t <= 1000 + SCAN_MS; t += 1000)
        if (c.poll(t, anchorFor, s) && typeOf(s) == csp::REQUEST) req = true;
    ok(!req, "no request during the scan");
    ok(c.takeNotice() == NOTICE_NONE && c.failedRounds() == 0, "no notice, not a failed round");
    ok(!c.poll(1000 + AUTO_INTERVAL_MS - 1000, anchorFor, s), "no round before 15 min");
    ok(c.poll(1000 + AUTO_INTERVAL_MS, anchorFor, s) && typeOf(s) == csp::REQUEST, "round 15 min after the scan began");
}

static void testScanWithNoServerDoesNotAdopt() {
    Client c;
    c.begin(MODE_AUTO, 0, false, ME_IDS, 3, nullptr, 0);
    c.startScan(0);
    c.onAnnounce(0xBBBB, 1, announce("GOOD", {0x3333}), 1000);
    ok(c.serverId() == 0 && c.takeNotice() == NOTICE_NONE, "scan does not adopt");
    c.cancelScan();
    ok(!c.scanActive() && !c.scanDone(), "cancelled");
    c.onAnnounce(0xBBBB, 1, announce("GOOD", {0x3333}), 2000);
    ok(c.serverId() == 0xBBBB && c.takeNotice() == NOTICE_FOUND, "first-found resumes after cancel");
    ok(!strcmp(c.serverShortName(), "GOOD"), "server short name kept from its announce");
}

static void testCancelScanClearsResults() {
    Client c;
    knownServer(c, MODE_MANUAL);
    c.startScan(0);
    c.onAnnounce(0xAAAA, 1, announce("ONE", {0x1111}), 1000);
    c.cancelScan();
    ScanHit h[SCAN_CAP];
    ok(c.scanResults(h, SCAN_CAP) == 0 && !c.scanDone(), "results cleared");
    c.startScan(2000);
    Send s;
    c.poll(2000, anchorFor, s);
    c.poll(2000 + SCAN_MS, anchorFor, s);
    ok(c.scanDone() && c.scanResults(h, SCAN_CAP) == 0, "a new scan starts empty");
}

// Drives one failed round against the current server: the request and its
// re-ask both time out. Returns the time the round ended.
static uint32_t failRound(Client &c, uint32_t t) {
    Send s;
    c.poll(t, anchorFor, s);
    t += REPLY_TIMEOUT_MS;
    c.poll(t, anchorFor, s);
    c.poll(t, anchorFor, s);
    t += REPLY_TIMEOUT_MS;
    c.poll(t, anchorFor, s);
    return t;
}

static void autoFindClient(Client &c, Mode mode = MODE_AUTO) {
    ChannelState saved[3] = {};
    c.begin(mode, SERVER, true, ME_IDS, 3, saved, 0, true);
    c.onAnnounce(SERVER, 2, announce("RiCs", {0x1111, 0x3333}), 0);
}

static void testPickDuringBackgroundSearchSticks() {
    Client c;
    autoFindClient(c);
    uint32_t t = failRound(c, 0);
    ok(c.scanActive(), "background search running");
    c.setServer(0xDDDD, true, t + 500);
    ok(!c.scanActive(), "picking a server ends the background search");
    c.onAnnounce(0xBBBB, 1, announce("NEW", {0x1111}), t + 1000);
    ok(c.serverId() == 0xDDDD, "picked server not replaced");
    ok(c.takeNotice() == NOTICE_NONE, "no switch notice");
}

static void testAutoFindOffDuringBackgroundSearch() {
    Client c;
    autoFindClient(c);
    uint32_t t = failRound(c, 0);
    c.setAutoFind(false);
    ok(!c.scanActive(), "turning Automatic Find off ends its search");
    c.onAnnounce(0xBBBB, 1, announce("NEW", {0x1111}), t + 1000);
    ok(c.serverId() == SERVER, "no switch after Automatic Find off");
}

static void testModeOffEndsSearch() {
    Client c;
    autoFindClient(c);
    c.startScan(0);
    c.setMode(MODE_OFF, 100);
    ok(!c.scanActive() && !c.scanDone(), "mode Off ends a search");
}

static void testAutoFindSwitchesAfterOneFailedRound() {
    Client c;
    autoFindClient(c);
    ok(c.autoFind(), "auto-find on");
    uint32_t t = failRound(c, 0);
    ok(c.scanActive(), "one failed round starts a search");
    Send s;
    ok(c.poll(t, anchorFor, s) && s.to == 0xFFFFFFFF && typeOf(s) == csp::DISCOVER, "search broadcasts");
    c.onAnnounce(0xBBBB, 1, announce("NEW", {0x3333}), t + 1000);
    ok(c.serverId() == 0xBBBB && c.manual(), "switched to the first server sharing a channel");
    ok(c.takeNotice() == NOTICE_SWITCHED && c.previousServer() == SERVER, "switch noticed with the old server");
    ok(!c.scanActive() && !c.scanDone(), "search ends at once, nothing for the UI");
}

static void testAutoFindSkipsServersWithoutSharedChannels() {
    Client c;
    autoFindClient(c);
    uint32_t t = failRound(c, 0);
    c.onAnnounce(0xCCCC, 1, announce("NONE", {0x9999}), t + 1000);
    ok(c.serverId() == SERVER && c.scanActive(), "server with no shared channel ignored");
    c.onAnnounce(0xBBBB, 1, announce("NEW", {0x1111}), t + 2000);
    ok(c.serverId() == 0xBBBB, "then the next one adopted");
}

static void testAutoFindOldServerAnswersSearch() {
    Client c;
    autoFindClient(c);
    uint32_t t = failRound(c, 0);
    c.onAnnounce(SERVER, 2, announce("RiCs", {0x1111}), t + 1000);
    ok(c.serverId() == SERVER && !c.scanActive(), "old server answered: kept, search over");
    ok(c.takeNotice() == NOTICE_NONE, "no notice");
    c.onAnnounce(0xBBBB, 1, announce("NEW", {0x1111}), t + 2000);
    ok(c.serverId() == SERVER, "no switch after the search");
}

static void testAutoFindNoAlternative() {
    Client c;
    autoFindClient(c);
    uint32_t t = failRound(c, 0);
    Send s;
    c.poll(t + SCAN_MS, anchorFor, s);
    ok(!c.scanActive() && !c.scanDone() && c.serverId() == SERVER, "search over, server kept");
    ok(c.takeNotice() == NOTICE_NO_ALTERNATIVE && c.takeNotice() == NOTICE_NONE, "no-alternative noticed once");
    t = failRound(c, t + AUTO_INTERVAL_MS);
    ok(c.scanActive(), "next failed round searches again");
    c.poll(t + SCAN_MS, anchorFor, s);
    ok(c.takeNotice() == NOTICE_NONE, "not noticed twice");
    t += SCAN_MS;
    c.onAnnounce(SERVER, 2, announce("RiCs", {0x1111}), t);   // server back
    c.takeNotice();
    t = failRound(c, t + AUTO_INTERVAL_MS);
    c.poll(t + SCAN_MS, anchorFor, s);
    ok(c.takeNotice() == NOTICE_NO_ALTERNATIVE, "noticed again after the server answered");
}

static void testAutoFindReplacesUnreachableNotice() {
    for (int on = 0; on < 2; on++) {
        Client c;
        ChannelState saved[3] = {};
        c.begin(MODE_AUTO, SERVER, true, ME_IDS, 3, saved, 0, on != 0);
        c.onAnnounce(SERVER, 2, announce("RiCs", {0x1111}), 0);
        uint32_t t = 0;
        bool unreachable = false;
        Send s;
        for (int r = 0; r < 3; r++) {
            t = failRound(c, t);
            c.poll(t + SCAN_MS, anchorFor, s);
            for (Notice n; (n = c.takeNotice()) != NOTICE_NONE;) unreachable |= n == NOTICE_UNREACHABLE;
            t += AUTO_INTERVAL_MS;
        }
        ok(unreachable == !on, on ? "auto-find: no unreachable notice" : "auto-find off: unreachable notice");
    }
}

static void testAutoFindManualModeOnlyOnUserCheck() {
    Client c;
    autoFindClient(c, MODE_MANUAL);
    Send s;
    bool any = false;
    for (uint32_t t = 0; t <= 60 * MIN; t += MIN) any |= c.poll(t, anchorFor, s);
    ok(!any && !c.scanActive(), "manual-only: nothing until a check");
    const char *why = nullptr;
    ok(c.checkNow(61 * MIN, &why), "check");
    failRound(c, 61 * MIN);
    ok(c.scanActive(), "failed check starts a search");
}

static void testAutoFindOffDoesNothing() {
    Client c;
    knownServer(c, MODE_AUTO);
    ok(!c.autoFind(), "off by default");
    failRound(c, 0);
    ok(!c.scanActive(), "no search");
    c.setAutoFind(true);
    ok(c.autoFind(), "can be turned on");
}

static void testAutoFindNoAlternativeNoticedAgainAfterSwitch() {
    Client c;
    autoFindClient(c);
    Send s;
    uint32_t t = failRound(c, 0);
    c.poll(t + SCAN_MS, anchorFor, s);
    ok(c.takeNotice() == NOTICE_NO_ALTERNATIVE, "first search: nothing");
    t = failRound(c, t + AUTO_INTERVAL_MS);
    c.onAnnounce(0xBBBB, 1, announce("NEW", {0x1111}), t + 1000);
    ok(c.takeNotice() == NOTICE_SWITCHED, "second search: switched");
    c.takeNotice();
    t = failRound(c, t + 1000);   // the new server never answers its catch-up
    ok(c.scanActive(), "new server's failure searches");
    c.poll(t + SCAN_MS, anchorFor, s);
    ok(c.takeNotice() == NOTICE_NO_ALTERNATIVE, "no-alternative noticed for the new server");
}

int main() {
    testAutoFindNoAlternativeNoticedAgainAfterSwitch();
    testPickDuringBackgroundSearchSticks();
    testAutoFindOffDuringBackgroundSearch();
    testModeOffEndsSearch();
    testAutoFindSwitchesAfterOneFailedRound();
    testAutoFindSkipsServersWithoutSharedChannels();
    testAutoFindOldServerAnswersSearch();
    testAutoFindNoAlternative();
    testAutoFindReplacesUnreachableNotice();
    testAutoFindManualModeOnlyOnUserCheck();
    testAutoFindOffDoesNothing();
    testScanSendsTwoDiscovers();
    testScanCollectsServers();
    testScanHitKeepsSharedNamesAndSignal();
    testScanHitSharedNameElevenChars();
    testScanEndsActiveRoundQuietly();
    testScanWithNoServerDoesNotAdopt();
    testCancelScanClearsResults();
    testDirectedDiscoverIsRetriedOnce();
    testPartialRoundIsNotFailure();
    testOffModeSendsNothing();
    testNoServerDiscoversAtBootAndHourly();
    testAdoptsFirstMatchingAnnounce();
    testManualServerUnreachableNoticeOnceNeverReplaced();
    testAutoBootSync();
    testMoreReasksAfter30s();
    testAutoResyncEvery15Min();
    testManualModeNoAutoSync();
    testCheckNowReasons();
    testCheckNowSearchesWithNoServer();
    testGapStopsCursor();
    testBatchItemsReturnedEvenOnGap();
    testNewEpochResetsCursor();
    testIgnoresBatchFromOtherNodeOrUnmatchedChannel();
    testEmptyBatchCountsAsAnswered();
    testSetServerResetsStates();
    testDisplayEpochFromAge();
    testHoldOwnTxWhileAwaitingReply();
    testRequestTimeoutRetriesSameChannelOnce();
    testDiscoveryAndDeadlineRollover();
    testCheckCooldownRollover();
    testDisableCancelsInFlightAndResumeStartsFresh();
    testHopCapAndAbsentAnchor();
    testServerCancelEndsRoundUntilNextSchedule();
    testServerCancelDuringMoreDelay();
    printf("%s  %d checks, %d failed\n", g_fail ? "FAILED" : "ok", g_run, g_fail);
    return g_fail ? 1 : 0;
}
