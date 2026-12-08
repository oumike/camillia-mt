// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The mesh beacon broadcast (port 37), owned by the core (issue #180): every
// meshBeaconIntervalH hours this node advertises its mesh -- channel 0's name,
// optionally its key, its preset and region -- on a target preset's public
// default channel. core::service() runs it; a front end edits its settings
// (meshBeacon* in RhinoConfig) and shows meshBeaconStatus().
//
// Receiving beacons is mesh_rx.cpp's: core::Listener::onBeacon().
#include <stdint.h>

// At boot, after the radio and config: maps the saved last-sent time into this
// session's millis() and arms the post-boot settle hold. core::beginRadio()
// runs it.
void meshBeaconBoot();

// A beacon setting was changed: the payload is rebuilt on the next send, and the
// first check waits for things to settle. The saved last-sent time still
// applies, so turning the broadcast off and on cannot get around the interval.
void meshBeaconSettingsChanged();
// Every settings and channel-plan save (config_store.h) calls this: the offer
// follows the saved setup, and a beacon setting saved without
// meshBeaconSettingsChanged() is caught here.
void meshBeaconConfigSaved();

// The scheduled send, run by core::service(). Cheap unless one is due; it holds
// itself while a Discovery preset scan has the radio parked.
void serviceMeshBeacon();

// What the beacon is doing, for a front end to show.
struct MeshBeaconStatus {
    enum State : uint8_t { OFF, WAITING, HELD_SCAN, HELD_AIRTIME, HELD_PRESET } state;
    uint32_t nextInMs;    // WAITING / HELD_AIRTIME: ms until the next attempt
    uint32_t lastEpoch;   // epoch seconds of the last send, 0 = unknown/never
};
MeshBeaconStatus meshBeaconStatus();

// Whether `preset` can carry the beacon here: this radio can produce it, and
// its bandwidth fits inside the current region's band. Never substituted.
bool meshBeaconTargetRunnable(uint8_t preset);

// The channel the beacon offers: channel 0's name, or its preset's default
// name when it has none.
const char *meshBeaconHomeChannelName();
