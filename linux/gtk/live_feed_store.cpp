// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's Live feed, on the core thread (core_thread.h): the lines the
// core logs to the Live channel (CHAN_LIVE), as the LVGL Live screen reads
// them (src/ui/18_live_tools_mecp.inc, refreshLiveView()).
#include <Arduino.h>

#include <string.h>

#include <string>
#include <utility>
#include <vector>

#include "channel_mgr.h"
#include "config.h"
#include "core_thread.h"
#include "live_line.h"

namespace {

// How often the window is told of a change, at most. The LVGL screen looks
// every 30 ms; a burst of lines is one update here instead.
constexpr uint32_t kUpdateGapMs = 100;

bool     s_open = false;
// A new one each time the channel is emptied: the lines are numbered from
// nothing again after, so a number means the same line only within one.
uint32_t s_generation = 0;
// The channel as the window was last told of it, and when.
bool     s_haveTold = false;
int      s_toldCount = 0;
uint32_t s_toldRevision = 0;
uint32_t s_toldMs = 0;

void tell(uint32_t nowMs) {
    const Channel &ch = Channels.get(CHAN_LIVE);
    if (s_haveTold) {
        if (ch.count == s_toldCount && ch.revision == s_toldRevision) return;
        // A line added moves the count and the revision on by one each;
        // emptying the channel moves the revision only, the count back to 0.
        if (ch.count < s_toldCount || ch.revision - s_toldRevision != static_cast<uint32_t>(ch.count - s_toldCount))
            s_generation++;
    }

    std::vector<liveline::Line> lines;
    for (int row = 0;; row++) {
        const DisplayLine *dl = Channels.getLine(CHAN_LIVE, row);
        if (!dl) break;
        lines.push_back(liveline::Line{std::string(dl->text, strnlen(dl->text, sizeof dl->text)), dl->color,
                                       dl->viaMqtt});
    }
    corehost::LiveFeedUpdate u;
    u.generation = s_generation;
    u.messages = liveline::group(lines, ch.count - 1 - ch.scrollOff);
    corehost::push(std::move(u));

    s_haveTold = true;
    s_toldCount = ch.count;
    s_toldRevision = ch.revision;
    s_toldMs = nowMs;
}

}  // namespace

void livefeedstore::open() {
    s_open = true;
    // The newest line first, as the LVGL screen opens.
    Channels.get(CHAN_LIVE).scrollOff = 0;
    // The window starts empty: all it is told is new to it.
    s_haveTold = false;
    s_generation++;
    tell(millis());
}

void livefeedstore::close() { s_open = false; }

// The LVGL screen's Clear.
void livefeedstore::clear() {
    Channels.clearChannel(CHAN_LIVE);
    if (s_open) tell(millis());
}

void livefeedstore::service(uint32_t nowMs) {
    if (!s_open || nowMs - s_toldMs < kUpdateGapMs) return;
    tell(nowMs);
}
