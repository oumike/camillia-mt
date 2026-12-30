// SPDX-License-Identifier: GPL-3.0-or-later
// The chat screen's conversation list: which rows it shows, in what order, and
// how prev/next walks them. Pure, so it builds and tests on the host.
#pragma once

#include <stdint.h>

namespace convl {

enum class RowKind : uint8_t { Channel, Dm, NewDm };

// chanIdx: the channel slot (or the Global slot) for Channel rows, -1 otherwise.
// nodeId: the peer for Dm rows, 0 otherwise.
struct Row {
    RowKind  kind;
    int      chanIdx;
    uint32_t nodeId;
};

// Global (when shown), then the DMs in the order given, then the mesh slots,
// then the "New DM" row. Writes at most `max` rows and returns how many.
int buildRows(Row *out, int max, int meshCount, int globalSlot, bool globalShown,
              const uint32_t *dmNodes, int dmCount);

// The row showing that channel / conversation, or -1.
int findChannelRow(const Row *rows, int n, int chanIdx);
int findDmRow(const Row *rows, int n, uint32_t nodeId);

// The conversation `delta` rows from `current`, wrapping, landing on the New DM
// row only when includeNewDm (a drawer cursor). A `current` outside the list
// starts from row 0.
int stepRow(const Row *rows, int n, int current, int delta, bool includeNewDm = false);

}  // namespace convl
