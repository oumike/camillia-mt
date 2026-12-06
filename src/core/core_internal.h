// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Shared by the core's own modules. Front ends use core.h.
#include <Arduino.h>
#include <stdint.h>
#include "core.h"

// Live-feed colours (RGB565), the LovyanGFX values; the TFT_* names are the
// display's.
static constexpr uint16_t kLiveGrey  = 0x7BEF;   // TFT_DARKGREY
static constexpr uint16_t kLiveRed   = 0xF800;   // TFT_RED
static constexpr uint16_t kLiveGreen = 0x07E0;   // TFT_GREEN

namespace core {
extern PhaseHook g_phaseHook;
}

// Times a statement as one phase of the front end's loop profiler
// (core::setPhaseHook()), as LOOP_PHASE does in the LVGL loop. __VA_ARGS__ so
// assignments and multi-argument calls pass through unchanged.
#define CORE_PHASE(tag, ...) do {                                \
        const core::PhaseHook _cph = core::g_phaseHook;          \
        const uint32_t _cp0 = _cph ? millis() : 0;               \
        __VA_ARGS__;                                             \
        if (_cph) _cph(tag, millis() - _cp0);                    \
    } while (0)
