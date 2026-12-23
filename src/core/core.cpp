// SPDX-License-Identifier: GPL-3.0-or-later
// The core's boot stages and one pass of the mesh engine (core.h). Both keep
// the order setup() and loop() ran these in before the core had its own.
#include "core.h"
#include <Arduino.h>
#include <math.h>
#include "admin_peers.h"
#include "announce.h"
#include "beacon_broadcast.h"
#include "channel_mgr.h"
#include "config_io.h"
#include "config_store.h"
#include "hal/mesh_deck_pager.h"   // radioTxChipDbm()
#include "core_internal.h"
#include "core_state.h"
#include "dm_mgr.h"
#include "gps.h"
#include "identity.h"
#include "ignore_list.h"
#include "live_util.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "mesh_rx.h"
#include "mqtt_bridge.h"
#include "node_db.h"
#include "wardrive_log.h"

namespace core {

PhaseHook g_phaseHook = nullptr;

void setPhaseHook(PhaseHook hook) { g_phaseHook = hook; }

static void bootStatus(BootStatus status, const char *msg) {
    if (status) status(msg);
}

void loadConfig() {
    cfgInitDefaults(s_cfg);
    myDeviceRole = s_cfg.deviceRole;
    s_webCfgEnabled = false;
    loadConfigFromPrefs();
    loadProvisionedConfig();
#if !HAS_ENV_SENSOR_TELEMETRY
    s_cfg.telEnvEnabled = false;
#endif
    if (s_cfg.telDeviceIntervalS < 3600UL) s_cfg.telDeviceIntervalS = 3600UL;
    if (s_cfg.telEnvIntervalS < 3600UL) s_cfg.telEnvIntervalS = 3600UL;
    if (s_cfg.neighborInfoIntervalS < NEIGHBORINFO_MIN_INTERVAL_S) {
        s_cfg.neighborInfoIntervalS = NEIGHBORINFO_MIN_INTERVAL_S;
    }
    loadChannelsFromPrefs();
    // Straight after both loads: rewrites channel keys before anything hashes
    // them, and sets the TX inhibit before the radio comes up.
    licensedModeBootSetup();
    myDeviceRole = s_cfg.deviceRole;
}

void beginIdentity(BootStatus status) {
    recomputeChannelHashes();
    deriveNodeId();
    // What NODEINFO advertises as this build's hardware (issue #163).
    Serial.printf("[lvgl] hw_model: %s (%u)\n", MY_HW_MODEL_NAME, (unsigned)MY_HW_MODEL);
    bootStatus(status, "Mesh identity");
    mqttBridgeBegin(&s_cfg, s_myNodeId);
    mqttBridgeSetInject(mqttDownlinkInject);
    mqttGlobalSetInject(globalDownlinkInject);
}

void beginStores(BootStatus status) {
    bootStatus(status, "Node database");
    Nodes.init();
    // Runs after init() so the RAM copy is already loaded: on a partition that a
    // previous build filled with node blobs, this hands the space back before
    // anything tries to save settings into it.
    Nodes.releaseNvsForSettings();
    bootStatus(status, "Messages");
    DMs.init();
    Ignored.init();
#if HAS_ADMIN_TERMINAL
    AdminPeerList.init();
#endif
    // Before init(), which loads persisted history itself. Set unconditionally:
    // it is a no-op unless the node ID actually moved. The move it replays may
    // have been recorded on an earlier boot — deriveNodeId() persists it, so a
    // change made from web config (which reboots) is still seen here.
    Channels.setSenderRemap(s_prevNodeId, s_myNodeId);
    Channels.init();
    Channels.beginPersistence();
    Channels.loadPersisted();
    syncPrimaryChannelName();
    recomputeChannelHashes();
    // Re-derive now that channel 0's name is final. Custom settings on the
    // automatic slot hash that name, and the config load back in loadConfig()
    // ran before the channel plan existed — it would have hashed whatever the
    // compiled-in default channel was called.
    applyPresetParams(s_cfg);
}

bool beginRadio(BootStatus status) {
    bootStatus(status, "Starting radio");
    // Before the first transmission of the session, since the TX paths read this
    // rather than the compiled default.
    meshSetHopLimit(s_cfg.loraHopLimit);
    Radio.setExternalAntenna(cfgP4AntennaExternal(s_cfg));   // P4 only; recorded for init()
    s_radioReady = Radio.init(radioTxChipDbm(s_cfg), s_cfg.loraRxBoostedGain);
    // Deliberately after Radio.init(). On the pager, pagerPrimeLoRaRail() arms
    // every peripheral rail on the expander including GPS_EN, so starting GPS
    // before the radio meant a boot with GPS disabled had its power-down
    // immediately undone — the module ran all session with nobody listening.
    bootStatus(status, "GPS");
    gpsSetEnabled(s_cfg.gpsEnabled);
#if defined(LORA_TEST_MQTT_ONLY) && LORA_TEST_MQTT_ONLY
    Serial.println("[radio] *** LORA_TEST_MQTT_ONLY: LoRa TX/RX DISABLED (MQTT-only test build) ***");
#endif
    if (s_radioReady) {
        // init() already applied loraPower and loraRxBoostedGain. The rest still
        // comes from compile-time defaults, so push the loaded values if any of
        // them differ.
        //
        // Power is no longer part of this test: it used to be, and because
        // init() hardcoded 22 dBm, a device configured for 22 with everything
        // else at defaults never reconfigured — which was correct by luck. Any
        // board whose MESH_POWER was not 22 would have transmitted at full
        // power regardless of configuration.
        if (fabsf(s_cfg.loraFreq - MESH_FREQ) > 0.001f ||
            fabsf(s_cfg.loraBw   - MESH_BW)   > 0.001f ||
            s_cfg.loraSf    != MESH_SF    ||
            s_cfg.loraCr    != MESH_CR) {
            Radio.reconfigure(s_cfg.loraFreq, s_cfg.loraBw,
                              s_cfg.loraSf, s_cfg.loraCr, radioTxChipDbm(s_cfg));
        }
    }
    // After the radio and config: maps the saved MeshBeacon last-sent time into
    // this session's millis() and arms the post-boot settle hold.
    meshBeaconBoot();
    return s_radioReady;
}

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
    CORE_PHASE("ann:global", serviceGlobalNodeInfo(now));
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
    // Cheap unless due; holds itself while a preset scan has the radio parked.
    CORE_PHASE("beacon", serviceMeshBeacon());
    return meshChanged;
}

}  // namespace core
