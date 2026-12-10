// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A temporary retune to another preset that must always be undone, owned by the
// core (issue #180). Shared by the mesh beacon broadcast (beacon_broadcast.h)
// and the LVGL UI's Discovery preset scan; every caller pairs tempTuneEnter()
// with tempTuneLeave(), whatever happened in between.
#include <stdint.h>

// Everything tempTuneLeave() needs to put the radio and channel 0 back exactly
// as they were. Never written to s_cfg (see tempTuneEnter()).
struct TempTuneSnapshot {
    float       freq, bw;
    uint8_t     sf, cr;
    bool        renamed;      // channel 0 was renamed to the target preset's name
    const char *prevName;     // CHANNEL_KEYS[0].name, verbatim
    char        prevBuf[16];  // CHANNEL_KEYS[0].name_buf, verbatim
};

// Parks the radio on `preset`, having snapshotted what it has to go back to in
// snap. renameCh0 renames channel 0 to the preset's name while parked, when it
// still has its preset's default name.
void tempTuneEnter(uint8_t preset, TempTuneSnapshot &snap, bool renameCh0);
// Undoes tempTuneEnter(). Safe to call whatever the parked period did.
void tempTuneLeave(TempTuneSnapshot &snap);
