// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The node's runtime state, owned by the core so a front end other than the
// LVGL one can run the mesh without main_lvgl.cpp (issue #180). The names are
// the ones the LVGL fragments have always used.
#include <stdint.h>
#include <time.h>
#include "config.h"
#include "config_io.h"

// The live configuration: loaded from NVS at boot, edited by the UI and the web
// config, saved through markConfigDirty().
extern RhinoConfig s_cfg;
extern uint32_t    s_myNodeId;

// Set at boot when Radio.init() succeeds.
extern bool s_radioReady;

// Queues a settings save. Config is one NVS blob now, so a per-keypress write
// would rewrite ~1 KB each time; this coalesces a burst of changes into one
// write, which core::service() makes once s_configDirtyAtMs is far enough
// behind (serviceConfigFlush(), core/config_store.h). A front end makes it
// before a reboot or sleep with flushPersistentState().
void markConfigDirty();
extern bool     s_configDirty;
extern uint32_t s_configDirtyAtMs;

// Set at boot when no persisted nodeLong exists.
extern bool s_firstBoot;

// A freshly flashed device has no identity of its own yet: it would announce
// the compiled-in defaults — long name "Camillia", short "CaMi", and the
// hardcoded fallback coordinates in config.h — to the whole mesh, and to MQTT
// through any uplinking gateway. Nothing automatic goes on the air until the
// user has finished onboarding or restored a config.
//
// s_firstBoot is exactly that condition: set at boot when no persisted
// nodeLong exists, and both completion paths (onboardingFinalize() and
// onboardingAcceptImport()) persist and reboot, so it is false from the next
// boot onwards. The Heltec build that skips onboarding clears it itself.
//
// Receiving and relaying are untouched — a relayed packet carries other
// people's identities, not ours, and a device is useful as a relay during
// setup. This is only about what the device says it is.
inline bool announceHeldForOnboarding() { return s_firstBoot; }

// Set while a Discovery preset scan has the radio parked on another preset.
// Only FEATURE_DISCOVERY builds ever set it.
extern bool s_presetScanActive;

// True while a preset scan has the radio parked on a mesh this node does not
// live on. Everything that would otherwise carry traffic between the two reads
// it: MQTT downlink injection, MQTT uplink, flood relaying and our own periodic
// announces.
//
// The scan retunes to *listen*, and that has to be the whole of it. A relay or
// an uplink sends the foreign mesh's packets somewhere it never agreed to go;
// an injected downlink or an announce puts our side's traffic on their air, and
// then Discovery reports the mixture back as a finding on their preset.
inline bool discoveryRadioParked() {
#if FEATURE_DISCOVERY
    return s_presetScanActive;
#else
    return false;
#endif
}

// A clock this far along is one somebody actually set; anything below it is the
// 1970 epoch the ESP32 boots at.
constexpr time_t kClockSetEpoch = 1700000000;

inline bool clockIsSet() {
    return time(nullptr) >= kClockSetEpoch;
}

// The user owns the clock: NTP and GPS must both leave it alone.
inline bool timeSourceIsManual() {
    return s_cfg.timeSource == TIME_SOURCE_MANUAL;
}

// Whether anything here may set the clock: not when the user has, and never
// where the OS keeps it (HAS_SYSTEM_SETTINGS), which it does with its own NTP.
inline bool clockIsOursToSet() {
    return !HAS_SYSTEM_SETTINGS && !timeSourceIsManual();
}
