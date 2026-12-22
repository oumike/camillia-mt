// SPDX-License-Identifier: GPL-3.0-or-later

#include "about_qr.h"
#include "about_qr_data.h"

#include <stdio.h>

bool aboutQrDark(const AboutQr &q, int x, int y) {
    if (x < 0 || y < 0 || x >= q.size || y >= q.size) return false;
    const int i = y * q.size + x;
    return (q.bits[i >> 3] >> (7 - (i & 7))) & 1;
}

void aboutQrForEachRun(const AboutQr &q, void (*fn)(int x, int y, int w, void *ctx), void *ctx) {
    for (int y = 0; y < q.size; y++) {
        int x = 0;
        while (x < q.size) {
            if (!aboutQrDark(q, x, y)) { x++; continue; }
            const int start = x;
            while (x < q.size && aboutQrDark(q, x, y)) x++;
            fn(start, y, x - start, ctx);
        }
    }
}

namespace {
struct SvgSink {
    char *out;
    size_t cap;
    size_t len;
    int offset;
    bool overflow;
};

void svgRun(int x, int y, int w, void *ctx) {
    SvgSink &s = *static_cast<SvgSink *>(ctx);
    if (s.overflow) return;
    const int n = snprintf(s.out + s.len, s.cap - s.len, "M%d %dh%dv1h-%dz",
                           x + s.offset, y + s.offset, w, w);
    if (n < 0 || static_cast<size_t>(n) >= s.cap - s.len) { s.overflow = true; return; }
    s.len += static_cast<size_t>(n);
}
} // namespace

size_t aboutQrSvgPath(const AboutQr &q, int offset, char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    SvgSink sink = {out, cap, 0, offset, false};
    aboutQrForEachRun(q, svgRun, &sink);
    if (sink.overflow) { out[0] = '\0'; return 0; }
    return sink.len;
}
