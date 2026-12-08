// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's traceroute reply reader (linux/gtk/route_discovery.cpp): the path both ways out of a
// RouteDiscovery, its fields one at a time or packed, and nothing read past what is there.
#include "../linux/gtk/route_discovery.cpp"
#include "test_support.h"

#include <math.h>

#include <initializer_list>

namespace {

constexpr uint32_t kSelf = 0x11111111;
constexpr uint32_t kTarget = 0x22222222;
constexpr uint32_t kA = 0xAAAA0001;
constexpr uint32_t kB = 0xBBBB0002;
constexpr uint32_t kUnnamed = 0xFFFFFFFF;

using Bytes = std::vector<uint8_t>;
using Hops = std::vector<routediscovery::Hop>;

void putVarint(Bytes &b, uint64_t v) {
    do {
        uint8_t byte = v & 0x7F;
        v >>= 7;
        if (v) byte |= 0x80;
        b.push_back(byte);
    } while (v);
}

void putTag(Bytes &b, uint32_t field, uint32_t wtype) {
    putVarint(b, field << 3 | wtype);
}

void putFixed32(Bytes &b, uint32_t v) {
    for (int i = 0; i < 4; i++) b.push_back((uint8_t)(v >> (8 * i)));
}

// As protobuf sends an int32: a negative one sign-extended to ten bytes.
void putInt32(Bytes &b, int32_t v) {
    putVarint(b, (uint64_t)(int64_t)v);
}

void nodeField(Bytes &b, uint32_t field, uint32_t id) {
    putTag(b, field, 5);
    putFixed32(b, id);
}

void snrField(Bytes &b, uint32_t field, int32_t quarterDb) {
    putTag(b, field, 0);
    putInt32(b, quarterDb);
}

void packedNodes(Bytes &b, uint32_t field, std::initializer_list<uint32_t> ids) {
    putTag(b, field, 2);
    putVarint(b, ids.size() * 4);
    for (uint32_t id : ids) putFixed32(b, id);
}

void packedSnrs(Bytes &b, uint32_t field, std::initializer_list<int32_t> values) {
    Bytes body;
    for (int32_t v : values) putInt32(body, v);
    putTag(b, field, 2);
    putVarint(b, body.size());
    b.insert(b.end(), body.begin(), body.end());
}

routediscovery::Path parse(const Bytes &b, bool viaMqtt = false) {
    return routediscovery::read(b.data(), b.size(), kSelf, kTarget, viaMqtt);
}

bool nodesAre(const Hops &hops, std::initializer_list<uint32_t> ids) {
    if (hops.size() != ids.size()) return false;
    size_t i = 0;
    for (uint32_t id : ids) {
        if (hops[i++].node != id) return false;
    }
    return true;
}

bool snrIs(const Hops &hops, size_t i, float db) {
    return i < hops.size() && hops[i].hasSnr && fabsf(hops[i].snr - db) < 0.001f;
}

bool noSnr(const Hops &hops, size_t i) {
    return i < hops.size() && !hops[i].hasSnr;
}

bool mqtt(const Hops &hops, size_t i) {
    return i < hops.size() && hops[i].viaMqtt;
}

// No route at all: the target is a hop away, and there is no way back to show.
void testEmpty() {
    const routediscovery::Path p = parse({});
    CHECK(nodesAre(p.towards, {kSelf, kTarget}));
    CHECK(noSnr(p.towards, 0) && noSnr(p.towards, 1));
    CHECK(!mqtt(p.towards, 1));
    CHECK(p.back.empty());

    const routediscovery::Path q = routediscovery::read(nullptr, 8, kSelf, kTarget, false);
    CHECK(nodesAre(q.towards, {kSelf, kTarget}));
    CHECK(q.back.empty());
}

// A field at a time, SNRs in quarter-dB, a negative one in ten bytes, -128 for
// a hop not measured.
void testUnpacked() {
    Bytes b;
    nodeField(b, 1, kA);
    snrField(b, 2, 30);
    nodeField(b, 1, kB);
    snrField(b, 2, -128);
    snrField(b, 2, -9);
    const routediscovery::Path p = parse(b);
    CHECK(nodesAre(p.towards, {kSelf, kA, kB, kTarget}));
    CHECK(noSnr(p.towards, 0));
    CHECK(snrIs(p.towards, 1, 7.5f));
    CHECK(noSnr(p.towards, 2));
    CHECK(snrIs(p.towards, 3, -2.25f));
    CHECK(p.back.empty());
}

// Packed, as Meshtastic sends it, with the way back; over MQTT, which is how
// the way back came.
void testPackedBothWays() {
    Bytes b;
    packedNodes(b, 1, {kA});
    packedSnrs(b, 2, {40, 20});
    packedNodes(b, 3, {kB});
    packedSnrs(b, 4, {-20, 12});
    const routediscovery::Path p = parse(b, true);
    CHECK(nodesAre(p.towards, {kSelf, kA, kTarget}));
    CHECK(snrIs(p.towards, 1, 10.0f) && snrIs(p.towards, 2, 5.0f));
    CHECK(!mqtt(p.towards, 1) && !mqtt(p.towards, 2));
    CHECK(nodesAre(p.back, {kTarget, kB, kSelf}));
    CHECK(snrIs(p.back, 1, -5.0f) && snrIs(p.back, 2, 3.0f));
    CHECK(!mqtt(p.back, 0) && mqtt(p.back, 1) && mqtt(p.back, 2));
}

// Over MQTT with no way back listed: the reply came straight over it.
void testMqttWithoutRouteBack() {
    Bytes b;
    nodeField(b, 1, kA);
    const routediscovery::Path p = parse(b, true);
    CHECK(nodesAre(p.towards, {kSelf, kA, kTarget}));
    CHECK(nodesAre(p.back, {kTarget, kSelf}));
    CHECK(mqtt(p.back, 1) && noSnr(p.back, 1));
}

// A node repeated, 0, or an end the route names again, is not a hop; a node
// that did not name itself is.
void testRepeatsAndEnds() {
    Bytes b;
    packedNodes(b, 1, {kSelf, kA, kA, 0, kUnnamed, kB, kTarget});
    CHECK(nodesAre(parse(b).towards, {kSelf, kA, kUnnamed, kB, kTarget}));

    Bytes same;
    nodeField(same, 1, kTarget);
    CHECK(nodesAre(routediscovery::read(same.data(), same.size(), kSelf, kTarget, false).towards, {kSelf, kTarget}));
    CHECK(routediscovery::read(nullptr, 0, kSelf, kSelf, false).towards.empty());
    CHECK(routediscovery::read(nullptr, 0, 0, kTarget, false).towards.empty());
}

// Malformed: what came before the fault is kept, and nothing past the end is read.
void testMalformed() {
    Bytes truncated;
    nodeField(truncated, 1, kA);
    putTag(truncated, 1, 5);
    truncated.push_back(0xBB);
    truncated.push_back(0xBB);
    CHECK(nodesAre(parse(truncated).towards, {kSelf, kA, kTarget}));

    Bytes oversize;
    putTag(oversize, 1, 2);
    putVarint(oversize, 100);
    putFixed32(oversize, kA);
    CHECK(nodesAre(parse(oversize).towards, {kSelf, kTarget}));

    Bytes unknown;
    putTag(unknown, 9, 0);
    putVarint(unknown, 300);
    putTag(unknown, 10, 1);
    for (int i = 0; i < 8; i++) unknown.push_back(0x01);
    putTag(unknown, 11, 2);
    putVarint(unknown, 3);
    unknown.insert(unknown.end(), {0x02, 0x03, 0x04});
    putTag(unknown, 12, 5);
    putFixed32(unknown, kB);
    putTag(unknown, 1, 1);   // route, but not as fixed32
    for (int i = 0; i < 8; i++) unknown.push_back(0x05);
    nodeField(unknown, 1, kA);
    CHECK(nodesAre(parse(unknown).towards, {kSelf, kA, kTarget}));

    Bytes group;
    nodeField(group, 1, kA);
    putTag(group, 9, 3);
    nodeField(group, 1, kB);
    CHECK(nodesAre(parse(group).towards, {kSelf, kA, kTarget}));

    Bytes openVarint;
    nodeField(openVarint, 1, kA);
    openVarint.push_back(0x80);
    CHECK(nodesAre(parse(openVarint).towards, {kSelf, kA, kTarget}));

    Bytes ragged;
    putTag(ragged, 1, 2);
    putVarint(ragged, 6);
    putFixed32(ragged, kA);
    ragged.push_back(0xCC);
    ragged.push_back(0xCC);
    nodeField(ragged, 1, kB);
    CHECK(nodesAre(parse(ragged).towards, {kSelf, kA, kB, kTarget}));

    Bytes raggedSnr;
    putTag(raggedSnr, 2, 2);
    putVarint(raggedSnr, 2);
    raggedSnr.push_back(0x08);
    raggedSnr.push_back(0x80);   // a varint the field's length cuts off
    snrField(raggedSnr, 2, 16);
    const routediscovery::Path p = parse(raggedSnr);
    CHECK(nodesAre(p.towards, {kSelf, kTarget}));
    CHECK(snrIs(p.towards, 1, 2.0f));
}

// No more nodes, or SNRs, than the LVGL apps keep.
void testCaps() {
    Bytes b;
    for (uint32_t i = 0; i < 20; i++) {
        nodeField(b, 1, 0x1000 + i);
        snrField(b, 2, (int32_t)i * 4);
    }
    const routediscovery::Path p = parse(b);
    CHECK(p.towards.size() == kMaxNodes + 2);
    CHECK(!p.towards.empty() && p.towards.back().node == kTarget);
    CHECK(p.towards.size() > kMaxNodes && p.towards[kMaxNodes].node == 0x1000 + kMaxNodes - 1);
    CHECK(snrIs(p.towards, kMaxNodes + 1, (float)kMaxNodes));
}

}  // namespace

int main() {
    testEmpty();
    testUnpacked();
    testPackedBothWays();
    testMqttWithoutRouteBack();
    testRepeatsAndEnds();
    testMalformed();
    testCaps();
    return test::report();
}
