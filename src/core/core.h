// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The core's part of a front end's setup and main loop (issue #180). The front
// end boots the core in stages, then calls core::service() once per pass;
// around it, it draws, takes input and runs what is its own -- on the ESP32
// boards the web config server, Wi-Fi, OTA and the clock. What the core reports
// during the pass reaches the front end through its core::Listener
// (core_events.h), on the same thread, before service() returns.
#include <stdint.h>

namespace core {

// ── Boot ─────────────────────────────────────────────────────────────────────
// Once each, in this order, with the front end's own steps between them: on the
// ESP32 boards Wi-Fi, the clock, web config, the sensors and the battery come
// up between beginIdentity() and beginStores(). Each stage names what it is
// starting through status, for a boot splash; status may be null.
using BootStatus = void (*)(const char *msg);

// Settings and the channel plan from NVS over the compiled defaults, then the
// web flasher's provisioned settings, the floors on the announce intervals and
// licensed mode's boot setup. Install the config store's hooks
// (config_store.h) first; run it before anything reads s_cfg.
void loadConfig();
// This node's ID and its channel hashes, then the MQTT bridge, which needs
// both. Emits nothing, so a front end may add its listener before or after.
void beginIdentity(BootStatus status);
// The node database, the DM, ignore and admin-peer lists, and the channel
// transcripts, then the radio settings for the channel plan as it now stands.
void beginStores(BootStatus status);
// The radio at the loaded settings, then GPS and the mesh beacon's schedule.
// False when the radio did not start (s_radioReady); the core then runs
// without it.
bool beginRadio(BootStatus status);

// ── Main loop ────────────────────────────────────────────────────────────────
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
// wardrive writes, the debounced settings save and the mesh beacon broadcast.
// True when an ack state changed.
bool service(uint32_t nowMs, const ServiceInput &in);

// Timing for the front end's loop profiler: each phase of service() is reported
// with its tag, a string literal (so the same pointer every time), and how long
// it took. Unset, nothing is timed.
using PhaseHook = void (*)(const char *tag, uint32_t ms);
void setPhaseHook(PhaseHook hook);

}  // namespace core
