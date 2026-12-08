// SPDX-License-Identifier: GPL-3.0-or-later
#include "route_discovery.h"

namespace {

using routediscovery::Hop;

// The nodes each way between the ends, and their SNRs, as the LVGL apps keep
// them. Meshtastic sends at most 8.
constexpr size_t kMaxNodes = 12;
constexpr size_t kMaxSnr = kMaxNodes + 2;
// Meshtastic's "no measurement": not -32 dB.
constexpr int32_t kSnrUnknown = -128;

// pbReadVarint() (src/mesh_proto.cpp): the offset past the varint at buf[off],
// or 0 when it runs past len.
size_t readVarint(const uint8_t *buf, size_t len, size_t off, uint64_t &val) {
    val = 0;
    for (int shift = 0; off < len && shift < 64; shift += 7) {
        const uint8_t b = buf[off++];
        val |= (uint64_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) return off;
    }
    return 0;
}

// The offset past a length-delimited field's length at buf[off], and its end;
// false when it runs past len.
bool readLength(const uint8_t *buf, size_t len, size_t &off, size_t &end) {
    uint64_t size = 0;
    const size_t at = readVarint(buf, len, off, size);
    if (!at || size > len - at) return false;
    off = at;
    end = at + (size_t)size;
    return true;
}

uint32_t readFixed32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// The offset past a field of wire type `wtype` at buf[off], or 0.
size_t skip(const uint8_t *buf, size_t len, size_t off, uint32_t wtype) {
    uint64_t v = 0;
    size_t   end = 0;
    switch (wtype) {
        case 0: return readVarint(buf, len, off, v);
        case 1: return len - off >= 8 ? off + 8 : 0;
        case 2: return readLength(buf, len, off, end) ? end : 0;
        case 5: return len - off >= 4 ? off + 4 : 0;
        default: return 0;
    }
}

// But for one that repeats the node before.
void addNode(std::vector<uint32_t> &out, uint32_t node) {
    if (out.size() < kMaxNodes && (out.empty() || out.back() != node)) out.push_back(node);
}

// An int32 in quarter-dB, which protobuf sends as a ten-byte varint when it is
// negative: its low 32 bits.
void addSnr(std::vector<int32_t> &out, uint64_t raw) {
    if (out.size() < kMaxSnr) out.push_back((int32_t)(uint32_t)raw);
}

// RouteDiscovery lists only the nodes between the ends, so the ends go back on.
// The SNRs run from the sending end too, one a hop. Empty when it has no hop.
std::vector<Hop> path(uint32_t from, const std::vector<uint32_t> &between, uint32_t to,
                      const std::vector<int32_t> &snr, bool viaMqtt) {
    std::vector<uint32_t> nodes;
    auto add = [&nodes](uint32_t node) {
        if (node != 0 && (nodes.empty() || nodes.back() != node)) nodes.push_back(node);
    };
    add(from);
    for (uint32_t node : between) add(node);
    add(to);
    if (nodes.size() < 2) return {};
    std::vector<Hop> hops(nodes.size());
    for (size_t i = 0; i < nodes.size(); i++) {
        hops[i].node = nodes[i];
        if (i == 0) continue;
        hops[i].viaMqtt = viaMqtt;
        if (i - 1 < snr.size() && snr[i - 1] != kSnrUnknown) {
            hops[i].hasSnr = true;
            hops[i].snr = (float)snr[i - 1] / 4.0f;
        }
    }
    return hops;
}

}  // namespace

routediscovery::Path routediscovery::read(const uint8_t *payload, size_t len, uint32_t self,
                                          uint32_t target, bool viaMqtt) {
    // An empty one is a reply all the same: the target is a hop away.
    if (!payload) len = 0;
    std::vector<uint32_t> route, routeBack;
    std::vector<int32_t>  snrTowards, snrBack;
    size_t i = 0;
    while (i < len) {
        uint64_t tag = 0;
        i = readVarint(payload, len, i, tag);
        if (!i) break;
        const uint32_t field = (uint32_t)(tag >> 3);
        const uint32_t wtype = (uint32_t)(tag & 7);
        size_t end = 0;
        if (field == 1 || field == 3) {   // route, route_back: fixed32, one or packed
            std::vector<uint32_t> &out = field == 1 ? route : routeBack;
            if (wtype == 5) {
                if (len - i < 4) break;
                addNode(out, readFixed32(payload + i));
                i += 4;
                continue;
            }
            if (wtype == 2) {
                if (!readLength(payload, len, i, end)) break;
                for (; end - i >= 4; i += 4) addNode(out, readFixed32(payload + i));
                i = end;
                continue;
            }
        } else if (field == 2 || field == 4) {   // snr_towards, snr_back: int32, one or packed
            std::vector<int32_t> &out = field == 2 ? snrTowards : snrBack;
            uint64_t v = 0;
            if (wtype == 0) {
                i = readVarint(payload, len, i, v);
                if (!i) break;
                addSnr(out, v);
                continue;
            }
            if (wtype == 2) {
                if (!readLength(payload, len, i, end)) break;
                while (i < end) {
                    const size_t at = readVarint(payload, end, i, v);
                    if (!at) break;
                    addSnr(out, v);
                    i = at;
                }
                i = end;
                continue;
            }
        }
        i = skip(payload, len, i, wtype);
        if (!i) break;
    }

    Path p;
    p.towards = path(self, route, target, snrTowards, false);
    // The way back, when the reply lists the nodes that passed it on; else
    // only how it came, when that was over MQTT.
    if (!routeBack.empty()) {
        p.back = path(target, routeBack, self, snrBack, viaMqtt);
    } else if (viaMqtt) {
        p.back = path(target, {}, self, {}, true);
    }
    return p;
}
