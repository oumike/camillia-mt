// SPDX-License-Identifier: GPL-3.0-or-later
// The mesh beacon broadcast (beacon_broadcast.h). Moved out of the LVGL build
// for issue #180; it was in src/ui/30_build_ui.inc, and
// meshBeaconHomeChannelName() in src/ui/12_cfg_beacon_lang.inc.
//
// When the target is not what the radio is on, the send is a tempTuneEnter() /
// transmit / tempTuneLeave() inside one serviceMeshBeacon() call:
// Radio.transmit() blocks, so nothing else can go out while parked.
//
// Nothing here writes s_cfg, calls markConfigDirty() or saves the channel plan.
// The only persistent state is the last-sent time, in its own NVS key, so an
// hourly beacon does not rewrite the whole config blob.
#include "beacon_broadcast.h"
#include <Arduino.h>
#include <Preferences.h>
#include <math.h>
#include <string.h>
#include <time.h>
#include "channel_mgr.h"
#include "config.h"
#include "config_io.h"
#include "core_state.h"
#include "licensed_mode.h"
#include "mesh_beacon.h"
#include "mesh_channel_plan.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "relay_policy.h"
#include "temp_tune.h"

static constexpr const char *kMbLastSentKey      = "mbLastSent";   // NVS "camillia", uint32 epoch s
static constexpr uint32_t    kMbSettleMs         = 120000;  // after boot / a beacon settings save
static constexpr uint32_t    kMbServiceGapMs     = 1000;    // serviceMeshBeacon() poll rate
static constexpr float       kMbAirUtilTxMaxPct  = 5.0f;    // half the EU 10 % duty cycle

static uint32_t s_mbLastSentMs     = 0;   // millis() of the last send; 0 = never
static uint32_t s_mbLastEpoch      = 0;   // epoch s of the last send; 0 = unknown
static uint32_t s_mbNotBeforeMs    = 0;   // settle hold; 0 = none
static uint32_t s_mbAirRetryMs     = 0;   // current air-util backoff step
static uint32_t s_mbAirHoldUntilMs = 0;   // air-util hold; 0 = none
static uint32_t s_mbLastServiceMs  = 0;
static uint32_t s_mbSettingsSig    = 0;
static bool     s_mbPayloadValid   = false;
static size_t   s_mbPayloadLen     = 0;
static uint8_t  s_mbPayload[160];
static MeshBeaconTx s_mbTx;

// beaconDueInMs() reads 0 as "never sent" / "no hold", so a real timestamp
// that happens to land on 0 is stored as 1.
static inline uint32_t mbNonZeroMs(uint32_t ms) { return ms ? ms : 1; }

const char *meshBeaconHomeChannelName() {
    const ChannelKey &c0 = CHANNEL_KEYS[0];
    const char *name = c0.name_buf[0] ? c0.name_buf : c0.name;
    if (name && name[0]) return name;
    const uint8_t pi = s_cfg.modemPreset < PRESET_COUNT ? s_cfg.modemPreset : (uint8_t)PRESET_LONG_FAST;
    return s_cfg.loraUsePreset ? kPresets[pi].channelName : CUSTOM_CHANNEL_NAME;
}

static uint32_t meshBeaconSettingsSignature() {
    uint32_t h = 2166136261u;
    auto mix = [&h](const void *data, size_t len) {
        const uint8_t *b = (const uint8_t *)data;
        for (size_t i = 0; i < len; i++) { h ^= b[i]; h *= 16777619u; }
    };
    mix(&s_cfg.meshBeaconBroadcast, sizeof(s_cfg.meshBeaconBroadcast));
    mix(&s_cfg.meshBeaconTargetPreset, sizeof(s_cfg.meshBeaconTargetPreset));
    mix(&s_cfg.meshBeaconOfferPsk, sizeof(s_cfg.meshBeaconOfferPsk));
    mix(&s_cfg.meshBeaconIntervalH, sizeof(s_cfg.meshBeaconIntervalH));
    mix(s_cfg.meshBeaconMessage, strnlen(s_cfg.meshBeaconMessage, sizeof(s_cfg.meshBeaconMessage)));
    return h;
}

void meshBeaconSettingsChanged() {
    s_mbPayloadValid = false;
    s_mbSettingsSig  = meshBeaconSettingsSignature();
    s_mbNotBeforeMs  = mbNonZeroMs(millis() + kMbSettleMs);
}

// The offer (channel 0, preset, region) can change without a beacon setting
// changing, so the payload is always dropped; the settle hold only applies
// when a beacon setting itself moved, so an unrelated save (a brightness nudge)
// does not keep pushing the beacon back.
void meshBeaconConfigSaved() {
    s_mbPayloadValid = false;
    if (meshBeaconSettingsSignature() != s_mbSettingsSig) meshBeaconSettingsChanged();
}

static bool meshBeaconGateOpen() {
#if defined(LORA_TEST_MQTT_ONLY) && LORA_TEST_MQTT_ONLY
    return false;
#else
    // Off while licensed: the beacon is sealed with the default channel key,
    // and nothing may go out encrypted on amateur bands.
    if (lic::active()) return false;
    return s_cfg.meshBeaconBroadcast && s_radioReady && Radio.isReady() &&
           s_myNodeId != 0 && s_cfg.deviceRole != relay::ROLE_CLIENT_HIDDEN;
#endif
}

bool meshBeaconTargetRunnable(uint8_t target) {
    if (target >= PRESET_COUNT || !presetUsableOnThisRadio(target)) return false;
    for (uint8_t i = 0; i < kRegionCount; i++) {
        if (strcmp(kRegions[i].code, s_cfg.region) != 0) continue;
        const float bandMhz = kRegions[i].freqEnd - kRegions[i].freqStart;
        return kPresets[target].bw / 1000.0f <= bandMhz + 0.001f;
    }
    return false;
}

static uint32_t meshBeaconDueInMs(uint32_t nowMs) {
    const uint32_t a = beaconDueInMs(nowMs, s_mbLastSentMs, s_cfg.meshBeaconIntervalH, s_mbNotBeforeMs);
    const uint32_t b = beaconDueInMs(nowMs, s_mbLastSentMs, s_cfg.meshBeaconIntervalH, s_mbAirHoldUntilMs);
    return a > b ? a : b;
}

// The offer, from the live setup. Cached until the next config save.
static void meshBeaconBuildPayload() {
    MeshBeaconTx &tx = s_mbTx;
    memset(&tx, 0, sizeof(tx));
    beaconCopyMessage(tx.message, s_cfg.meshBeaconMessage);

    const ChannelKey &c0 = CHANNEL_KEYS[0];
    const uint8_t pi = s_cfg.modemPreset < PRESET_COUNT ? s_cfg.modemPreset : (uint8_t)PRESET_LONG_FAST;
    const char *name = meshBeaconHomeChannelName();
    strncpy(tx.offerChannelName, name, sizeof(tx.offerChannelName) - 1);
    tx.offerChannelName[sizeof(tx.offerChannelName) - 1] = '\0';

    // A private key in a public beacon is a public key: opt-in only. Never
    // while licensed, where channels carry no key to offer.
    if (!lic::active() && s_cfg.meshBeaconOfferPsk
        && c0.keyLen > 0 && c0.keyLen <= sizeof(tx.offerPsk)) {
        memcpy(tx.offerPsk, c0.key, c0.keyLen);
        tx.offerPskLen = c0.keyLen;
    }
    tx.offerRegion = regionCodeToMeshtastic(s_cfg.region);
    // Custom modem settings have no preset to offer: channel + region only.
    if (s_cfg.loraUsePreset) {
        const int mp = presetToMeshtastic(pi);
        if (mp >= 0) {
            tx.hasOfferPreset = true;
            tx.offerPreset    = (uint8_t)mp;
        }
    }
    // The slot only when a receiver would land elsewhere by deriving it from
    // our region, bandwidth and the offered channel name.
    const float derived = regionSlotFreq(s_cfg.region, s_cfg.loraBw, tx.offerChannelName);
    if (fabsf(derived - s_cfg.loraFreq) > 0.0005f) {
        const uint32_t count = regionSlotCount(s_cfg.region, s_cfg.loraBw);
        for (uint32_t n = 0; n < count; n++) {
            if (fabsf(regionSlotFreqNum(s_cfg.region, s_cfg.loraBw, n) - s_cfg.loraFreq) <= 0.0005f) {
                tx.hasOfferSlot = true;
                tx.offerSlot    = n + 1;   // 1-based, like channel_num
                break;
            }
        }
    }

    s_mbPayloadLen   = encodeMeshBeacon(tx, s_mbPayload, sizeof(s_mbPayload));
    s_mbPayloadValid = true;
}

// Recorded before the send, so a crash mid-send cannot cause a re-send. With a
// valid clock the epoch is stored; without one 0 is stored, which boot reads
// as "sent at an unknown time" and so waits a full interval.
static void meshBeaconRecordSent(uint32_t nowMs) {
    s_mbLastSentMs = mbNonZeroMs(nowMs);
    s_mbLastEpoch  = clockIsSet() ? (uint32_t)time(nullptr) : 0;
    Preferences p;
    if (!p.begin("camillia", false)) return;
    p.putUInt(kMbLastSentKey, s_mbLastEpoch);
    p.end();
}

void meshBeaconBoot() {
    uint32_t saved = 0;
    bool     has   = false;
    Preferences p;
    if (p.begin("camillia", true)) {
        has = p.isKey(kMbLastSentKey);
        if (has) saved = p.getUInt(kMbLastSentKey, 0);
        p.end();
    }
    const uint32_t now = millis();
    s_mbSettingsSig = meshBeaconSettingsSignature();
    s_mbNotBeforeMs = mbNonZeroMs(now + kMbSettleMs);
    if (!has) return;

    s_mbLastEpoch = saved;
    if (saved != 0 && clockIsSet()) {
        const uint32_t intervalS = (uint32_t)clampBeaconIntervalH(s_cfg.meshBeaconIntervalH) * 3600UL;
        const uint32_t nowEpoch  = (uint32_t)time(nullptr);
        uint32_t elapsed = nowEpoch > saved ? nowEpoch - saved : 0;
        if (elapsed > intervalS) elapsed = intervalS;
        s_mbLastSentMs = mbNonZeroMs(now - elapsed * 1000UL);
    } else {
        // No clock to measure the gap with: count it as sent just now, so a
        // reboot errs towards waiting, never towards re-beaconing.
        s_mbLastSentMs = mbNonZeroMs(now);
    }
    Serial.printf("[beacon] last sent epoch=%lu, next in %lu s\n", (unsigned long)saved,
                  (unsigned long)(meshBeaconDueInMs(millis()) / 1000UL));
}

MeshBeaconStatus meshBeaconStatus() {
    MeshBeaconStatus st = { MeshBeaconStatus::OFF, 0, s_mbLastEpoch };
    if (!meshBeaconGateOpen()) return st;
    if (discoveryRadioParked()) { st.state = MeshBeaconStatus::HELD_SCAN; return st; }
    if (!meshBeaconTargetRunnable(s_cfg.meshBeaconTargetPreset)) {
        st.state = MeshBeaconStatus::HELD_PRESET;
        return st;
    }
    st.state    = s_mbAirHoldUntilMs ? MeshBeaconStatus::HELD_AIRTIME : MeshBeaconStatus::WAITING;
    st.nextInMs = meshBeaconDueInMs(millis());
    return st;
}

// Reads the clock itself rather than taking core::service()'s: the passes
// ahead of it can each block for a packet's airtime.
void serviceMeshBeacon() {
    const uint32_t now = millis();
    if (s_mbLastServiceMs != 0 && (uint32_t)(now - s_mbLastServiceMs) < kMbServiceGapMs) return;
    s_mbLastServiceMs = mbNonZeroMs(now);

    // Expired holds are cleared, gates or not, so one cannot read as live again
    // after a millis() half-wrap.
    if (s_mbNotBeforeMs && beaconDueInMs(now, 0, 1, s_mbNotBeforeMs) == 0) s_mbNotBeforeMs = 0;
    if (s_mbAirHoldUntilMs && beaconDueInMs(now, 0, 1, s_mbAirHoldUntilMs) == 0) s_mbAirHoldUntilMs = 0;

    if (!meshBeaconGateOpen()) return;
    if (discoveryRadioParked()) return;   // HELD_SCAN: retried once the scan ends
    const uint8_t target = s_cfg.meshBeaconTargetPreset;
    if (!meshBeaconTargetRunnable(target)) return;   // HELD_PRESET
    if (meshBeaconDueInMs(now) != 0) return;

    // A ham-only target region needs no licensed guard here: the beacon only
    // ever uses the current region, which cfgCoerceLicensed() keeps off ham
    // bands unless licensed.
    if (beaconRegionHasDutyCycle(s_cfg.region)) {
        const float airTx = Radio.airUtilTxPercent();
        if (airTx >= kMbAirUtilTxMaxPct) {
            s_mbAirRetryMs     = nextAirtimeRetryMs(s_mbAirRetryMs);
            s_mbAirHoldUntilMs = mbNonZeroMs(now + s_mbAirRetryMs);
            Serial.printf("[beacon] held: TX air-util %.1f%% >= %.0f%% in %s, retry in %lu min\n",
                          (double)airTx, (double)kMbAirUtilTxMaxPct, s_cfg.region,
                          (unsigned long)(s_mbAirRetryMs / 60000UL));
            return;
        }
    }
    s_mbAirHoldUntilMs = 0;

    if (!s_mbPayloadValid) meshBeaconBuildPayload();
    if (s_mbPayloadLen == 0) return;   // nothing to say (cannot happen while the offer is automatic)

    meshBeaconRecordSent(now);

    // The target's public default channel: the default key, named after the
    // preset. Value-initialised so useAead is false and the hash is plain
    // computeChannelHash(name, key, 16).
    const PresetParams &p = kPresets[target];
    ChannelKey key{};
    expandPsk(0x01, key.key);
    key.keyLen = 16;
    key.name   = p.channelName;
    key.hash   = channelKeyHash(key);

    const float freq = regionSlotFreq(s_cfg.region, p.bw, p.channelName);
    const bool retune = !(fabsf(freq - s_cfg.loraFreq) <= 0.0005f &&
                          fabsf(p.bw - s_cfg.loraBw) <= 0.01f &&
                          p.sf == s_cfg.loraSf && p.cr == s_cfg.loraCr);
    bool ok;
    if (retune) {
        TempTuneSnapshot snap = {};
        tempTuneEnter(target, snap, /*renameCh0=*/false);
        ok = Channels.sendMeshBeacon(s_myNodeId, s_mbPayload, s_mbPayloadLen, key);
        tempTuneLeave(snap);   // unconditional: a failed TX must still come home
    } else {
        ok = Channels.sendMeshBeacon(s_myNodeId, s_mbPayload, s_mbPayloadLen, key);
    }

    if (ok) s_mbAirRetryMs = 0;
    Serial.printf("[beacon] %s on %s %.3f MHz (%u bytes, offer ch=%s, psk=%s, retune=%s)\n",
                  ok ? "sent" : "send FAILED", p.channelName, (double)freq,
                  (unsigned)s_mbPayloadLen, s_mbTx.offerChannelName,
                  s_mbTx.offerPskLen ? "yes" : "no", retune ? "yes" : "no");
}
