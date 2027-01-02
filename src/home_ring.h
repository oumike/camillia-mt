// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The order a one-axis control (the T-Lora Pager's wheel) visits the Home
// dashboard's widgets in: the weather, then every card of every page of the
// band, and round again. Pure, so tests/test_home_ring.cpp can drive it.

#include <stdint.h>

static constexpr int8_t kHomeRingNone    = -2;   // no cursor: steps in at either end
static constexpr int8_t kHomeRingWeather = -1;

struct HomeRingPos {
    int8_t  page;   // a band page, or one of the two above
    uint8_t card;   // which card on that page
};

// The stop after `at`. `weather`: there is a reading on screen to stop on.
// `cards`: how many cards each of `pages` pages has; a page with none is passed
// over. kHomeRingNone when there is nowhere to stop at all.
inline HomeRingPos homeRingStep(HomeRingPos at, bool forward, bool weather,
                                const uint8_t *cards, int pages) {
    if (at.page >= 0 && at.page < pages) {
        if (forward && at.card + 1 < cards[at.page]) {
            return {at.page, (uint8_t)(at.card + 1)};
        }
        if (!forward && at.card > 0) return {at.page, (uint8_t)(at.card - 1)};
    }
    // The weather is slot 0 of a ring of slots and page p is slot p + 1.
    const int slots = pages + 1;
    int slot = at.page >= 0 ? at.page + 1 : 0;
    if (at.page == kHomeRingNone && forward) slot = slots - 1;   // so the weather is next
    for (int i = 0; i < slots; i++) {
        slot = (slot + (forward ? 1 : slots - 1)) % slots;
        if (slot == 0) {
            if (weather) return {kHomeRingWeather, 0};
        } else if (cards[slot - 1] > 0) {
            return {(int8_t)(slot - 1), (uint8_t)(forward ? 0 : cards[slot - 1] - 1)};
        }
    }
    return {kHomeRingNone, 0};
}
