// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>

// Copies a config-import value into out, dropping a trailing "  # comment".
// The export annotates a few enum/bool lines that way (e.g. "vibration: off
// # off, pulse, ..."), so their parsers must not see the comment. Only for
// such fixed-token values: free text (names, passwords) can contain " #".
inline void cfgValueToken(const char *val, char *out, size_t outSize) {
    if (!outSize) return;
    size_t n = 0;
    while (val && val[n] && val[n] != ' ' && val[n] != '\t' && n + 1 < outSize) {
        out[n] = val[n];
        n++;
    }
    out[n] = '\0';
}
