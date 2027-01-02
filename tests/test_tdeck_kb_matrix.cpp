// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/tdeck_kb_matrix.h"
#include "test_support.h"

#include <initializer_list>

// Samples are written {C0, C1, C2, C3, C4}, one bit per row, as LilyGO's
// keyboard firmware returns them in raw mode.

static bool press(TdeckMicKey &k, uint8_t c0, uint8_t c1 = 0, uint8_t c2 = 0,
                  uint8_t c3 = 0, uint8_t c4 = 0) {
    const uint8_t m[5] = {c0, c1, c2, c3, c4};
    return tdeckMicPressed(k, m);
}

static void micAloneIsOnePress() {
    TdeckMicKey k;
    CHECK(!press(k, 0));
    CHECK(press(k, 0x40));
    CHECK(!press(k, 0x40));   // still held
    CHECK(!press(k, 0));
    CHECK(press(k, 0x40));    // pressed again
}

static void typingZeroIsNotAPress() {
    TdeckMicKey k;
    CHECK(!press(k, 0x04));          // Sym down
    CHECK(!press(k, 0x44));          // Sym + mic: a typed 0
    CHECK(!press(k, 0x40));          // Sym let go first
    CHECK(!press(k, 0));
    CHECK(press(k, 0x40));           // and the key works again

    // Sym came up before any sample saw it; the 0 itself still says so.
    TdeckMicKey fast;
    tdeckMicNoteChar(fast, '0');
    CHECK(!press(fast, 0x40));
    CHECK(!press(fast, 0));
    CHECK(press(fast, 0x40));
}

static void otherKeysDownIsNotAPress() {
    TdeckMicKey k;
    CHECK(!press(k, 0x42, 0x42));    // W + S + Shift ghosting the mic position
    CHECK(!press(k, 0));
    CHECK(!press(k, 0x40, 0, 0, 0, 0x20));   // mic brushed while M is down
}

static void impossibleSampleIsIgnored() {
    TdeckMicKey k;
    CHECK(!press(k, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF));
    CHECK(!press(k, 0x40, 0xFF, 0xFF, 0xFF, 0xFF));
    CHECK(press(k, 0x40));
}

static void observe(TdeckRawMode &r, char key, uint8_t c0, uint8_t c1, uint8_t c2,
                    uint8_t c3, uint8_t c4) {
    const uint8_t m[5] = {c0, c1, c2, c3, c4};
    tdeckRawModeObserve(r, m, key);
}

static void provenByTheKeyThatIsDown() {
    TdeckRawMode e;
    observe(e, 'e', 0, 0x01, 0, 0, 0);
    CHECK(e.state == TdeckRawMode::Yes);
    TdeckRawMode shifted;
    observe(shifted, 'E', 0, 0x41, 0, 0, 0);
    CHECK(shifted.state == TdeckRawMode::Yes);
    TdeckRawMode rightShift;
    observe(rightShift, 'K', 0, 0, 0x08, 0, 0x40);
    CHECK(rightShift.state == TdeckRawMode::Yes);
    TdeckRawMode alt;
    observe(alt, 'h', 0x10, 0, 0, 0x02, 0);
    CHECK(alt.state == TdeckRawMode::Yes);
    TdeckRawMode enter;
    observe(enter, 0x0D, 0, 0, 0, 0x08, 0);
    CHECK(enter.state == TdeckRawMode::Yes);
    TdeckRawMode bksp;
    observe(bksp, 0x08, 0, 0, 0, 0, 0x08);
    CHECK(bksp.state == TdeckRawMode::Yes);
}

// Keyboard firmware from before June 2025 ignores the raw command and answers
// with the next typed character, then whatever fills the rest of the read.
static void oldFirmwareIsNeverProven() {
    for (int fill : {0x00, 0xFF, 0x01, 0x40}) {
        for (int pending = 0x20; pending < 0x7F; pending++) {
            TdeckRawMode r;
            for (char c = 'a'; c <= 'z'; c++) {
                const uint8_t f = (uint8_t)fill;
                observe(r, c, (uint8_t)pending, f, f, f, f);
                observe(r, c, 0, f, f, f, f);
            }
            CHECK(r.state == TdeckRawMode::No);
        }
    }
}

static void oneMissDoesNotGiveUp() {
    TdeckRawMode r;
    observe(r, 'e', 0, 0, 0, 0, 0);              // let go before the read
    CHECK(r.state == TdeckRawMode::Unknown);
    observe(r, 'e', 0, 0x01, 0, 0, 0);
    CHECK(r.state == TdeckRawMode::Yes);
    observe(r, 'e', 0xFF, 0xFF, 0xFF, 0xFF, 0xFF);   // a bad read later
    CHECK(r.state == TdeckRawMode::Yes);
}

static void columnZeroProvesNothing() {
    // A space held reads 0x20, which is also the character for space.
    TdeckRawMode r;
    for (int i = 0; i < 100; i++) observe(r, ' ', 0x20, 0, 0, 0, 0);
    CHECK(r.state == TdeckRawMode::Unknown);
    CHECK(!tdeckRawModeWorthAsking(r, ' '));
    CHECK(!tdeckRawModeWorthAsking(r, 'q'));
    CHECK(tdeckRawModeWorthAsking(r, 'e'));
    r.state = TdeckRawMode::Yes;
    CHECK(!tdeckRawModeWorthAsking(r, 'e'));
}

int main() {
    micAloneIsOnePress();
    typingZeroIsNotAPress();
    otherKeysDownIsNotAPress();
    impossibleSampleIsIgnored();
    provenByTheKeyThatIsDown();
    oldFirmwareIsNeverProven();
    oneMissDoesNotGiveUp();
    columnZeroProvesNothing();
    return test::report();
}
