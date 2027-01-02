// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// What a raw-matrix read from the T-Deck's keyboard controller means. Pure, so
// tests/test_tdeck_kb_matrix.cpp can drive it; keyboard.cpp does the I2C.
//
// The layout and the two read modes are LilyGO's examples/Keyboard_ESP32C3
// (Xinyuan-LilyGO/T-Deck). In raw mode a read returns five column bytes, one bit
// per row, seven rows, so bit 7 is never set. In key mode it returns one byte:
// the pending character, or 0.
//
// Raw mode arrived in that firmware in June 2025. A keyboard flashed before then
// ignores the command and keeps answering in key mode, and the I2C read still
// delivers five bytes, so the count proves nothing. Byte 0 is then a character,
// and every letter has the mic key's bit (0x40) set: typing opened the emoji
// tray and lost the letter.

#include <stdint.h>

static constexpr uint8_t kTdeckRawMatrixBytes = 5;

static constexpr uint8_t kTdeckC0Sym = 1u << 2;
static constexpr uint8_t kTdeckC0Alt = 1u << 4;
static constexpr uint8_t kTdeckC0Mic = 1u << 6;
static constexpr uint8_t kTdeckC1LeftShift  = 1u << 6;
static constexpr uint8_t kTdeckC2RightShift = 1u << 3;

inline bool tdeckMatrixPossible(const uint8_t m[kTdeckRawMatrixBytes]) {
    for (uint8_t c = 0; c < kTdeckRawMatrixBytes; c++) {
        if (m[c] & 0x80) return false;
    }
    return true;
}

// ── Does this keyboard have raw mode at all? ─────────────────────────────────
// Proven by reading the matrix just after a character arrives: the key that
// typed it is still down, and only a real matrix shows it in the right place.
struct TdeckRawMode {
    enum State : uint8_t { Unknown, Yes, No };
    State   state  = Unknown;
    uint8_t misses = 0;
};

// A key let go before the read is a miss too, so it takes a run of them.
static constexpr uint8_t kTdeckRawModeMaxMisses = 24;

// Column and row bit of the key that types `key`. False for the keys in column
// 0: its byte is the one an old keyboard puts a character in.
inline bool tdeckKeyPosition(char key, uint8_t &col, uint8_t &bit) {
    static const char kCols[4][8] = {   // C1..C4, R0..R6; '.' types no letter
        "esdpxz.", "rgt.vcf", "uhy\rbnj", "oli\b.mk",
    };
    if (key >= 'A' && key <= 'Z') key = (char)(key + ('a' - 'A'));
    if (key == '.' || key == '\0') return false;
    for (uint8_t c = 0; c < 4; c++) {
        for (uint8_t r = 0; r < 7; r++) {
            if (kCols[c][r] != key) continue;
            col = (uint8_t)(c + 1);
            bit = (uint8_t)(1u << r);
            return true;
        }
    }
    return false;
}

// Whether a read taken now, `key` having just arrived, could settle it.
inline bool tdeckRawModeWorthAsking(const TdeckRawMode &r, char key) {
    uint8_t col, bit;
    return r.state == TdeckRawMode::Unknown && tdeckKeyPosition(key, col, bit);
}

inline void tdeckRawModeObserve(TdeckRawMode &r, const uint8_t m[kTdeckRawMatrixBytes],
                                char key) {
    if (r.state != TdeckRawMode::Unknown) return;
    if (!tdeckMatrixPossible(m)) {
        r.state = TdeckRawMode::No;
        return;
    }
    uint8_t col, bit;
    if (!tdeckKeyPosition(key, col, bit)) return;
    // That key, with or without modifiers, and nothing else.
    bool match = (m[0] & ~(kTdeckC0Sym | kTdeckC0Alt)) == 0;
    for (uint8_t c = 1; c < kTdeckRawMatrixBytes; c++) {
        uint8_t v = m[c];
        if (c == 1) v &= (uint8_t)~kTdeckC1LeftShift;
        if (c == 2) v &= (uint8_t)~kTdeckC2RightShift;
        if (v != (c == col ? bit : 0)) match = false;
    }
    if (match) r.state = TdeckRawMode::Yes;
    else if (++r.misses >= kTdeckRawModeMaxMisses) r.state = TdeckRawMode::No;
}

// ── The microphone key ───────────────────────────────────────────────────────
struct TdeckMicKey {
    bool wasHeld = false;
    bool blocked = false;   // this hold is part of something else
};

// A 0 is Sym + the mic key. Called for each character typed, so the hold that
// typed one is not taken for the mic key once Sym is let go.
inline void tdeckMicNoteChar(TdeckMicKey &k, char key) {
    if (key == '0') k.blocked = true;
}

// True once per press of the mic key on its own. With any other key down it is a
// typed 0, a brush against a neighbour, or the phantom fourth corner that three
// held keys can make in a matrix without diodes (Shift + S + W lands on it).
inline bool tdeckMicPressed(TdeckMicKey &k, const uint8_t m[kTdeckRawMatrixBytes]) {
    if (!tdeckMatrixPossible(m)) return false;
    if (!(m[0] & kTdeckC0Mic)) {
        k.wasHeld = false;
        k.blocked = false;
        return false;
    }
    if (m[0] != kTdeckC0Mic || m[1] || m[2] || m[3] || m[4]) k.blocked = true;
    const bool press = !k.wasHeld && !k.blocked;
    k.wasHeld = true;
    return press;
}
