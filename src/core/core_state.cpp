// SPDX-License-Identifier: GPL-3.0-or-later
#include "core_state.h"
#include <Arduino.h>

RhinoConfig s_cfg;
uint32_t    s_myNodeId = 0;
bool        s_radioReady = false;
bool        s_firstBoot = false;
bool        s_presetScanActive = false;
bool        s_configDirty = false;
uint32_t    s_configDirtyAtMs = 0;

void markConfigDirty() {
    s_configDirty     = true;
    s_configDirtyAtMs = millis();
}
