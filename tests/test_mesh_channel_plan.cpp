// SPDX-License-Identifier: GPL-3.0-or-later
// test-cflags: -Ihost -I../src -DDEVICE_TDECK -Wno-missing-field-initializers
// test-deps: licensed_mode.cpp
// Host tests for the region slot rule (Meshtastic 2.8.3, #12427): a region's
// override slot is used only when it exists at the bandwidth in use.
#include "../src/mesh_channel_plan.h"
#include "test_support.h"

#include <math.h>

static bool near(float a, float b) { return fabsf(a - b) < 0.0005f; }

// The name hash re-derived (djb2), so no check asks the module to check itself.
static uint32_t djb2(const char *s) {
    uint32_t h = 5381;
    for (; *s; s++) h = ((h << 5) + h) + (unsigned char)*s;
    return h;
}

int main() {
    // ITU2_70CM pins slot 137. At 62.5 kHz the band has 300 slots, so it fits.
    CHECK(regionSlotCount("ITU2_70CM", 62.5f) == 300);
    CHECK(near(regionSlotFreq("ITU2_70CM", 62.5f, "anything"),
               regionSlotFreqNum("ITU2_70CM", 62.5f, 136)));

    // At 500 kHz there are only 56: the pin no longer fits, so the channel name
    // picks the slot, and the frequency stays inside the band.
    const uint32_t wide = regionSlotCount("ITU2_70CM", 500.0f);
    CHECK(wide == 56);
    const float f = regionSlotFreq("ITU2_70CM", 500.0f, "LongTurbo");
    CHECK(f < 450.0f && f > 420.0f);
    CHECK(near(f, regionSlotFreqNum("ITU2_70CM", 500.0f, djb2("LongTurbo") % wide)));
    CHECK(djb2("LongTurbo") % wide != wide - 1);   // not where the old clamp landed

    // Classic regions hash as before.
    CHECK(near(regionSlotFreq("US", 250.0f, "LongFast"), 906.875f));
    return test::report();
}
