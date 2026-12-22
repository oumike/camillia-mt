// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
// QR codes for the About page, baked at build time by tools/gen_about_qr.py
// (no runtime QR library). Arduino-free so the helpers are host-tested.

#include <stddef.h>
#include <stdint.h>

struct AboutQr {
    const char *url;
    const char *label;     // url as printed under the code
    uint8_t size;          // modules per side
    const uint8_t *bits;   // row-major, MSB first, 1 = dark
};

extern const AboutQr kAboutQrSite;
extern const AboutQr kAboutQrGithub;

// False outside the grid.
bool aboutQrDark(const AboutQr &q, int x, int y);

// Calls fn once per maximal horizontal run of dark modules, row by row.
void aboutQrForEachRun(const AboutQr &q, void (*fn)(int x, int y, int w, void *ctx), void *ctx);

// SVG path data for the dark modules, shifted by offset (the quiet zone).
// Returns the length written, or 0 with out = "" if it does not fit in cap.
size_t aboutQrSvgPath(const AboutQr &q, int offset, char *out, size_t cap);
