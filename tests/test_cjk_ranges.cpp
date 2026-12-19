// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/cjk_ranges.h"
#include "test_support.h"

#include <initializer_list>

// The proxy must claim only what the Chinese font is for, so Latin, emoji and
// the typographic punctuation the Latin faces already draw never reach it.
static void claimsCjkBlocks() {
    for (uint32_t cp : {0x4E00u, 0x4F60u, 0x9FFFu, 0x3000u, 0x3002u, 0x303Fu, 0xFF01u, 0xFF0Cu, 0xFF5Eu})
        CHECK(cjkProxyClaims(cp));
}

static void leavesEverythingElse() {
    for (uint32_t cp : {0x4DFFu, 0xA000u, 0x2FFFu, 0x3040u, 0xFF00u, 0xFF5Fu, 0x2014u, 0x2026u, 0x201Cu,
                        0x00B7u, (uint32_t)'A', 0x1F600u})
        CHECK(!cjkProxyClaims(cp));
}

static void cacheFitsBudget() {
    CHECK(cjkCacheGlyphs(14, 16384) == 53);
    CHECK(cjkCacheGlyphs(10, 4096) == 19);
    CHECK(cjkCacheGlyphs(48, 4096) == 4);
}

int main() {
    claimsCjkBlocks();
    leavesEverythingElse();
    cacheFitsBudget();
    return test::report();
}
