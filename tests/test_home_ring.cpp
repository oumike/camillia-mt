// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/home_ring.h"
#include "test_support.h"

#include <string>

// Rolls `steps` detents and names each stop: W weather, 0a/0b cards of page 0.
static std::string roll(HomeRingPos at, bool forward, int steps, bool weather,
                        const uint8_t *cards, int pages) {
    std::string out;
    for (int i = 0; i < steps; i++) {
        at = homeRingStep(at, forward, weather, cards, pages);
        if (i) out += ' ';
        if (at.page == kHomeRingWeather) out += 'W';
        else if (at.page == kHomeRingNone) out += '-';
        else { out += (char)('0' + at.page); out += (char)('a' + at.card); }
    }
    return out;
}

int main() {
    const HomeRingPos none{kHomeRingNone, 0};
    const uint8_t pager[] = {2, 2};       // charts, then both node lists
    CHECK(roll(none, true, 6, true, pager, 2) == "W 0a 0b 1a 1b W");
    CHECK(roll(none, false, 6, true, pager, 2) == "1b 1a 0b 0a W 1b");
    // No weather reading on screen.
    CHECK(roll(none, true, 5, false, pager, 2) == "0a 0b 1a 1b 0a");
    CHECK(roll(none, false, 5, false, pager, 2) == "1b 1a 0b 0a 1b");
    // The reading went away under the cursor.
    CHECK(roll({kHomeRingWeather, 0}, true, 1, false, pager, 2) == "0a");
    // A list to a page, and a page with no card on it.
    const uint8_t narrow[] = {2, 1, 1};
    CHECK(roll(none, true, 6, true, narrow, 3) == "W 0a 0b 1a 2a W");
    const uint8_t gap[] = {2, 0, 1};
    CHECK(roll(none, true, 5, true, gap, 3) == "W 0a 0b 2a W");
    CHECK(roll(none, false, 4, true, gap, 3) == "2a 0b 0a W");
    // Nothing to land on, or only the weather.
    const uint8_t empty[] = {0};
    CHECK(roll(none, true, 2, false, empty, 1) == "- -");
    CHECK(roll(none, true, 2, true, empty, 1) == "W W");
    CHECK(roll(none, false, 2, true, nullptr, 0) == "W W");
    return test::report();
}
