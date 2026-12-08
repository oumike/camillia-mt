// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's MECP messages and beacon, on the core thread (core_thread.h):
// the LVGL Tools screen's MECP composer and distress beacon
// (src/ui/18_live_tools_mecp.inc), less its form, which MecpDialog is.
#include <Arduino.h>

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <string>
#include <utility>

#include "channel_mgr.h"
#include "config.h"
#include "config_io.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "hal/display.h"
#include "i18n.h"
#include "live_util.h"
#include "mecp.h"
#include "mesh_radio.h"

namespace {

using corehost::MecpBeacon;
using corehost::MecpResult;
using Outcome = MecpResult::Outcome;

static_assert(mecp::SEV_ROUTINE == 3, "core_host.h's MecpMessage::severity");

constexpr uint16_t kDrillSends = 3;   // kMecpDrillSends

// The form's last choices, kept as the LVGL screen keeps them
// (s_mecpAttachPos, s_mecpLastChan).
bool s_attach = true;
int  s_lastChannel = 0;

// The beacon: the LVGL screen's s_mecpBeacon*.
bool     s_on = false;
bool     s_drill = false;
int      s_channel = 0;
uint32_t s_startMs = 0;
uint32_t s_lastMs = 0;
uint16_t s_sends = 0;
uint16_t s_sent = 0;   // the screen counts a refused send as sent
bool     s_lastFailed = false;

bool validChannel(int channel) {
    return channel >= 0 && channel < MESH_CHANNELS;
}

std::string text(const char *s) {
    return s ? s : "";
}

// mecpAttachPosTime(): the GPS fix, else the fixed position, at full precision,
// as mecpSelfPosition() takes it, and the local time (MECP 1.4.0).
void attachPosTime(mecp::Draft &d) {
    int32_t latI = 0, lonI = 0;
    d.hasGps = nodestore::selfPosition(latI, lonI);
    if (d.hasGps) {
        d.lat = (double)latI / 1e7;
        d.lon = (double)lonI / 1e7;
    }
    const time_t now = time(nullptr);
    d.hasTime = now >= kClockSetEpoch;
    if (d.hasTime) {
        struct tm lt;
        localtime_r(&now, &lt);
        d.hour = (uint8_t)lt.tm_hour;
        d.minute = (uint8_t)lt.tm_min;
    }
}

// mecpDraftAddCode().
void addCode(mecp::Draft &d, const char *code) {
    if (!code || d.codeCount >= mecp::kMaxDraftCodes) return;
    for (int i = 0; i < d.codeCount; i++)
        if (strncmp(d.codes[i], code, 3) == 0) return;
    snprintf(d.codes[d.codeCount++], sizeof(d.codes[0]), "%s", code);
}

// mecpSendOnChannel(), saying why one did not go.
Outcome sendOnChannel(int channel, const mecp::Draft &d, const char *note) {
    char wire[mecp::kMaxWireBytes + 1];
    if (!mecp::encode(d, note ? note : "", i18nGetLang(), wire, sizeof(wire))) return Outcome::Invalid;
    if (s_myNodeId == 0 || !validChannel(channel)) return Outcome::Failed;
    if (Channels.sendText(s_myNodeId, wire, s_cfg.okToMqtt, channel, 0)) return Outcome::Sent;
    Channels.addMessage(channel, "", TR("! TX failed"), TFT_RED, 0);
    printf("[mecp] not sent on channel %d: the radio refused it\n", channel);
    return Outcome::Failed;
}

// serviceMecpBeacon()'s schedule: how long after one send the next goes, by
// how long the beacon has been on.
uint32_t intervalMs(uint32_t upMs) {
    return upMs < 6UL * 3600000UL ? 5UL * 60000UL : upMs < 24UL * 3600000UL ? 15UL * 60000UL : 30UL * 60000UL;
}

// When the service sends next: the first time the gap since the last reaches
// the interval for that time, which may be a later, longer one's.
uint32_t nextDueMs() {
    uint32_t gap = intervalMs(s_lastMs - s_startMs);
    for (int i = 0; i < 2; i++) {
        const uint32_t later = intervalMs(s_lastMs + gap - s_startMs);
        if (later == gap) break;
        gap = later;
    }
    return s_lastMs + gap;
}

MecpBeacon state(bool endFailed = false) {
    MecpBeacon b;
    b.on = s_on;
    b.drill = s_drill;
    b.channel = s_channel;
    b.sends = s_sends;
    b.sent = s_sent;
    b.lastFailed = s_lastFailed;
    b.endFailed = endFailed;
    if (s_on && clockIsSet()) {
        const uint32_t waitMs = nextDueMs() - millis();
        // A send that is overdue waits on nothing but the next pass.
        const time_t at = time(nullptr) + (waitMs < 0x80000000UL ? (time_t)(waitMs / 1000) : 0);
        struct tm lt;
        localtime_r(&at, &lt);
        char buf[LIVE_CLOCK_BUF];
        liveFormatClock(lt, buf, sizeof(buf));
        b.nextClock = buf;
    }
    return b;
}

// mecpBeaconSendOnce().
void sendOnce() {
    mecp::Draft d = {};
    d.severity = s_drill ? mecp::SEV_ROUTINE : mecp::SEV_MAYDAY;
    if (s_drill) addCode(d, "D01");
    addCode(d, "B01");
    attachPosTime(d);
    s_lastFailed = sendOnChannel(s_channel, d, "") != Outcome::Sent;
    s_sends++;
    if (!s_lastFailed) s_sent++;
    s_lastMs = millis();
}

}  // namespace

// openMecpForm()'s lists, in the language the core runs in.
void mecpstore::open() {
    const uint8_t lang = i18nGetLang();
    corehost::MecpForm f;
    for (int s = 0; s < mecp::kSeverityCount; s++) f.severities.push_back(text(mecp::severityName((uint8_t)s, lang)));
    for (int c = 0; c < mecp::categoryCount(); c++) {
        corehost::MecpCategory cat;
        cat.letter = mecp::categoryLetter(c);
        cat.name = text(mecp::categoryName(c, lang));
        const int n = mecp::categoryCodeCount(c);
        for (int i = 0; i < n; i++) {
            char code[4];
            if (mecp::categoryCode(c, i, code)) cat.codes.push_back({code, text(mecp::codeLabel(code, lang))});
        }
        f.categories.push_back(std::move(cat));
    }
    f.attach = s_attach;
    f.channel = s_lastChannel;
    int32_t latI = 0, lonI = 0;
    f.hasPosition = nodestore::selfPosition(latI, lonI);
    f.hasTime = clockIsSet();
    f.beacon = state();
    corehost::push(std::move(f));
}

// mecpFormSubmit() and mecpFormSendCommit(), the form's checks and its
// confirmation done by the window.
void mecpstore::send(const corehost::MecpMessage &msg) {
    MecpResult res;
    res.channel = msg.channel;
    s_attach = msg.attach;
    if (validChannel(msg.channel)) s_lastChannel = msg.channel;
    mecp::Draft d = {};
    // encode() refuses a severity out of range.
    d.severity = msg.severity >= 0 && msg.severity < mecp::kSeverityCount ? (uint8_t)msg.severity : 0xFF;
    for (const std::string &code : msg.codes) addCode(d, code.c_str());
    d.pax = msg.pax;
    if (msg.attach) attachPosTime(d);
    if (!Radio.isReady()) {
        res.outcome = Outcome::NoRadio;
        printf("[mecp] not sent on channel %d: the radio is not running\n", msg.channel);
    } else {
        res.outcome = sendOnChannel(msg.channel, d, msg.note.c_str());
        if (res.outcome == Outcome::Invalid) printf("[mecp] could not build the message\n");
    }
    corehost::push(std::move(res));
}

// mecpBeaconStart(), refused while the radio is not running: every send would
// fail until Camillia restarted.
void mecpstore::start(bool drill, int channel) {
    if (s_on) {
        corehost::push(state());
        return;
    }
    if (!Radio.isReady()) {
        MecpResult res;
        res.outcome = Outcome::NoRadio;
        res.beacon = true;
        res.channel = channel;
        printf("[mecp] beacon not started: the radio is not running\n");
        corehost::push(std::move(res));
        return;
    }
    if (!validChannel(channel)) channel = 0;
    s_lastChannel = channel;
    s_on = true;
    s_drill = drill;
    s_channel = channel;
    s_startMs = millis();
    s_sends = 0;
    s_sent = 0;
    printf("[mecp] %s started on channel %d\n", drill ? "beacon drill" : "beacon", channel);
    sendOnce();
    corehost::push(state());
}

// mecpBeaconStop().
void mecpstore::stop() {
    if (!s_on) {
        corehost::push(state());
        return;
    }
    s_on = false;
    mecp::Draft d = {};
    d.severity = mecp::SEV_ROUTINE;
    if (s_drill) addCode(d, "D03");
    addCode(d, "B03");
    const bool sent = sendOnChannel(s_channel, d, "") == Outcome::Sent;
    printf("[mecp] %s stopped after %u\n", s_drill ? "beacon drill" : "beacon", (unsigned)s_sends);
    corehost::push(state(!sent));
}

// serviceMecpBeacon().
void mecpstore::service(uint32_t nowMs) {
    if (!s_on) return;
    if (nowMs - s_lastMs < intervalMs(nowMs - s_startMs)) return;
    if (s_drill && s_sends >= kDrillSends) {
        stop();
        return;
    }
    sendOnce();
    corehost::push(state());
}
