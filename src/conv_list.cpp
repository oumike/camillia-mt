// SPDX-License-Identifier: GPL-3.0-or-later
#include "conv_list.h"

namespace convl {

int buildRows(Row *out, int max, int meshCount, int globalSlot, bool globalShown,
              const uint32_t *dmNodes, int dmCount) {
    if (!out || max <= 0) return 0;
    int n = 0;
    auto push = [&](RowKind kind, int chanIdx, uint32_t nodeId) {
        if (n < max) out[n++] = Row{kind, chanIdx, nodeId};
    };
    if (globalShown) push(RowKind::Channel, globalSlot, 0);
    for (int i = 0; dmNodes && i < dmCount; i++) push(RowKind::Dm, -1, dmNodes[i]);
    for (int i = 0; i < meshCount; i++) push(RowKind::Channel, i, 0);
    push(RowKind::NewDm, -1, 0);
    return n;
}

int findChannelRow(const Row *rows, int n, int chanIdx) {
    for (int i = 0; rows && i < n; i++) {
        if (rows[i].kind == RowKind::Channel && rows[i].chanIdx == chanIdx) return i;
    }
    return -1;
}

int findDmRow(const Row *rows, int n, uint32_t nodeId) {
    for (int i = 0; rows && i < n; i++) {
        if (rows[i].kind == RowKind::Dm && rows[i].nodeId == nodeId) return i;
    }
    return -1;
}

int stepRow(const Row *rows, int n, int current, int delta, bool includeNewDm) {
    if (!rows || n <= 0) return -1;
    if (current < 0 || current >= n) current = 0;
    const int dir = (delta < 0) ? -1 : 1;
    int steps = (delta < 0) ? -delta : delta;
    int at = current;
    while (steps-- > 0) {
        for (int tries = 0; tries < n; tries++) {
            at = (at + dir + n) % n;
            if (includeNewDm || rows[at].kind != RowKind::NewDm) break;
        }
    }
    return at;
}

}  // namespace convl
