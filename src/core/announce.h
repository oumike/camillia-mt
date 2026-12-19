// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// This node's own transmissions, owned by the core (issue #180): node info and
// position, device and environment telemetry, neighbor info, and the MQTT map
// report. With them the auto-favorite sweep, which works from the same
// positions. core::service() runs them on their schedules; a front end only
// asks for one out of schedule.
//
// Everything here runs on the thread running the core -- loop() on the ESP32
// boards.
#include <stdint.h>

// The scheduled services, run by core::service().
void serviceNodeInfoAnnounce(uint32_t nowMs);
void serviceTelemetryAnnounce(uint32_t nowMs);
void serviceNeighborInfoAnnounce(uint32_t nowMs);
// Our NODEINFO on the Global channel: on each connect, then every
// nodeInfoIntervalS. MQTT only, so it is not held for a parked radio.
void serviceGlobalNodeInfo(uint32_t nowMs);
void serviceMapReport(uint32_t nowMs);
void serviceAutoFavorite(uint32_t nowMs);

// An announce asked for now -- the Announce button, on the device or the web
// config page. Node info and position go out even where onboarding or the web
// config page would hold a scheduled announce, and the telemetry and neighbor
// info that are switched on fall due with them. Taken by the next
// serviceNodeInfoAnnounce() that runs.
void queueAnnounce();
// Device telemetry asked for now, whether or not it is switched on, and
// environment telemetry when that is. Still held while onboarding.
void queueTelemetry();
// Forgets both requests. Web config does this as its server starts and stops.
void dropQueuedAnnounces();

// Neighbor info on the next pass rather than a full interval from now; for when
// it has just been switched on.
void scheduleNeighborInfoNow();

// Announces wait while someone is using the web config page, since each one
// blocks the loop that serves it (announceHeldForWebCfg() in announce.cpp). The
// front end running the server supplies the milliseconds since the page's last
// request -- webCfgMsSinceRequest() on the ESP32 boards. Unset, nothing waits.
void announceSetWebRequestAgeHook(uint32_t (*msSinceRequest)());
