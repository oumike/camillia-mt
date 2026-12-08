// SPDX-License-Identifier: GPL-3.0-or-later
#include "live_line.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace liveline {
namespace {

bool isDigit(char c) { return c >= '0' && c <= '9'; }

bool startsWith(const char *s, const char *prefix) { return std::strncmp(s, prefix, std::strlen(prefix)) == 0; }

// liveFindClock() anchored at the first byte: the byte just past the clock, its
// " AM" or " PM" included, or nullptr. Each byte is looked at only once the one
// before it has been found not to end the string.
const char *clockEnd(const char *s) {
    const char *m = s;
    if (!isDigit(m[0])) return nullptr;
    if (isDigit(m[1])) m++;
    if (m[1] != ':' || !isDigit(m[2]) || !isDigit(m[3])) return nullptr;
    const char *end = m + 4;
    // The meridiem only with a space or the end after it, so that "09:15 AMBER
    // alert" keeps the first letters of its body.
    if (end[0] == ' ' && (end[1] == 'A' || end[1] == 'P') && end[2] == 'M' && (end[3] == ' ' || end[3] == '\0'))
        end += 3;
    return end;
}

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
std::string printed(const char *format, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, format);
    const int n = std::vsnprintf(buf, sizeof buf, format, ap);
    va_end(ap);
    if (n < 0) return std::string();
    return std::string(buf, std::min(static_cast<size_t>(n), sizeof buf - 1));
}

const char *portLabel(const char *tag) {
    if (!std::strcmp(tag, "T")) return "text";
    if (!std::strcmp(tag, "N")) return "nodeinfo";
    if (!std::strcmp(tag, "P")) return "position";
    if (!std::strcmp(tag, "E")) return "telemetry";
    if (!std::strcmp(tag, "R")) return "traceroute";
    if (!std::strcmp(tag, "A")) return "routing";
    return "data";
}

const char *destLabel(const char *tag) {
    if (!std::strcmp(tag, "B") || !std::strcmp(tag, "BCAST")) return "broadcast";
    if (!std::strcmp(tag, "M")) return "me";
    return "node";
}

// A position goes out on each channel in turn, so its broadcast is "B" and the
// channel: "B0" is a broadcast on channel 0 (the LVGL apps call it a node).
std::string positionDestLabel(const char *tag) {
    if (tag[0] == 'B' && tag[1]) {
        const char *p = tag + 1;
        while (isDigit(*p)) p++;
        if (!*p) return std::string("broadcast on ch") + (tag + 1);
    }
    return destLabel(tag);
}

const char *txResultLabel(const char *tag) {
    if (!tag[0]) return "unknown";
    if (!std::strcmp(tag, "OK")) return "sent";
    if (!std::strcmp(tag, "ER")) return "failed";
    if (!std::strcmp(tag, "NR")) return "radio not ready";
    return tag;
}

const char *telemetryKindLabel(const char *tag) {
    if (!std::strcmp(tag, "D")) return "device telemetry";
    if (!std::strcmp(tag, "E")) return "environment telemetry";
    return "telemetry";
}

// The line in words, without its clock; empty for a line in no form the core
// logs.
std::string formatBody(const char *body) {
    char who[20] = {};
    char dst[8] = {};
    char tag[12] = {};
    char stat[12] = {};
    char id[16] = {};
    char hash[4] = {};
    int ch = -1;
    unsigned long reqId = 0;
    unsigned long err = 0;
    // Where a form ends in words rather than a field, %n proves they were
    // there: sscanf() counts only the fields it filled, so without it
    // "T TXT B ER" passes for "T TXT %7s NR".
    int end = 0;

    if (std::sscanf(body, "R %19[^>]>%7s %11s c%d h%3s", who, dst, tag, &ch, hash) == 5)
        return printed("RX %s from %s to %s on ch%d hash %s", portLabel(tag), who, destLabel(dst), ch, hash);
    if (std::sscanf(body, "R %19[^>]>%7s %11s c%d", who, dst, tag, &ch) == 4)
        return printed("RX %s from %s to %s on ch%d", portLabel(tag), who, destLabel(dst), ch);
    if (std::sscanf(body, "R ACK %19s %8lx h%3s", who, &reqId, hash) == 3)
        return printed("RX routing ACK from %s req:%08lX hash:%s", who, reqId, hash);
    if (std::sscanf(body, "R NAK %19s %8lx err%lu h%3s", who, &reqId, &err, hash) == 4) {
        if (const char *name = routingErrorName(static_cast<uint32_t>(err)))
            return printed("RX routing NAK from %s req:%08lX %s(%lu) hash:%s", who, reqId, name, err, hash);
        return printed("RX routing NAK from %s req:%08lX err:%lu hash:%s", who, reqId, err, hash);
    }
    if (std::sscanf(body, "R %19s ENC %11s", who, stat) == 2)
        return printed("RX encrypted packet from %s (hash %s)", who, stat);
    if (std::sscanf(body, "T ACK %19s %11s", who, stat) == 2) return printed("TX routing ACK to %s (%s)", who, stat);
    if (std::sscanf(body, "T TXT %7s c%d %15s", dst, &ch, id) == 3)
        return printed("TX text to %s on ch%d id:%s", destLabel(dst), ch, id);
    end = 0;
    if (std::sscanf(body, "T TXT %7s NR%n", dst, &end) == 1 && end > 0)
        return printed("TX text to %s not sent (radio not ready)", destLabel(dst));
    end = 0;
    if (std::sscanf(body, "T TXT %7s ER%n", dst, &end) == 1 && end > 0)
        return printed("TX text to %s FAILED", destLabel(dst));
    // A request for a node's position names the node, where a broadcast has
    // only the channel; read as a broadcast, its name came out as the id.
    if (std::sscanf(body, "T POS U %19s %15s %11s", who, id, stat) == 3)
        return printed("TX position request to %s id:%s (%s)", who, id, stat);
    if (std::sscanf(body, "T POS %7s %15s %11s", dst, id, stat) == 3)
        return printed("TX position to %s id:%s (%s)", positionDestLabel(dst).c_str(), id, stat);
    if (std::sscanf(body, "T NOD %7s %19s %11s", dst, who, stat) == 3)
        return printed("TX nodeinfo %s to %s (%s)", std::strcmp(dst, "U") ? "broadcast" : "unicast", who, stat);
    if (std::sscanf(body, "T TEL %7s %15s %11s", dst, id, stat) == 3)
        return printed("TX %s to broadcast id:%s (%s)", telemetryKindLabel(dst), id, txResultLabel(stat));
    if (std::sscanf(body, "T NBR %7s %15s %11s", dst, id, stat) == 3)
        return printed("TX neighborhood info to %s id:%s (%s)", destLabel(dst), id, txResultLabel(stat));
    if (std::sscanf(body, "T DM %11s %19s %15s", tag, who, id) == 3)
        return printed("TX DM to %s via %s id:%s", who, tag, id);
    if (std::sscanf(body, "T DM ER %11s", stat) == 1) return printed("TX DM FAILED (%s)", stat);
    return std::string();
}

// " ER" as a word: the LVGL apps take it anywhere, so a node called ERIC is
// an error.
bool hasErrorWord(const char *body) {
    for (const char *p = std::strstr(body, " ER"); p; p = std::strstr(p + 1, " ER"))
        if (p[3] == ' ' || p[3] == '\0') return true;
    return false;
}

uint16_t textColor565(Class c, uint16_t lineColor) {
    switch (c) {
        case Class::Error: return 0xF800;
        case Class::TxAck: return 0x07E0;
        case Class::RxAck: return 0x57EA;
        // The LVGL apps give the two the colour chosen for the user's own
        // messages; yellow is what that is unless it is changed.
        case Class::TxText: return 0xFFE0;
        case Class::TxNode: return 0xF39C;
        case Class::TxPos: return 0xFD20;
        case Class::TxTlm: return 0x07FF;
        case Class::TxDm: return 0xF81F;
        case Class::RxText: return 0x07FF;
        case Class::RxNode: return 0x7DFF;
        case Class::RxPos: return 0xFDF0;
        case Class::RxTlm: return 0xA7EA;
        case Class::RxEnc: return 0xFDA0;
        case Class::RxOther: return 0x9DFF;
        case Class::TxOther: return 0xFFE0;
        case Class::Default: break;
    }
    // The grey the core logs most lines in reads as white.
    return lineColor == 0x7BEF ? 0xFFFF : lineColor;
}

Rgb fromHex(uint32_t hex) {
    return Rgb{static_cast<uint8_t>(hex >> 16), static_cast<uint8_t>(hex >> 8), static_cast<uint8_t>(hex)};
}

}  // namespace

bool splitClock(const std::string &line, std::string &clock, std::string &body) {
    clock.clear();
    const char *s = line.c_str();
    while (*s == ' ') s++;
    body = s;
    if (std::strlen(s) < 6) return false;
    const char *end = clockEnd(s);
    // "--:--" is the clock before the time is known.
    if (startsWith(s, "--:-- ")) end = s + 5;
    // A clock is followed by the space before the body, or it is the start of
    // the body.
    if (!end || *end != ' ') return false;
    clock.assign(s, end);
    while (*end == ' ') end++;
    body = end;
    return true;
}

Class classify(const std::string &line) {
    std::string clock, text;
    splitClock(line, clock, text);
    const char *body = text.c_str();
    if (!body[0]) return Class::Default;

    if (hasErrorWord(body) || startsWith(body, "R NAK")) return Class::Error;
    if (startsWith(body, "T ACK")) return Class::TxAck;
    if (startsWith(body, "R ACK")) return Class::RxAck;
    if (startsWith(body, "T DM")) return Class::TxDm;
    if (startsWith(body, "R ") && std::strstr(body, " ENC ")) return Class::RxEnc;

    char who[20] = {};
    char dst[8] = {};
    char tag[12] = {};
    int ch = -1;
    if (std::sscanf(body, "R %19[^>]>%7s %11s c%d", who, dst, tag, &ch) == 4) {
        if (!std::strcmp(tag, "T")) return Class::RxText;
        if (!std::strcmp(tag, "N")) return Class::RxNode;
        if (!std::strcmp(tag, "P")) return Class::RxPos;
        if (!std::strcmp(tag, "E")) return Class::RxTlm;
        return Class::RxOther;
    }

    if (startsWith(body, "T TXT")) return Class::TxText;
    if (startsWith(body, "T NOD")) return Class::TxNode;
    if (startsWith(body, "T POS")) return Class::TxPos;
    if (startsWith(body, "T TLM") || startsWith(body, "T TEL")) return Class::TxTlm;
    if (startsWith(body, "R ")) return Class::RxOther;
    if (startsWith(body, "T ")) return Class::TxOther;
    return Class::Default;
}

std::string format(const std::string &line) {
    std::string clock, body;
    splitClock(line, clock, body);
    const std::string words = formatBody(body.c_str());
    if (words.empty()) return line;
    return clock.empty() ? words : clock + " " + words;
}

const char *filterName(Filter f) {
    switch (f) {
        case Filter::Text: return "Text";
        case Filter::Dm: return "DMs";
        case Filter::Pos: return "Position";
        case Filter::Tlm: return "Telemetry";
        case Filter::Node: return "Node info";
        case Filter::Ack: return "ACKs";
        case Filter::Enc: return "Encrypted";
        case Filter::Error: return "Errors";
        case Filter::Other: return "Other";
        case Filter::All: break;
    }
    return "All";
}

bool matches(Filter f, Class c) {
    switch (f) {
        case Filter::All: return true;
        case Filter::Text: return c == Class::RxText || c == Class::TxText;
        case Filter::Dm: return c == Class::TxDm;
        case Filter::Pos: return c == Class::RxPos || c == Class::TxPos;
        case Filter::Tlm: return c == Class::RxTlm || c == Class::TxTlm;
        case Filter::Node: return c == Class::RxNode || c == Class::TxNode;
        case Filter::Ack: return c == Class::RxAck || c == Class::TxAck;
        case Filter::Enc: return c == Class::RxEnc;
        case Filter::Error: return c == Class::Error;
        // Whatever the others do not take, so that every line has a filter.
        case Filter::Other: return c == Class::RxOther || c == Class::TxOther || c == Class::Default;
    }
    return true;
}

const char *routingErrorName(uint32_t errorReason) {
    switch (errorReason) {
        case 0: return "NONE";
        case 1: return "NO_ROUTE";
        case 2: return "GOT_NAK";
        case 3: return "TIMEOUT";
        case 4: return "NO_INTERFACE";
        case 5: return "MAX_RETRANSMIT";
        case 6: return "NO_CHANNEL";
        case 7: return "TOO_LARGE";
        case 8: return "NO_RESPONSE";
        case 9: return "DUTY_CYCLE_LIMIT";
        case 35: return "PKI_UNKNOWN_PUBKEY";
        default: return nullptr;
    }
}

Rgb fromRgb565(uint16_t c) {
    return Rgb{static_cast<uint8_t>(((c >> 11) & 0x1F) * 255 / 31), static_cast<uint8_t>(((c >> 5) & 0x3F) * 255 / 63),
               static_cast<uint8_t>((c & 0x1F) * 255 / 31)};
}

Rgb textColor(Class c, uint16_t lineColor) { return fromRgb565(textColor565(c, lineColor)); }

Rgb backgroundColor(Class c) {
    switch (c) {
        case Class::Error: return fromHex(0x4A1D1D);
        case Class::TxAck: return fromHex(0x1E3E27);
        case Class::RxAck: return fromHex(0x1B3E34);
        case Class::TxText: return fromHex(0x4A4318);
        case Class::TxNode: return fromHex(0x4A2D1F);
        case Class::TxPos: return fromHex(0x4A3418);
        case Class::TxTlm: return fromHex(0x1A3B40);
        case Class::TxDm: return fromHex(0x33224A);
        case Class::RxText: return fromHex(0x12345D);
        case Class::RxNode: return fromHex(0x1D2E58);
        case Class::RxPos: return fromHex(0x1A3754);
        case Class::RxTlm: return fromHex(0x1A3A3E);
        case Class::RxEnc: return fromHex(0x4A3618);
        case Class::RxOther: return fromHex(0x102D52);
        case Class::TxOther: return fromHex(0x3E3619);
        case Class::Default: break;
    }
    return fromHex(0x10254A);
}

int backgroundOpacity(Class c, uint16_t lineColor) { return textColor565(c, lineColor) == 0xF800 ? 60 : 40; }

std::vector<Message> group(const std::vector<Line> &lines, int newestSeq) {
    std::vector<Message> out;
    for (size_t i = 0; i < lines.size(); i++) {
        const Line &l = lines[i];
        // The channel wraps a line at the LVGL screen's width and starts each
        // line after the first with two spaces; they are put back together
        // with the space the break took. A word too long for a line was broken
        // inside itself, and gains a space where it was.
        const bool runsOn = l.text.size() > 2 && l.text[0] == ' ' && l.text[1] == ' ' && l.text[2] != ' ';
        if (runsOn && !out.empty() && out.back().color == l.color && out.back().viaMqtt == l.viaMqtt) {
            out.back().text += ' ';
            out.back().text.append(l.text, 2, std::string::npos);
            continue;
        }
        out.push_back(Message{newestSeq - static_cast<int>(i), l.text, l.color, l.viaMqtt});
    }
    return out;
}

}  // namespace liveline
