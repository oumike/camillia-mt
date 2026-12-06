// SPDX-License-Identifier: GPL-3.0-or-later
// One pass of the mesh engine (core.h). The order is the one loop() ran these
// in before the core had a loop of its own.
#include "core.h"
#include <Arduino.h>
#include "announce.h"
#include "channel_mgr.h"
#include "config_io.h"
#include "config_store.h"
#include "core_internal.h"
#include "core_state.h"
#include "dm_mgr.h"
#include "gps.h"
#include "live_util.h"
#include "mesh_rx.h"
#include "mqtt_bridge.h"
#include "node_db.h"
#include "wardrive_log.h"

namespace core {

PhaseHook g_phaseHook = nullptr;

void setPhaseHook(PhaseHook hook) { g_phaseHook = hook; }

static uint32_t s_lastGpsSampleMs = 0;

// Periodically copy live GPS fix into s_cfg so it's available as a
// "last known position" fallback when GPS is off or has lost lock.
static void sampleGpsPosition(uint32_t now) {
    if (!gpsIsEnabled() || !gpsHasFix()) return;
    // With duty cycling on, the wake/sleep cadence already *is* the sample
    // interval, so take the fix the moment it appears. Keeping the interval
    // gate as well would drop a cycle's position whenever acquisition
    // happened to be quicker than the previous cycle's — the receiver would
    // then be parked again before the gate opened.
    uint32_t intervalMs = s_cfg.gpsDutyCycleEnabled
        ? 0
        : (s_cfg.gpsPollIntervalS > 0 ? s_cfg.gpsPollIntervalS * 1000UL : 60000UL);
    if (intervalMs == 0 || (uint32_t)(now - s_lastGpsSampleMs) >= intervalMs) {
        s_cfg.latI = gpsLatI();
        s_cfg.lonI = gpsLonI();
        s_cfg.alt  = (int32_t)gpsAltM();
        s_lastGpsSampleMs = now;
    }
}

bool service(uint32_t now, const ServiceInput &in) {
    bool meshChanged = false;
    if (s_radioReady) {
        CORE_PHASE("rx", meshChanged = pollMeshRx());
        CORE_PHASE("rebroadcast", servicePendingRebroadcast(now));
    }
    CORE_PHASE("mqtt", mqttBridgeLoop(now));
    if (mqttDownlinkTakeDirty()) meshChanged = true;
    // Mirrored every pass so a web save / YAML import / factory reset can never
    // leave the duty cycle out of step with config, the same way
    // nodeArchiveSetEnabled() below does.
    CORE_PHASE("gps:duty", gpsSetDutyCycle(s_cfg.gpsDutyCycleEnabled, s_cfg.gpsPollIntervalS));
    CORE_PHASE("gps", gpsLoop());
    sampleGpsPosition(now);
    // A parked radio holds the announces too. A scan sends exactly one
    // broadcast, by design; a position or telemetry announce that lands while it
    // is parked puts this node's traffic on a mesh it does not live on — and gets
    // mirrored to the broker under the scan's temporary channel name on the way
    // out. Nothing is lost: the announce is still due when the radio comes home.
    if (!in.holdAnnounces && !discoveryRadioParked()) {
        // And for a few seconds after each chat server request: this node cannot
        // hear the BATCH while it is transmitting, so a nodeinfo/position burst
        // right after a REQUEST used to lose the reply.
        if (!chatServerHoldsOwnTx(now)) {
            CORE_PHASE("ann:nodeinfo", serviceNodeInfoAnnounce(now));
            CORE_PHASE("ann:telemetry", serviceTelemetryAnnounce(now));
            CORE_PHASE("ann:neighbor", serviceNeighborInfoAnnounce(now));
        }
        if (s_radioReady) CORE_PHASE("cs", chatServerService(now));
    }
    CORE_PHASE("ann:mapreport", serviceMapReport(now));
    CORE_PHASE("autofav", serviceAutoFavorite(now));
    // Debounced transcript snapshots. Each writes at most one channel and one
    // conversation per pass, so a burst of traffic costs one bounded write here
    // rather than a full rewrite on every rendered line down in _pushLine().
    CORE_PHASE("persist:chan", Channels.servicePersistence(now, in.inputIdle));
    CORE_PHASE("persist:dm", DMs.servicePersistence(now, in.inputIdle));
    // Append any nodes evicted from the full node table to the SD archive.
    // No-op unless an eviction actually queued something. Mirror the user
    // preference into node_db each pass so it can never drift from config (web
    // save, YAML import, and factory reset all land here).
    CORE_PHASE("archive:set", nodeArchiveSetEnabled(s_cfg.nodeArchiveEnabled));
    CORE_PHASE("archive:flush", nodeArchiveFlush());
    // Wardrive log: the same mirror-then-flush arrangement.
    CORE_PHASE("wardrive:set", wardriveLogSetEnabled(s_cfg.wardriveLogEnabled));
    CORE_PHASE("wardrive:flush", wardriveLogFlush());
    // Mirrored for the same reason: web save, YAML import and factory reset all
    // land here, and every module that prints a time reads this mirror.
    CORE_PHASE("clockfmt", liveClockSet12Hour(s_cfg.clockFormat == CLOCK_FORMAT_12H));
    // The debounced settings save (markConfigDirty()), once a burst of changes
    // has settled.
    CORE_PHASE("cfgflush", serviceConfigFlush(now));
    return meshChanged;
}

}  // namespace core
