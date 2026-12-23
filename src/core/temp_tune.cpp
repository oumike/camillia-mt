// SPDX-License-Identifier: GPL-3.0-or-later
// The temporary retune (temp_tune.h). Moved out of the LVGL build for issue
// #180; it was in src/ui/10_cfg_channels.inc.
#include "temp_tune.h"
#include <string.h>
#include "config_store.h"
#include "hal/mesh_deck_pager.h"   // radioTxChipDbm()
#include "core_state.h"
#include "mesh_channel_plan.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "mesh_rx.h"

static_assert(sizeof(((TempTuneSnapshot *)nullptr)->prevBuf) == sizeof(CHANNEL_KEYS[0].name_buf),
              "TempTuneSnapshot::prevBuf must mirror ChannelKey::name_buf");

// Deliberately NOT applyPresetParams() and NOT the onWebCfgSaved() retune
// sequence, both of which write s_cfg. That would be the whole feature's
// failure mode: markConfigDirty() is called from three dozen unrelated places
// and serviceConfigFlush() writes the *entire* s_cfg to NVS 1.5 s later, so a
// brightness nudge while parked would make the temporary preset permanent.
// Same argument s_powerWifiHold settled for the low-battery Wi-Fi shed: a
// runtime hold is not a configuration change, and must not be able to become
// one. Everything below is derived locally and handed straight to the radio.
//
// renameCh0: Discovery's sweep is an ordinary channel-0 send, and the hash
// stamped on every packet is computeChannelHash(name, key, keyLen) — a sweep
// sent while channel 0 is still called LongFast carries the LongFast hash and
// the mesh we just retuned to hear will drop it. Gated on the same test every
// other path uses, so a primary channel the user deliberately renamed is left
// alone. The beacon passes false: it never goes out on channel 0 (which may
// hold a private key) and stamps the target's public hash itself.
void tempTuneEnter(uint8_t preset, TempTuneSnapshot &snap, bool renameCh0) {
    const PresetParams &p = kPresets[preset < PRESET_COUNT ? preset : (uint8_t)PRESET_LONG_FAST];

    snap.freq = s_cfg.loraFreq;
    snap.bw   = s_cfg.loraBw;
    snap.sf   = s_cfg.loraSf;
    snap.cr   = s_cfg.loraCr;

    snap.renamed = renameCh0 && primaryChannelNameIsPresetDefault();
    if (snap.renamed) {
        snap.prevName = CHANNEL_KEYS[0].name;
        memcpy(snap.prevBuf, CHANNEL_KEYS[0].name_buf, sizeof(snap.prevBuf));
        strncpy(CHANNEL_KEYS[0].name_buf, p.channelName,
                sizeof(CHANNEL_KEYS[0].name_buf) - 1);
        CHANNEL_KEYS[0].name_buf[sizeof(CHANNEL_KEYS[0].name_buf) - 1] = '\0';
        CHANNEL_KEYS[0].name = CHANNEL_KEYS[0].name_buf;
        recomputeChannelHashes();
    }

    // Same slot arithmetic applyPresetParams() runs, read straight out of the
    // preset table instead of through the config struct.
    const float freq = regionSlotFreq(s_cfg.region, p.bw, p.channelName);
    dropPendingRebroadcasts();   // framed for the preset we are leaving
    Radio.reconfigure(freq, p.bw, p.sf, p.cr, radioTxChipDbm(s_cfg));
}

// In reverse: channel 0's name and hashes, the relay queue, then the radio.
void tempTuneLeave(TempTuneSnapshot &snap) {
    if (snap.renamed) {
        memcpy(CHANNEL_KEYS[0].name_buf, snap.prevBuf, sizeof(snap.prevBuf));
        CHANNEL_KEYS[0].name = snap.prevName;
        recomputeChannelHashes();
        snap.renamed = false;
    }
    dropPendingRebroadcasts();   // and the ones framed for the preset we are leaving
    if (s_radioReady) {
        Radio.reconfigure(snap.freq, snap.bw, snap.sf, snap.cr, radioTxChipDbm(s_cfg));
    }
}
