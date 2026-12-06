// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The core's part of a front end's main loop (issue #180). The front end calls
// core::service() once per pass; around it, it draws, takes input and runs what
// is its own -- on the ESP32 boards the web config server, Wi-Fi, OTA and the
// clock. What the core reports during the pass reaches the front end through
// its core::Listener (core_events.h), on the same thread, before service()
// returns.
#include <stdint.h>

namespace core {

// What the front end knows that the core needs for one pass.
struct ServiceInput {
    // Holds this node's announces and the chat server client for the pass;
    // the announces stay due and go out on a later one. Each of them blocks
    // the loop for its packet's airtime.
    bool holdAnnounces = false;
    // The user is not typing or scrolling. The chat and DM transcripts keep
    // their debounced writes back while they are, up to each write's maximum
    // age, so a write does not land in a frame the user is waiting on.
    bool inputIdle = true;
};

// One pass of the mesh engine: receive and relay, the MQTT bridge, GPS, this
// node's announces, the chat server client, the transcript, node archive and
// wardrive writes, and the debounced settings save. True when an ack state
// changed.
bool service(uint32_t nowMs, const ServiceInput &in);

// Timing for the front end's loop profiler: each phase of service() is reported
// with its tag, a string literal (so the same pointer every time), and how long
// it took. Unset, nothing is timed.
using PhaseHook = void (*)(const char *tag, uint32_t ms);
void setPhaseHook(PhaseHook hook);

}  // namespace core
