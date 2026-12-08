// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The Live feed's lines, read as the LVGL apps read them (src/ui/14_live.inc):
// the clock split off the front, the short form the core logs its traffic in
// written out in words, the kind of traffic each line is, for its colours and
// the filters, and the lines the channel wrapped joined up again. Free of the
// firmware and of Arduino, for the host tests.
#include <cstdint>
#include <string>
#include <vector>

namespace liveline {

// The kinds of traffic (LiveTrafficClass).
enum class Class {
    Default,   // none of the others: a note, such as a chat server found
    Error,
    TxAck,
    TxText,
    TxNode,
    TxPos,
    TxTlm,
    TxDm,
    RxAck,
    RxText,
    RxNode,
    RxPos,
    RxTlm,
    RxEnc,
    RxOther,
    TxOther,
};

// The Live screen's filters (LiveFilter), in the order its picker lists them.
enum class Filter { All, Text, Dm, Pos, Tlm, Node, Ack, Enc, Error, Other };
constexpr int kFilterCount = 10;

// liveTimestampAndBody(): the clock a line starts with, "14:05", "2:05 PM", or
// "--:--" while the time is not known, and the body after it. False when it
// starts with none: the body is then the whole line, less its leading spaces.
bool splitClock(const std::string &line, std::string &clock, std::string &body);
// classifyLiveTraffic().
Class classify(const std::string &line);
// formatLiveLineText(): the line in words, its clock first. A line in no form
// the core logs is given back as it is.
std::string format(const std::string &line);
// liveFilterName() and liveFilterMatches().
const char *filterName(Filter f);
bool matches(Filter f, Class c);
// Routing.Error's name, or nullptr for a number it has no name for.
const char *routingErrorName(uint32_t errorReason);

struct Rgb {
    uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Rgb &o) const { return r == o.r && g == o.g && b == o.b; }
};
// tftColorToLv(): an RGB565 colour, as the firmware's colours are.
Rgb fromRgb565(uint16_t c);
// liveLineTrafficColor(), the text's colour, and liveLineBgColor(), behind it.
// lineColor is the colour the line was logged in, RGB565: the text's, for a
// line of no kind.
Rgb textColor(Class c, uint16_t lineColor);
Rgb backgroundColor(Class c);
// How opaque the background is, in percent: more so behind red text.
int backgroundOpacity(Class c, uint16_t lineColor);

// A line of the Live channel as the core holds it: wrapped to the width of
// the LVGL screen, a line that runs on starting with two spaces.
struct Line {
    std::string text;
    uint16_t    color = 0;   // RGB565
    bool        viaMqtt = false;
};

// A line as it was logged, the lines it was wrapped into joined up again.
struct Message {
    // Its first line's number in the channel, counted from the channel's last
    // clear: the same for as long as the core holds the line.
    int         seq = 0;
    std::string text;
    uint16_t    color = 0;
    bool        viaMqtt = false;
    bool operator==(const Message &o) const {
        return seq == o.seq && text == o.text && color == o.color && viaMqtt == o.viaMqtt;
    }
    bool operator!=(const Message &o) const { return !(*this == o); }
};

// The channel's lines, newest first, as ChannelMgr::getLine() gives them, the
// first of them numbered newestSeq: the messages they make, newest first.
std::vector<Message> group(const std::vector<Line> &lines, int newestSeq);

}  // namespace liveline
