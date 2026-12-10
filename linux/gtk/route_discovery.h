// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A traceroute's reply, a Meshtastic RouteDiscovery, read out as the path the
// traceroute took both ways, as the LVGL apps read it
// (src/ui/17_nodes_actions.inc, tracerouteProgressRenderRoutesPayload()).
// Free of the firmware and of Arduino, for the host tests.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace routediscovery {

// A node of the path, and how the hop into it from the node before was heard:
// nothing, for the first.
struct Hop {
    uint32_t node = 0;
    bool     viaMqtt = false;
    bool     hasSnr = false;   // the reply measured the hop
    float    snr = 0;          // dB
};

// Each empty when it has no hop: `back` when the reply gave no way back.
struct Path {
    std::vector<Hop> towards;   // `self` to `target`
    std::vector<Hop> back;      // `target` to `self`
};

// The reply `payload` to a traceroute from `self` to `target`. `viaMqtt`: the
// reply came over MQTT, and so the way back did.
Path read(const uint8_t *payload, size_t len, uint32_t self, uint32_t target, bool viaMqtt);

}  // namespace routediscovery
