// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's mesh beacons, on the core thread (core_thread.h): those heard
// from other meshes, which the core keeps (src/core/beacon_offers.h), and what
// this node's own is doing (src/core/beacon_broadcast.h), for the Beacons
// window. The LVGL Beacons screen's (src/ui/20_beacons_mqtt.inc).
#include <Arduino.h>

#include <string.h>
#include <time.h>

#include <string>
#include <utility>

#include "config_io.h"
#include "core/beacon_broadcast.h"
#include "core/beacon_offers.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "licensed_mode.h"
#include "live_util.h"
#include "mesh_channel_plan.h"
#include "relay_policy.h"

namespace {

using corehost::BeaconsChanged;
using corehost::HeardBeacon;
using corehost::OwnBeacon;

// Beacons come minutes to hours apart; the once a second is for this node's
// own, whose state moves with the radio and the airtime.
constexpr uint32_t kServiceIntervalMs = 1000;
// How far the next beacon's time may seem to move before it is news: the core
// checks once a second (serviceMeshBeacon()).
constexpr int32_t kDueSlackMs = 2000;

bool           s_sent = false;
BeaconsChanged s_last;   // as last sent
uint32_t       s_lastServiceMs = 0;

template <size_t N>
std::string fixedString(const char (&s)[N]) {
    return std::string(s, strnlen(s, N));
}

HeardBeacon heard(const BeaconOffer &o) {
    HeardBeacon b;
    b.sender = corehost::nodeName(o.sender);
    b.message = fixedString(o.message);
    b.hasChannel = o.hasChannel;
    b.channel = fixedString(o.channelName);
    b.channelKey = o.channelHasPsk;
    b.aead = o.channelUsesAead;
    if (o.preset >= 0 && o.preset < PRESET_COUNT) b.preset = kPresets[o.preset].channelName;
    b.region = fixedString(o.region);
    b.hasSlot = o.hasSlot;
    b.slot = o.slot;
    b.snr = o.snr;
    b.rssi = o.rssi;
    b.hops = o.hasHops ? o.hops : -1;
    b.count = o.hits;
    b.heardMs = o.rxMs;
    if (o.hits > 1) b.gapMs = (o.rxMs - o.firstMs) / (uint32_t)(o.hits - 1);
    return b;
}

// As chat_store.cpp's clockFor() writes a time.
std::string clockText(uint32_t epoch) {
    if (epoch < 1700000000u) return {};
    const time_t t = (time_t)epoch;
    struct tm tmv;
    localtime_r(&t, &tmv);
    char buf[LIVE_CLOCK_BUF];
    liveFormatClock(tmv, buf, sizeof(buf));
    return buf;
}

OwnBeacon own() {
    OwnBeacon b;
    const uint8_t target =
        s_cfg.meshBeaconTargetPreset < PRESET_COUNT ? s_cfg.meshBeaconTargetPreset : (uint8_t)PRESET_LONG_FAST;
    b.target = kPresets[target].channelName;
    b.region = fixedString(s_cfg.region);
    const MeshBeaconStatus st = meshBeaconStatus();
    b.lastEpoch = st.lastEpoch;
    b.lastClock = clockText(st.lastEpoch);
    using State = OwnBeacon::State;
    switch (st.state) {
    case MeshBeaconStatus::WAITING:
        b.state = State::Waiting;
        b.nextInMs = st.nextInMs;
        break;
    case MeshBeaconStatus::HELD_SCAN: b.state = State::HeldScan; break;
    case MeshBeaconStatus::HELD_AIRTIME:
        b.state = State::HeldAirtime;
        b.nextInMs = st.nextInMs;
        break;
    case MeshBeaconStatus::HELD_PRESET: b.state = State::HeldPreset; break;
    default:
        // Which of meshBeaconGateOpen()'s gates is shut. What is left of them
        // is the radio's.
        if (!s_cfg.meshBeaconBroadcast) b.state = State::Off;
        else if (lic::active()) b.state = State::Licensed;
        else if (s_cfg.deviceRole == relay::ROLE_CLIENT_HIDDEN) b.state = State::Hidden;
        else b.state = State::NoRadio;
        break;
    }
    return b;
}

BeaconsChanged snapshot(uint32_t nowMs) {
    BeaconsChanged ev;
    ev.listening = s_cfg.meshBeaconListen;
    for (int i = 0; i < s_beaconOfferCount && i < kBeaconOfferMax; i++) ev.heard.push_back(heard(s_beaconOffers[i]));
    ev.own = own();
    ev.nowMs = nowMs;
    return ev;
}

// The next try's time, which nextInMs counts down to: the same to within
// kDueSlackMs. A due one (0) is sent within the core's next check.
bool sameDue(const BeaconsChanged &a, const BeaconsChanged &b) {
    if ((a.own.nextInMs == 0) != (b.own.nextInMs == 0)) return false;
    if (a.own.nextInMs == 0) return true;
    const int32_t moved = (int32_t)((a.nowMs + a.own.nextInMs) - (b.nowMs + b.own.nextInMs));
    return moved >= -kDueSlackMs && moved <= kDueSlackMs;
}

bool same(const BeaconsChanged &a, const BeaconsChanged &b) {
    OwnBeacon x = a.own, y = b.own;
    x.nextInMs = y.nextInMs = 0;
    return a.listening == b.listening && a.heard == b.heard && x == y && sameDue(a, b);
}

void send(BeaconsChanged ev) {
    s_last = ev;
    s_sent = true;
    s_lastServiceMs = ev.nowMs;
    corehost::push(std::move(ev));
}

}  // namespace

void beaconstore::service(uint32_t nowMs) {
    // Listen turned off, by whatever: what it heard goes, as the LVGL setting
    // drops it, so the list is not taken for a live one.
    if (!s_cfg.meshBeaconListen && s_beaconOfferCount > 0) {
        clear();
        return;
    }
    if (s_sent && nowMs - s_lastServiceMs < kServiceIntervalMs) return;
    s_lastServiceMs = nowMs;
    BeaconsChanged ev = snapshot(nowMs);
    if (s_sent && same(ev, s_last)) return;
    send(std::move(ev));
}

void beaconstore::clear() {
    s_beaconOfferCount = 0;
    send(snapshot(millis()));
}
