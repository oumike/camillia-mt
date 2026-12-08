// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's line of sight, on the core thread (core_thread.h): the
// firmware's terrain profile (src/los.h) asked, for the Line of Sight window,
// as the Nodes screen's LOS asks it (src/ui/16_node_locate.inc).
#include <Arduino.h>
#include <HTTPClient.h>

#include <string.h>
#include <strings.h>

#include <optional>
#include <string>
#include <utility>

#include "config_io.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "los.h"
#include "node_db.h"

namespace {

using corehost::LosProfile;
using corehost::LosUpdate;
using State = LosUpdate::State;

// The LVGL screen's kLosAntennaSelfM and kLosAntennaPeerM.
constexpr float kAntennaM = 2.0f;

// What a fetch is for, and the request it answers; token 0: none now.
struct Path {
    uint32_t    token = 0;
    uint32_t    nodeId = 0;
    int32_t     selfLatI = 0, selfLonI = 0;
    int32_t     peerLatI = 0, peerLonI = 0;
    double      freqMhz = 0;
    std::string server;
};

// The fetch running, and the one to start when it has ended: there is one
// profile in los.cpp, and its thread owns it until it ends.
std::optional<Path> s_running;
std::optional<Path> s_next;
bool                s_endSeen = false;

template <size_t N>
std::string fixedString(const char (&s)[N]) {
    return std::string(s, strnlen(s, N));
}

bool samePath(const Path &a, const Path &b) {
    return a.nodeId == b.nodeId && a.selfLatI == b.selfLatI && a.selfLonI == b.selfLonI &&
           a.peerLatI == b.peerLatI && a.peerLonI == b.peerLonI && a.freqMhz == b.freqMhz && a.server == b.server;
}

// What the fetch can use: http://, as the Linux HTTP client reads it, and a
// host after it. The LVGL Config takes no other; the web config and an
// imported file take anything.
bool usableServer(const std::string &server) {
    return server.size() > 7 && strncasecmp(server.c_str(), "http://", 7) == 0 && !strchr("/:?#", server[7]);
}

void send(uint32_t token, uint32_t nodeId, State state, int code = 0, std::optional<LosProfile> profile = {}) {
    LosUpdate ev;
    ev.token = token;
    ev.nodeId = nodeId;
    ev.state = state;
    ev.code = code;
    ev.profile = std::move(profile);
    ev.imperial = s_cfg.displayUnits != 0;
    corehost::push(std::move(ev));
}

LosProfile fromAnalysis(const LosAnalysis &a) {
    LosProfile p;
    p.verdict = a.verdict == LOS_BLOCKED    ? LosProfile::Verdict::Blocked
                : a.verdict == LOS_MARGINAL ? LosProfile::Verdict::Marginal
                                            : LosProfile::Verdict::Clear;
    p.distanceM = a.distanceKm * 1000.0;
    p.bearingDeg = a.bearingDeg;
    p.compass = a.compass ? a.compass : "";
    p.minClearM = a.minClearM;
    p.worstAlongM = a.worstD1M;
    p.worstIndex = a.worstIdx;
    p.fresnelM = a.worstF1M;
    p.freqMhz = a.freqMhz;
    p.antennaSelfM = a.antSelfM;
    p.antennaPeerM = a.antPeerM;
    p.selfM = a.h0M;
    p.peerM = a.hNM;
    p.terrainM.assign(a.terrainM, a.terrainM + kLosSamples);
    return p;
}

// Why a fetch did not end with a profile. los.cpp's own codes share the HTTP
// client's numbers (HTTPClient.h). Its -1, Wi-Fi gone as the fetch starts, is
// taken as the client's, nothing answering: losRequest() has just found Wi-Fi
// up. Its -2, an address begin() refuses, cannot get past usableServer().
State failure(LosState st, int &code) {
    switch (st) {
    case LOS_ERR_NO_SERVER: return State::NoServer;
    case LOS_ERR_NO_WIFI: return State::NoNetwork;
    case LOS_ERR_BADREPLY: return State::BadReply;
    case LOS_ERR_DATA: return State::TooSparse;
    default: break;
    }
    const int http = losHttpCode();
    if (http > 0) {
        code = http;
        return State::ServerError;
    }
    switch (http) {
    case HTTPC_ERROR_READ_TIMEOUT: return State::TimedOut;
    case HTTPC_ERROR_NO_HTTP_SERVER: return State::BadReply;
    case -3:   // no memory for the address
    case -4:   // no thread for the fetch
        code = http;
        return State::Failed;
    default: return State::Unreachable;   // refused, not found, cut off
    }
}

// The fetch that has ended, to whoever asked for it last.
void sendOutcome(const Path &p) {
    const LosState st = losState();
    if (st == LOS_OK) {
        LosAnalysis a;
        // It declines a path under a metre long.
        if (losAnalyze(kAntennaM, kAntennaM, a))
            send(p.token, p.nodeId, State::Done, 0, fromAnalysis(a));
        else
            send(p.token, p.nodeId, State::SamePlace);
        return;
    }
    int code = 0;
    const State state = failure(st, code);
    send(p.token, p.nodeId, state, code);
}

void startNext() {
    const Path &p = *s_next;
    losReset();
    if (losRequest(p.server.c_str(), p.selfLatI / 1e7, p.selfLonI / 1e7, p.peerLatI / 1e7, p.peerLonI / 1e7,
                   p.freqMhz)) {
        s_running = std::move(s_next);
        s_next.reset();
        s_endSeen = false;
        return;
    }
    // The last fetch's thread, still on its way out after saying it ended:
    // tried again on the next pass.
    if (losState() == LOS_IDLE || losState() == LOS_FETCHING) return;
    int code = 0;
    const State state = failure(losState(), code);
    send(p.token, p.nodeId, state, code);
    s_next.reset();
}

}  // namespace

void losstore::request(uint32_t nodeId, uint32_t token) {
    Path path;
    path.token = token;
    path.nodeId = nodeId;
    State problem = State::Fetching;
    const NodeEntry *node = Nodes.find(nodeId);
    if (!node) {
        problem = State::NoNode;
    } else if (!node->hasPosition || (node->latI == 0 && node->lonI == 0)) {
        problem = State::NoPeerPosition;
    } else if (!nodestore::selfPosition(path.selfLatI, path.selfLonI)) {
        problem = State::NoPosition;
    } else {
        path.peerLatI = node->latI;
        path.peerLonI = node->lonI;
        path.freqMhz = (double)s_cfg.loraFreq;
        path.server = fixedString(s_cfg.losElevServer);
        if (path.selfLatI == path.peerLatI && path.selfLonI == path.peerLonI) problem = State::SamePlace;
        else if (path.server.empty()) problem = State::NoServer;
        else if (!usableServer(path.server)) problem = State::BadServer;
    }
    // The same fetch as the one running: what it brings answers this.
    if (problem == State::Fetching && s_running && samePath(*s_running, path)) {
        s_running->token = token;
        s_next.reset();
        send(token, nodeId, State::Fetching);
        return;
    }
    // Nothing asked for before this is answered now.
    if (s_running) s_running->token = 0;
    s_next.reset();
    if (problem != State::Fetching) {
        send(token, nodeId, problem);
        return;
    }
    s_next = std::move(path);
    send(token, nodeId, State::Fetching);
    if (!s_running) startNext();
}

void losstore::cancel(uint32_t token) {
    if (!token) return;
    if (s_next && s_next->token == token) s_next.reset();
    if (s_running && s_running->token == token) s_running->token = 0;
}

void losstore::service() {
    if (s_running) {
        if (losState() == LOS_FETCHING) return;
        // Taken a pass of the core's loop later, as weather_store.cpp takes a
        // reading: the fetch's thread stores the profile and then its state
        // with no barrier between them.
        if (!s_endSeen) {
            s_endSeen = true;
            return;
        }
        s_endSeen = false;
        const Path done = std::move(*s_running);
        s_running.reset();
        if (done.token) sendOutcome(done);
    }
    if (s_next) startNext();
}
