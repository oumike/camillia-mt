// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Mesh Deck LoRa Pager / Pager 1W expansion (issue #174), and the board-neutral
// questions the shared code asks about the hardware it adds.
//
// The Pager replaces the LoRa Junior module and brings a TCXO E22 radio, a
// buzzer, a vibration motor and a microSD slot. Whether one is fitted is only
// known at runtime -- meshDeckProbePager() in mesh_radio.cpp decides it before
// storage and audio come up -- so everything it adds is gated on
// meshDeckPagerPresent(), never on the build alone. On every other board these
// helpers fold to compile-time constants.
#include <stdint.h>
#include "config.h"
#include "config_io.h"

#if defined(DEVICE_MESH_DECK)
// Probes the radio with the Pager's TCXO voltage. Idempotent; the first call
// does the work. Must run before storage and before anything plays a tone.
bool meshDeckProbePager();
// The probe's answer: true when the TCXO radio came up.
bool meshDeckPagerPresent();
// True when the probe got no reply at all from the radio -- in practice a
// microSD card in the Pager that holds the shared MISO line.
bool meshDeckRadioBusBlocked();
#endif

// Can this unit make a sound through BOARD_BUZZER right now?
inline bool boardBuzzerPresent() {
#if defined(DEVICE_MESH_DECK)
    return meshDeckPagerPresent();
#else
    return BOARD_BUZZER >= 0;
#endif
}

// Can this unit make any alert sound right now? HAS_AUDIO_ALERTS says the
// build has a path; this says the hardware behind it is fitted. Gates the
// sound settings rows, device and web alike.
inline bool boardAudioPresent() {
#if defined(DEVICE_MESH_DECK)
    return meshDeckPagerPresent();
#else
    return HAS_AUDIO_ALERTS != 0;
#endif
}

// Is a vibration motor fitted? Only meaningful where HAS_HAPTIC is 1.
inline bool boardHapticPresent() {
#if defined(DEVICE_MESH_DECK)
    return meshDeckPagerPresent();
#else
    return true;
#endif
}

// dB an external PA adds after the radio chip. Every power the user sees is
// chip dBm (RhinoConfig::loraPower) plus this; nothing stored changes.
inline int radioPaGainDb(const RhinoConfig &c) {
#if defined(DEVICE_MESH_DECK)
    return (meshDeckPagerPresent() && cfgPagerModule(c) == kPagerModule1W)
               ? MESH_DECK_PAGER_1W_GAIN_DB : 0;
#else
    (void)c;
    return 0;
#endif
}

// Highest chip dBm the radio may be set to. A Pager 1W with high power off is
// held to the standard Pager's output: MESH_POWER dBm leaving the antenna.
inline int radioChipDbmMax(const RhinoConfig &c) {
#if defined(DEVICE_MESH_DECK)
    if (meshDeckPagerPresent() && cfgPagerModule(c) == kPagerModule1W && !cfgPagerHighPower(c))
        return MESH_POWER - MESH_DECK_PAGER_1W_GAIN_DB;
#else
    (void)c;
#endif
    return MESH_POWER;
}

// The chip dBm to hand the radio: the stored power, under the cap.
inline uint8_t radioTxChipDbm(const RhinoConfig &c) {
    const int cap = radioChipDbmMax(c);
    return (uint8_t)(c.loraPower > cap ? cap : c.loraPower);
}

// Chip dBm <-> the output dBm the user sees and types.
inline int radioOutputDbm(const RhinoConfig &c, int chipDbm) { return chipDbm + radioPaGainDb(c); }
inline uint8_t radioChipDbmFromOutput(const RhinoConfig &c, long outDbm) {
    const long chip = outDbm - radioPaGainDb(c);
    const long cap = radioChipDbmMax(c);
    return (uint8_t)(chip < 1 ? 1 : (chip > cap ? cap : chip));
}
