// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's Live feed lines (linux/gtk/live_line.cpp): the clock split off, each form the core logs written
// out as the LVGL apps write it, less four of their mistakes, the kind of traffic for the filters and colours, and
// the lines the channel wrapped joined up again.
#include "../linux/gtk/live_line.cpp"
#include "test_support.h"

namespace {

using liveline::Class;
using liveline::Filter;
using liveline::Line;
using liveline::Message;

bool split(const char *line, const char *clock, const char *body) {
    std::string c = "unset", b = "unset";
    const bool found = liveline::splitClock(line, c, b);
    return found == (clock != nullptr) && c == (clock ? clock : "") && b == body;
}

void testClock() {
    CHECK(split("14:05 R ABCD>B T c0", "14:05", "R ABCD>B T c0"));
    CHECK(split("2:05 PM T TXT B NR", "2:05 PM", "T TXT B NR"));
    CHECK(split("--:-- T TXT B NR", "--:--", "T TXT B NR"));
    CHECK(split("  12:00   x", "12:00", "x"));
    // A clock with nothing after it, a meridiem run into a word, and lines
    // with none.
    CHECK(split("09:15 AM", nullptr, "09:15 AM"));
    CHECK(split("09:15 AMBER alert", "09:15", "AMBER alert"));
    CHECK(split("12:345 x", nullptr, "12:345 x"));
    CHECK(split("12:00", nullptr, "12:00"));
    CHECK(split("  [position] skip: no fix", nullptr, "[position] skip: no fix"));
}

void testFormat() {
    using liveline::format;
    CHECK(format("14:05 R ABCD>B T c0 h1F") == "14:05 RX text from ABCD to broadcast on ch0 hash 1F");
    CHECK(format("2:05 PM R ABCD>M N c1") == "2:05 PM RX nodeinfo from ABCD to me on ch1");
    CHECK(format("R !1234abcd>U D c2") == "RX data from !1234abcd to node on ch2");
    CHECK(format("14:05 R ACK ABCD 1a2b3c4d h1F") == "14:05 RX routing ACK from ABCD req:1A2B3C4D hash:1F");
    CHECK(format("14:05 R NAK ABCD 1a2b3c4d err3 h1F") ==
          "14:05 RX routing NAK from ABCD req:1A2B3C4D TIMEOUT(3) hash:1F");
    CHECK(format("R NAK ABCD 1a2b3c4d err77 h1F") == "RX routing NAK from ABCD req:1A2B3C4D err:77 hash:1F");
    CHECK(format("--:-- R ABCD ENC hE5") == "--:-- RX encrypted packet from ABCD (hash hE5)");
    CHECK(format("T ACK ABCD OK") == "TX routing ACK to ABCD (OK)");
    CHECK(format("14:05 T TXT B c0 1A2B3C4D") == "14:05 TX text to broadcast on ch0 id:1A2B3C4D");
    CHECK(format("14:05 T TXT B NR") == "14:05 TX text to broadcast not sent (radio not ready)");
    CHECK(format("T NOD U ABCD OK") == "TX nodeinfo unicast to ABCD (OK)");
    CHECK(format("T NOD B ABCD ER") == "TX nodeinfo broadcast to ABCD (ER)");
    CHECK(format("T TEL D 1A2B3C4D OK") == "TX device telemetry to broadcast id:1A2B3C4D (sent)");
    CHECK(format("T TEL E 1A2B3C4D ER") == "TX environment telemetry to broadcast id:1A2B3C4D (failed)");
    CHECK(format("T NBR B 1A2B3C4D OK") == "TX neighborhood info to broadcast id:1A2B3C4D (sent)");
    CHECK(format("T DM PKI ABCD 1A2B3C4D") == "TX DM to ABCD via PKI id:1A2B3C4D");
    CHECK(format("T DM CHAN ABCD 1A2B3C4D c0 h1F t5E6F7A8B") == "TX DM to ABCD via CHAN id:1A2B3C4D");
    CHECK(format("T DM ER noPK") == "TX DM FAILED (noPK)");
    // Forms it has no words for are shown as they are.
    CHECK(format("14:05 T TRC U ABCD 1A2B3C4D RPLY") == "14:05 T TRC U ABCD 1A2B3C4D RPLY");
    CHECK(format("  [position] skip: no fix") == "  [position] skip: no fix");

    // What the LVGL apps get wrong: a failed text read as the radio not being
    // ready, ...
    CHECK(format("14:05 T TXT B ER") == "14:05 TX text to broadcast FAILED");
    CHECK(format("T TXT B XX") == "T TXT B XX");
    // ... a position broadcast on a channel as one sent to a node, ...
    CHECK(format("14:05 T POS B0 1A2B3C4D OK") == "14:05 TX position to broadcast on ch0 id:1A2B3C4D (OK)");
    CHECK(format("T POS B 1A2B3C4D OK") == "TX position to broadcast id:1A2B3C4D (OK)");
    CHECK(format("T POS BCAST 1A2B3C4D OK") == "TX position to broadcast id:1A2B3C4D (OK)");
    CHECK(format("T POS B0X 1A2B3C4D OK") == "TX position to node id:1A2B3C4D (OK)");
    // ... and a request for a node's position with the node's name as its id.
    CHECK(format("14:05 T POS U ABCD 1A2B3C4D ER") == "14:05 TX position request to ABCD id:1A2B3C4D (ER)");
}

void testClassify() {
    using liveline::classify;
    CHECK(classify("14:05 T TXT B ER") == Class::Error);
    CHECK(classify("T DM ER tx") == Class::Error);
    CHECK(classify("14:05 T TRC U ABCD 1A2B3C4D ER") == Class::Error);
    CHECK(classify("R NAK ABCD 1 err3 h1F") == Class::Error);
    // A name that starts with ER is not an error.
    CHECK(classify("14:05 R ERIC>B T c0") == Class::RxText);
    CHECK(classify("14:05 T NOD U ERIC OK") == Class::TxNode);

    CHECK(classify("T ACK ABCD OK") == Class::TxAck);
    CHECK(classify("R ACK ABCD 1 h1F") == Class::RxAck);
    CHECK(classify("T DM PKI ABCD 1A2B3C4D") == Class::TxDm);
    CHECK(classify("R ABCD ENC hE5") == Class::RxEnc);
    CHECK(classify("R ABCD>B T c0") == Class::RxText);
    CHECK(classify("R ABCD>B N c0") == Class::RxNode);
    CHECK(classify("R ABCD>B P c0") == Class::RxPos);
    CHECK(classify("R ABCD>B E c0") == Class::RxTlm);
    CHECK(classify("R ABCD>B D c0") == Class::RxOther);
    CHECK(classify("T TXT B c0 1A2B3C4D") == Class::TxText);
    CHECK(classify("T NOD B ABCD OK") == Class::TxNode);
    CHECK(classify("T POS B0 1A2B3C4D OK") == Class::TxPos);
    CHECK(classify("T TEL D 1A2B3C4D OK") == Class::TxTlm);
    CHECK(classify("T TLM x") == Class::TxTlm);
    CHECK(classify("R something else") == Class::RxOther);
    CHECK(classify("14:05 T TRC U ABCD 1A2B3C4D RPLY") == Class::TxOther);
    CHECK(classify("14:05 Chat server ABCD found") == Class::Default);
    CHECK(classify("14:05 ") == Class::Default);
    CHECK(classify("") == Class::Default);
}

void testFilters() {
    using liveline::matches;
    CHECK(matches(Filter::All, Class::Error));
    CHECK(matches(Filter::Text, Class::RxText) && matches(Filter::Text, Class::TxText));
    CHECK(!matches(Filter::Text, Class::TxDm));
    CHECK(matches(Filter::Dm, Class::TxDm) && !matches(Filter::Dm, Class::RxText));
    CHECK(matches(Filter::Ack, Class::RxAck) && matches(Filter::Ack, Class::TxAck));
    CHECK(matches(Filter::Error, Class::Error) && !matches(Filter::Error, Class::TxOther));
    // Every kind of line has a filter other than All.
    for (int c = static_cast<int>(Class::Default); c <= static_cast<int>(Class::TxOther); c++) {
        int filters = 0;
        for (int f = 1; f < liveline::kFilterCount; f++)
            if (matches(static_cast<Filter>(f), static_cast<Class>(c))) filters++;
        CHECK(filters == 1);
    }
    CHECK(std::string(liveline::filterName(Filter::All)) == "All");
    CHECK(std::string(liveline::filterName(static_cast<Filter>(liveline::kFilterCount - 1))) == "Other");
}

void testColours() {
    using liveline::Rgb;
    CHECK((liveline::fromRgb565(0xF800) == Rgb{255, 0, 0}));
    CHECK((liveline::fromRgb565(0x7BEF) == Rgb{123, 125, 123}));
    // A line of no kind is in its own colour, the core's grey read as white.
    CHECK((liveline::textColor(Class::Default, 0x7BEF) == Rgb{255, 255, 255}));
    CHECK((liveline::textColor(Class::Default, 0x07E0) == Rgb{0, 255, 0}));
    CHECK((liveline::textColor(Class::RxText, 0x7BEF) == Rgb{0, 255, 255}));
    // Red text has a stronger background.
    CHECK(liveline::backgroundOpacity(Class::Error, 0x7BEF) == 60);
    CHECK(liveline::backgroundOpacity(Class::Default, 0xF800) == 60);
    CHECK(liveline::backgroundOpacity(Class::Default, 0x7BEF) == 40);
    CHECK(liveline::backgroundOpacity(Class::TxAck, 0xF800) == 40);
}

void testGroup() {
    using liveline::group;
    CHECK(group({}, -1).empty());

    // The channel wraps at 53 characters; this is how it holds a DM sent over
    // a channel, newest first.
    const std::string dm = "12:34 PM T DM CHAN !12345678 12345678 c0 h12 t12345678";
    std::vector<Line> lines = {
        {"12:34 PM T DM CHAN !12345678 12345678 c0 h12", 0x7BEF, false},
        {"  t12345678", 0x7BEF, false},
        {"12:33 PM R ABCD>B T c0", 0x7BEF, true},
        {"12:32 PM a note long enough to have been wrapped", 0x07E0, false},
        {"  onto two lines", 0x07E0, false},
        {"  and a third", 0x07E0, false},
    };
    std::vector<Message> got = group(lines, 9);
    CHECK(got.size() == 3);
    if (got.size() == 3) {
        CHECK((got[0] == Message{9, dm, 0x7BEF, false}));
        CHECK(liveline::format(got[0].text) == "12:34 PM TX DM to !12345678 via CHAN id:12345678");
        CHECK((got[1] == Message{7, "12:33 PM R ABCD>B T c0", 0x7BEF, true}));
        CHECK(got[2].seq == 6 &&
              got[2].text == "12:32 PM a note long enough to have been wrapped onto two lines and a third");
    }

    // The oldest lines go first, so a message can lose its end but keeps its
    // number.
    lines.pop_back();
    got = group(lines, 9);
    CHECK(got.size() == 3 && got[2].seq == 6 &&
          got[2].text == "12:32 PM a note long enough to have been wrapped onto two lines");

    // A line that runs on from nothing held, or from a line of another colour,
    // stands alone.
    got = group({{"  t12345678", 0x7BEF, false}, {"12:34 x", 0x7BEF, false}, {"  y", 0xF800, false}}, 2);
    CHECK(got.size() == 3);
    if (got.size() == 3) {
        CHECK((got[0] == Message{2, "  t12345678", 0x7BEF, false}));
        CHECK((got[1] == Message{1, "12:34 x", 0x7BEF, false}));
        CHECK((got[2] == Message{0, "  y", 0xF800, false}));
    }
}

}  // namespace

int main() {
    testClock();
    testFormat();
    testClassify();
    testFilters();
    testColours();
    testGroup();
    return test::report();
}
