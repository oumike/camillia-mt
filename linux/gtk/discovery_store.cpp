// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's Discovery, on the core thread (core_thread.h): who the radio
// has heard, by how far away, and who it has only heard about; the sweep that
// asks the mesh to answer, the preset scan that asks another preset's, and
// their files, as the LVGL Discovery screen runs them
// (src/ui/20_beacons_mqtt.inc).
#include <Arduino.h>

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "channel_mgr.h"
#include "config.h"
#include "config_io.h"
#include "core/config_store.h"
#include "core/core_state.h"
#include "core/temp_tune.h"
#include "core_thread.h"
#include "gps.h"
#include "mesh_channel_plan.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "node_db.h"
#include "storage.h"
#include "wardrive_log.h"

namespace {

using corehost::DiscoveryNode;
using corehost::DiscoveryNote;
using corehost::DiscoveryUpdate;
using corehost::nodeName;
using Run = DiscoveryUpdate::Run;
using Gps = DiscoveryUpdate::Gps;

// The LVGL screen's (src/ui/10_cfg_channels.inc): a sweep a minute at most,
// from one's start; 15 s of quiet after one ends; none on a channel a quarter
// busy; answered from 3 hops at most. And a run's file rewritten every five
// seconds at most.
constexpr uint32_t kSweepMinGapMs = 60000;
constexpr uint32_t kSweepCooldownMs = 15000;
constexpr float    kSweepMaxChUtil = 25.0f;
constexpr uint8_t  kSweepHopLimit = 3;
constexpr uint32_t kLiveSaveMinGapMs = 5000;
// How often the window is told of a change, at most: the LVGL screen's
// refresh.
constexpr uint32_t kUpdateGapMs = 500;

bool     s_open = false;
// Clear's watermark: the groups count only what was heard since. 0: never
// cleared.
uint32_t s_clearedMs = 0;
// The run in flight, a sweep or a scan: when it started, or 0 with none; how
// long it listens; the node count it started from. When the last one started
// and ended, for the gaps between them.
uint32_t s_sweepStartedMs = 0;
uint32_t s_windowMs = 0;
int      s_sweepBaseNodes = 0;
uint32_t s_lastSweepMs = 0;
uint32_t s_sweepEndedMs = 0;
// The preset a scan has the radio on (s_presetScanActive, core_state.h), and
// what the radio goes back to.
uint8_t          s_scanPreset = 0;
TempTuneSnapshot s_snap = {};
// While from is set, the groups are a scan's: only what the radio heard on
// s_resultPreset, from then until to (0: still there). Kept after the scan,
// until a Clear or a sweep.
uint32_t s_resultFromMs = 0;
uint32_t s_resultToMs = 0;
uint8_t  s_resultPreset = 0;
// The run's file, while it is saved as it goes.
bool     s_liveSave = false;
char     s_livePath[64] = {};
uint32_t s_liveSig = 0;
uint32_t s_liveMs = 0;
// The host's folder for the files, found once.
std::string s_saveDir;
// What the window was told last, and when it was looked at.
DiscoveryUpdate s_told;
bool            s_haveTold = false;
uint32_t        s_lookedMs = 0;

// 0 is every timestamp's "none".
uint32_t nonZero(uint32_t ms) {
    return ms ? ms : 1;
}

bool scanView() {
    return s_resultFromMs != 0;
}

// discoveryHeardFrom(): a node the radio has had a packet from since the last
// Clear; showing a scan, on the scanned preset while the radio was there.
bool heardFrom(const NodeEntry &e) {
    if (e.nodeId == 0 || e.lastHeardMs == 0) return false;
    if (scanView()) {
        if (e.lastHeardViaMqtt) return false;
        if ((int32_t)(e.lastHeardMs - s_resultFromMs) < 0) return false;
        return s_resultToMs == 0 || (int32_t)(e.lastHeardMs - s_resultToMs) <= 0;
    }
    // With the bridge on, a node last heard from the broker has its own group.
    if (e.lastHeardViaMqtt && s_cfg.mqttEnabled) return false;
    return s_clearedMs == 0 || (int32_t)(e.lastHeardMs - s_clearedMs) >= 0;
}

// discoveryViaMqtt(): last heard from the broker, since the last Clear.
bool viaMqtt(const NodeEntry &e) {
    if (!s_cfg.mqttEnabled || scanView()) return false;
    if (e.nodeId == 0 || e.lastHeardMs == 0 || !e.lastHeardViaMqtt) return false;
    return s_clearedMs == 0 || (int32_t)(e.lastHeardMs - s_clearedMs) >= 0;
}

// discoveryReportUsable(): a neighbor report the groups are made from, by the
// same rules, asked of when and how it came.
bool reportUsable(const NeighborReport &r) {
    if (r.nodeId == 0) return false;
    if (scanView()) {
        if (r.viaMqtt) return false;
        if ((int32_t)(r.updatedMs - s_resultFromMs) < 0) return false;
        return s_resultToMs == 0 || (int32_t)(r.updatedMs - s_resultToMs) <= 0;
    }
    // Clear drops the reports; a sweep after a scan leaves them, and passes
    // over the scan's.
    if (r.viaMqtt && s_cfg.mqttEnabled) return false;
    return s_clearedMs == 0 || (int32_t)(r.updatedMs - s_clearedMs) >= 0;
}

int usableReports() {
    int n = 0;
    for (int r = 0; r < MAX_NEIGHBOR_REPORTS; r++) {
        const NeighborReport *rep = Nodes.neighborReportAt(r);
        if (rep && reportUsable(*rep)) n++;
    }
    return n;
}

// A node the groups may list: not an empty slot, and not this one.
bool listable(const NodeEntry *e) {
    return e && e->nodeId != 0 && e->nodeId != s_myNodeId;
}

bool isDirect(const NodeEntry &e) {
    return heardFrom(e) && e.hasHops && e.hops == 0;
}

// Heard from, in every group: a scan's finds.
int heardCount() {
    int n = 0;
    const int total = Nodes.count();
    for (int i = 0; i < total; i++) {
        const NodeEntry *e = Nodes.at(i);
        if (listable(e) && heardFrom(*e)) n++;
    }
    return n;
}

// discoveryCurrentPreset(): the preset this node is on, or -1 on its own modem
// settings.
int currentPreset() {
    if (!s_cfg.loraUsePreset) return -1;
    return s_cfg.modemPreset < PRESET_COUNT ? (int)s_cfg.modemPreset : -1;
}

const char *presetLabel(uint8_t preset) {
    return preset < PRESET_COUNT ? kPresets[preset].name : "?";
}

// What a scan can retune to: what this radio and region allow, as the
// settings offer, but the preset it is on.
bool scannable(uint8_t preset) {
    return preset < PRESET_COUNT && (int)preset != currentPreset() && presetUsableOnThisRadio(preset) &&
           presetAllowedInRegion(s_cfg.region, preset);
}

// Where the radio is when a scan ends.
std::string homeText() {
    const int p = currentPreset();
    return p < 0 ? std::string("its own settings") : std::string(kPresets[p].name);
}

std::string countText(long n, const char *one) {
    return std::to_string(n) + " " + one + (n == 1 ? "" : "s");
}

std::string secondsText(uint32_t ms) {
    return countText((long)((ms + 999) / 1000), "second");
}

// A run's length, which the window picks from whole seconds, minutes and
// hours.
std::string durationText(uint32_t ms) {
    if (ms < 60000) return countText((long)(ms / 1000), "second");
    if (ms % 3600000 == 0) return countText((long)(ms / 3600000), "hour");
    return countText((long)(ms / 60000), "minute");
}

void note(const std::string &text, bool error = false) {
    DiscoveryNote n;
    n.text = text;
    n.error = error;
    corehost::push(std::move(n));
}

const std::string &saveDir() {
    if (s_saveDir.empty()) s_saveDir = storageFs().hostPath("/camillia");
    return s_saveDir;
}

DiscoveryUpdate snapshot(uint32_t nowMs) {
    DiscoveryUpdate u;
    // discoveryBuildDirect(), discoveryBuildDistance() and
    // discoveryBuildViaMqtt(): each group in the node list's order. A node
    // heard from has a hop count of 0 to 7 or none (NodeDB clamps it).
    const int total = Nodes.count();
    for (int i = 0; i < total; i++) {
        const NodeEntry *e = Nodes.at(i);
        if (!listable(e)) continue;
        if (heardFrom(*e)) {
            DiscoveryNode n;
            n.name = nodeName(*e);
            if (!e->hasHops) {
                u.unknown.push_back(std::move(n));
            } else if (e->hops == 0) {
                n.snr = e->snr;
                u.direct.push_back(std::move(n));
            } else if ((size_t)e->hops <= u.hops.size()) {
                u.hops[e->hops - 1].push_back(std::move(n));
            }
        } else if (viaMqtt(*e)) {
            DiscoveryNode n;
            n.name = nodeName(*e);
            u.viaMqtt.push_back(std::move(n));
        }
    }
    // discoveryBuildHeardAbout(): named in a report, never heard from, and
    // listed once, however many report it.
    std::vector<uint32_t> seen;
    for (int r = 0; r < MAX_NEIGHBOR_REPORTS; r++) {
        const NeighborReport *rep = Nodes.neighborReportAt(r);
        if (!rep || !reportUsable(*rep)) continue;
        u.reports++;
        for (int j = 0; j < rep->count; j++) {
            const uint32_t id = rep->ids[j];
            if (id == 0 || id == s_myNodeId) continue;
            const NodeEntry *known = Nodes.find(id);
            if (known && heardFrom(*known)) continue;
            if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
            seen.push_back(id);
            DiscoveryNode n;
            n.name = known ? nodeName(*known) : nodeName(id);
            n.snr = rep->snrQ4[j] / 4.0f;
            n.via = nodeName(rep->nodeId);
            u.heardAbout.push_back(std::move(n));
        }
    }
    u.mqtt = s_cfg.mqttEnabled;
    u.nodes = total;
    u.scanView = scanView();
    if (u.scanView) u.scanPreset = presetLabel(s_resultPreset);
    // discoveryWardriveFormat().
    if (wardriveLogIsEnabled()) {
        u.wardrive = true;
        u.gps = !gpsIsEnabled() ? Gps::Off : !gpsHasFix() ? Gps::NoFix : Gps::Fix;
        if (u.gps == Gps::Fix) u.sats = gpsSats();
        u.logFull = wardriveLogIsFull();
        u.logNodes = wardriveLogNodes();
        u.logLines = wardriveLogLines();
    }
    if (s_presetScanActive) {
        u.run = Run::Scan;
        u.runPreset = presetLabel(s_scanPreset);
    } else if (s_sweepStartedMs != 0) {
        u.run = Run::Sweep;
    }
    if (u.run != Run::None) {
        u.startedMs = s_sweepStartedMs;
        u.windowMs = s_windowMs;
        u.saving = s_liveSave;
        if (s_liveSave) u.savePath = storageFs().hostPath(s_livePath);
    }
    for (uint8_t p = 0; p < PRESET_COUNT; p++) {
        if (!scannable(p)) continue;
        u.presets.push_back({p, kPresets[p].name, kPresets[p].channelName, kPresets[p].sf, kPresets[p].bw});
    }
    const int current = currentPreset();
    if (current >= 0) u.ownPreset = kPresets[current].name;
    u.saveDir = saveDir();
    u.nowMs = nowMs;
    return u;
}

// Tells the window, while it is open, what has changed since it was last
// told; with force, tells it anyway.
void tell(bool force) {
    if (!s_open) return;
    const uint32_t now = millis();
    s_lookedMs = now;
    DiscoveryUpdate u = snapshot(now);
    if (!force && s_haveTold && u == s_told) return;
    s_told = u;
    s_haveTold = true;
    corehost::push(std::move(u));
}

// discoveryResultSig(): a hash of who has been heard, how far away and how
// well, and the reports: a run's file is rewritten when it changes.
uint32_t resultSig() {
    uint32_t sig = (uint32_t)usableReports() * 7919u + s_clearedMs;
    const int total = Nodes.count();
    for (int i = 0; i < total; i++) {
        const NodeEntry *e = Nodes.at(i);
        if (!e || !heardFrom(*e)) continue;
        sig += e->nodeId ^ ((uint32_t)e->hops << 24) ^ (e->hasHops ? 0x5A5A5A5Au : 0u) ^
               ((uint32_t)(int32_t)e->snr << 8);
    }
    return sig;
}

// ── The files ───────────────────────────────────────────────────────────────

enum class Wrote { Ok, NoStorage, NoName, CannotWrite };

const char *wroteText(Wrote w) {
    switch (w) {
    case Wrote::NoStorage: return "no storage";
    case Wrote::NoName: return "too many this second";
    case Wrote::CannotWrite: return "cannot write";
    default: return "";
    }
}

// Says in n, after what it already says, how a write to path went.
void sayWrote(DiscoveryNote &n, Wrote w, const char *path) {
    using File = DiscoveryNote::File;
    const auto append = [&n](const char *text) { n.text += (n.text.empty() ? "" : " ") + std::string(text); };
    switch (w) {
    case Wrote::Ok:
        n.file = File::Saved;
        n.path = storageFs().hostPath(path);
        return;
    case Wrote::CannotWrite:
        n.file = File::NotWritten;
        n.path = storageFs().hostPath(path);
        break;
    case Wrote::NoStorage: append("There is no storage to save it to."); break;
    case Wrote::NoName: append("Every file name for this second is taken."); break;
    }
    n.error = true;
}

// discoveryJsonEscape().
void jsonEscape(const char *in, char *out, size_t outLen) {
    if (!out || outLen == 0) return;
    size_t o = 0;
    for (size_t i = 0; in && in[i] && o + 2 < outLen; i++) {
        const unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\') {
            out[o++] = '\\';
            out[o++] = (char)c;
        } else if (c < 0x20) {
            out[o++] = ' ';
        } else {
            out[o++] = (char)c;
        }
    }
    out[o] = '\0';
}

// discoveryJsonNode(): one node, with extra's fields, after a comma but for
// the first.
void jsonNode(File &f, bool &first, const NodeEntry *e, uint32_t nodeId, const char *extra) {
    char shortEsc[24] = {};
    char longEsc[96] = {};
    if (e) {
        jsonEscape(e->shortName, shortEsc, sizeof(shortEsc));
        jsonEscape(e->longName, longEsc, sizeof(longEsc));
    }
    if (!first) f.print(",\n");
    first = false;
    f.printf("    {\"id\": \"!%08lX\", \"short\": \"%s\", \"long\": \"%s\"%s}", (unsigned long)nodeId, shortEsc,
             longEsc, extra ? extra : "");
}

// discoveryPickSavePath(): a /camillia/discovery-<stamp>.json that does not
// exist yet.
Wrote pickSavePath(char *path, size_t pathLen) {
    if (!storageBegin()) return Wrote::NoStorage;
    storageFs().mkdir("/camillia");

    char stamp[32];
    const time_t nowEpoch = time(nullptr);
    if (nowEpoch >= kClockSetEpoch) {
        struct tm lt;
        localtime_r(&nowEpoch, &lt);
        strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &lt);
    } else {
        snprintf(stamp, sizeof(stamp), "boot-%lus", (unsigned long)(millis() / 1000UL));
    }

    snprintf(path, pathLen, "/camillia/discovery-%s.json", stamp);
    for (int attempt = 2; attempt <= 9 && storageFs().exists(path); attempt++) {
        snprintf(path, pathLen, "/camillia/discovery-%s-%d.json", stamp, attempt);
    }
    return storageFs().exists(path) ? Wrote::NoName : Wrote::Ok;
}

// discoveryWriteJson(): the groups and every neighbor report, over what path
// held, in the LVGL screen's format. The heard-about entries are one per
// report naming them, as there.
Wrote writeJson(const char *path) {
    if (!storageBegin()) return Wrote::NoStorage;
    const time_t nowEpoch = time(nullptr);
    File f = storageFs().open(path, FILE_WRITE);
    if (!f) return Wrote::CannotWrite;

    const int total = Nodes.count();
    char extra[48];

    f.print("{\n");
    f.printf("  \"node\": \"!%08lX\",\n", (unsigned long)s_myNodeId);
    if (nowEpoch >= kClockSetEpoch) {
        char iso[32];
        struct tm lt;
        localtime_r(&nowEpoch, &lt);
        strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%S", &lt);
        f.printf("  \"generated\": \"%s\",\n", iso);
    } else {
        f.print("  \"generated\": null,\n");
    }
    f.printf("  \"uptimeMs\": %lu,\n", (unsigned long)millis());
    f.printf("  \"counts\": {\"nodes\": %d, \"reports\": %d},\n", total, usableReports());

    bool first = true;
    f.print("  \"direct\": [\n");
    for (int i = 0; i < total; i++) {
        const NodeEntry *e = Nodes.at(i);
        if (!listable(e) || !isDirect(*e)) continue;
        snprintf(extra, sizeof(extra), ", \"snr\": %.2f", (double)e->snr);
        jsonNode(f, first, e, e->nodeId, extra);
    }
    f.print("\n  ],\n");

    first = true;
    f.print("  \"hops\": [\n");
    for (int hop = 1; hop <= 7; hop++) {
        for (int i = 0; i < total; i++) {
            const NodeEntry *e = Nodes.at(i);
            if (!listable(e) || !heardFrom(*e) || !e->hasHops || e->hops != hop) continue;
            snprintf(extra, sizeof(extra), ", \"hops\": %d, \"snr\": %.2f", hop, (double)e->snr);
            jsonNode(f, first, e, e->nodeId, extra);
        }
    }
    f.print("\n  ],\n");

    first = true;
    f.print("  \"distanceUnknown\": [\n");
    for (int i = 0; i < total; i++) {
        const NodeEntry *e = Nodes.at(i);
        if (!listable(e) || !heardFrom(*e) || e->hasHops) continue;
        snprintf(extra, sizeof(extra), ", \"snr\": %.2f", (double)e->snr);
        jsonNode(f, first, e, e->nodeId, extra);
    }
    f.print("\n  ],\n");

    first = true;
    f.print("  \"heardAbout\": [\n");
    for (int r = 0; r < MAX_NEIGHBOR_REPORTS; r++) {
        const NeighborReport *rep = Nodes.neighborReportAt(r);
        if (!rep || !reportUsable(*rep)) continue;
        for (int j = 0; j < rep->count; j++) {
            const uint32_t id = rep->ids[j];
            if (id == 0 || id == s_myNodeId) continue;
            const NodeEntry *known = Nodes.find(id);
            if (known && heardFrom(*known)) continue;
            snprintf(extra, sizeof(extra), ", \"via\": \"!%08lX\", \"snr\": %.2f", (unsigned long)rep->nodeId,
                     (double)(rep->snrQ4[j] / 4.0f));
            jsonNode(f, first, known, id, extra);
        }
    }
    f.print("\n  ],\n");

    // The raw reports, all of them, so the graph can be rebuilt from the file.
    first = true;
    f.print("  \"reports\": [\n");
    for (int r = 0; r < MAX_NEIGHBOR_REPORTS; r++) {
        const NeighborReport *rep = Nodes.neighborReportAt(r);
        if (!rep) continue;
        if (!first) f.print(",\n");
        first = false;
        f.printf("    {\"id\": \"!%08lX\", \"intervalS\": %lu, \"ageMs\": %lu, \"viaMqtt\": %s, \"neighbors\": [",
                 (unsigned long)rep->nodeId, (unsigned long)rep->intervalS,
                 (unsigned long)(millis() - rep->updatedMs), rep->viaMqtt ? "true" : "false");
        for (int j = 0; j < rep->count; j++) {
            f.printf("%s{\"id\": \"!%08lX\", \"snr\": %.2f}", j == 0 ? "" : ", ", (unsigned long)rep->ids[j],
                     (double)(rep->snrQ4[j] / 4.0f));
        }
        f.print("]}");
    }
    f.print("\n  ]\n}\n");

    const size_t bytes = (size_t)f.position();
    f.close();
    printf("[discovery] saved %s (%u bytes)\n", storageFs().hostPath(path).c_str(), (unsigned)bytes);
    return Wrote::Ok;
}

// discoveryLiveSaveBegin(): the run goes ahead either way, saying when it is
// not being saved.
void beginSave() {
    s_liveSave = false;
    Wrote w = pickSavePath(s_livePath, sizeof(s_livePath));
    if (w == Wrote::Ok) w = writeJson(s_livePath);
    if (w != Wrote::Ok) {
        printf("[discovery] save while discovering unavailable: %s\n", wroteText(w));
        DiscoveryNote n;
        n.text = "Discovering, but not saving.";
        sayWrote(n, w, s_livePath);
        corehost::push(std::move(n));
        return;
    }
    s_liveSave = true;
    s_liveSig = resultSig();
    s_liveMs = millis();
    printf("[discovery] saving as it runs to %s\n", storageFs().hostPath(s_livePath).c_str());
}

// discoveryLiveSaveService(), while the run goes on: rewritten when the
// picture has changed, every few seconds at most. A failed write is tried
// again: a busy disk should not end the saving.
void serviceSave(uint32_t nowMs) {
    if (nowMs - s_liveMs < kLiveSaveMinGapMs) return;
    const uint32_t sig = resultSig();
    if (sig == s_liveSig) return;
    s_liveSig = sig;
    s_liveMs = nowMs;
    const Wrote w = writeJson(s_livePath);
    if (w != Wrote::Ok) printf("[discovery] live save failed: %s\n", wroteText(w));
}

// The run's file's last write, however the run ended, said in its end's note.
void finishSave(DiscoveryNote &n) {
    if (!s_liveSave) return;
    s_liveSave = false;
    sayWrote(n, writeJson(s_livePath), s_livePath);
}

// ── Runs ────────────────────────────────────────────────────────────────────

// discoveryClearPresetScanView().
void clearScanView() {
    s_resultFromMs = 0;
    s_resultToMs = 0;
    s_resultPreset = 0;
}

// discoveryClear(): the neighbor reports dropped, which only Discovery reads,
// and the rest counted from now, the node list untouched. A scan clears as it
// starts, keeping its own view. Returns the reports dropped.
int clearGroups(bool keepScanView) {
    const int dropped = Nodes.clearNeighbors();
    if (!keepScanView) clearScanView();
    s_clearedMs = nonZero(millis());
    return dropped;
}

// discoverySweepAllowed(): every rule a sweep, or a scan's, keeps to the mesh.
// Says why not.
bool allowed(std::string &why) {
    if (s_presetScanActive) {
        why = "A preset scan is already running.";
        return false;
    }
    if (s_sweepStartedMs != 0) {
        why = "A sweep is already running.";
        return false;
    }
    if (!Radio.isReady() || s_myNodeId == 0) {
        why = "The radio is not ready.";
        return false;
    }
    // A minute from the last one's start, and a quiet gap from its end:
    // whichever is the longer wait.
    const uint32_t now = millis();
    uint32_t waitMs = 0;
    if (s_lastSweepMs != 0 && now - s_lastSweepMs < kSweepMinGapMs) waitMs = kSweepMinGapMs - (now - s_lastSweepMs);
    if (s_sweepEndedMs != 0 && now - s_sweepEndedMs < kSweepCooldownMs) {
        waitMs = std::max(waitMs, kSweepCooldownMs - (now - s_sweepEndedMs));
    }
    if (waitMs > 0) {
        why = "Too soon after the last sweep: try again in " + secondsText(waitMs) + ".";
        return false;
    }
    // Measured on this node's own preset, whichever one a sweep goes out on.
    const float chUtil = Radio.channelUtilPercent();
    if (chUtil >= kSweepMaxChUtil) {
        char text[80];
        snprintf(text, sizeof(text), "The channel is busy (%.0f%% in use): not sweeping.", (double)chUtil);
        why = text;
        return false;
    }
    // Every NodeInfo broadcast shares one window, the periodic announce's too.
    const uint32_t cooldownMs = Channels.nodeInfoBroadcastCooldownMs();
    if (cooldownMs > 0) {
        why = "This node's NodeInfo went out moments ago: try again in " + secondsText(cooldownMs) + ".";
        return false;
    }
    return true;
}

bool sendSweep() {
    return Channels.sendDiscoverySweep(s_myNodeId, s_cfg.nodeLong, s_cfg.nodeShort, kSweepHopLimit);
}

// The run's clock, once its sweep has gone: started after the send, never
// before, so its window cannot start in the future.
void startRun(uint32_t windowMs) {
    const uint32_t now = nonZero(millis());
    s_sweepStartedMs = now;
    s_lastSweepMs = now;
    s_sweepBaseNodes = Nodes.count();
    s_windowMs = windowMs;
}

// tempTuneLeave(), keeping a name channel 0 was given while the radio was
// away: the web config's save writes it before the scan can end, and the
// restore would put the old one back over it.
void leaveScanPreset() {
    ChannelKey &ck = CHANNEL_KEYS[0];
    const char *parked = kPresets[s_scanPreset].channelName;
    if (!s_snap.renamed || !ck.name || !strncmp(ck.name, parked, sizeof(ck.name_buf))) {
        tempTuneLeave(s_snap);
        return;
    }
    char kept[sizeof(ck.name_buf)];
    strncpy(kept, ck.name, sizeof(kept) - 1);
    kept[sizeof(kept) - 1] = '\0';
    tempTuneLeave(s_snap);
    memcpy(ck.name_buf, kept, sizeof(kept));
    ck.name = ck.name_buf;
    recomputeChannelHashes();
    // Channel::name is bound once, in ChannelMgr::init().
    Channels.get(0).name = ck.name;
    printf("[discovery] channel 0 renamed \"%s\" during the scan: kept\n", kept);
}

// discoveryEndPresetScan(): the radio home, and the scan's view closed as it
// leaves. A scan cut short takes its sweep's window with it.
void endScanRun(bool aborted) {
    if (!s_presetScanActive) return;
    s_presetScanActive = false;
    if (aborted) s_sweepStartedMs = 0;
    leaveScanPreset();
    const uint32_t now = nonZero(millis());
    s_sweepEndedMs = now;
    s_resultToMs = now;
    printf("[discovery] preset scan %s (%s) - radio back on %.4f MHz\n", aborted ? "aborted" : "done",
           presetLabel(s_scanPreset), (double)s_snap.freq);
}

// serviceDiscoverySweepWindow(): a run whose window has passed, ended. With
// the window closed, only a note with a file to tell of is worth showing.
void endWindow() {
    const bool scan = s_presetScanActive;
    // A scan's finds are who was heard on its preset; a sweep's, how much the
    // node list grew.
    const int found = scan ? heardCount() : std::max(0, Nodes.count() - s_sweepBaseNodes);
    s_sweepStartedMs = 0;
    DiscoveryNote n;
    if (scan) {
        const uint8_t scanned = s_scanPreset;
        endScanRun(false);
        n.text = std::string(presetLabel(scanned)) + ": " + countText(found, "node") + " heard in " +
                 durationText(s_windowMs) + ". The radio is back on " + homeText() + ".";
    } else {
        s_sweepEndedMs = nonZero(millis());
        n.text = "Sweep done: " + countText(found, "new node") + " in " + durationText(s_windowMs) + ".";
    }
    finishSave(n);
    if (s_open || n.file != DiscoveryNote::File::None || n.error) corehost::push(std::move(n));
    tell(true);
}

}  // namespace

void discoverystore::open() {
    s_open = true;
    tell(true);
}

// closeDiscoveryModal(): a sweep runs on, its broadcast gone; a scan ends, as
// the radio must not stay away from its mesh with nobody watching.
void discoverystore::close() {
    if (!s_open) return;
    s_open = false;
    s_haveTold = false;
    if (!s_presetScanActive) return;
    endScanRun(true);
    DiscoveryNote n;
    n.text = "Scan ended as Discovery closed: the radio is back on " + homeText() + ".";
    finishSave(n);
    corehost::push(std::move(n));
}

void discoverystore::ask(bool scan) {
    std::string why;
    if (allowed(why)) corehost::push(corehost::DiscoveryMayRun{scan});
    else note(why);
}

// discoveryStartSweep().
void discoverystore::sweep(uint32_t windowMs, bool save) {
    std::string why;
    if (!allowed(why)) {
        note(why);
        return;
    }
    // Asking about this node's own preset again: its groups count from when
    // the radio came home, so a scan's finds do not join them.
    if (scanView()) s_clearedMs = s_resultToMs;
    clearScanView();
    if (!sendSweep()) {
        note("The sweep could not be sent.", true);
        tell(true);
        return;
    }
    startRun(windowMs);
    if (save) beginSave();
    tell(true);
}

// discoveryStartPresetScan(): guards, the retune, then the sweep, the radio
// home again before a failure is told.
void discoverystore::scan(uint8_t preset, uint32_t windowMs, bool save) {
    if (preset >= PRESET_COUNT) return;
    std::string why;
    if ((int)preset == currentPreset()) why = "Already on that preset.";
    else if (!scannable(preset)) why = "This radio or region cannot use that preset.";
    if (!why.empty() || !allowed(why)) {
        note(why);
        return;
    }
    s_presetScanActive = true;
    // Scoped from the start, so the groups fill with the scan's finds alone.
    s_resultFromMs = nonZero(millis());
    s_resultToMs = 0;
    s_resultPreset = preset;
    s_scanPreset = preset;
    tempTuneEnter(preset, s_snap, true);
    if (!sendSweep()) {
        endScanRun(true);
        clearScanView();
        note("The scan could not be sent: the radio is back on " + homeText() + ".", true);
        tell(true);
        return;
    }
    clearGroups(true);
    startRun(windowMs);
    const PresetParams &p = kPresets[preset];
    printf("[discovery] preset scan started: %s (%.1f kHz SF%u CR4/%u)\n", p.name, (double)p.bw, (unsigned)p.sf,
           (unsigned)p.cr);
    if (save) beginSave();
    tell(true);
}

// discoveryCancelRun(), or discoveryClear() with no run to cancel. A run cut
// short keeps what it heard, and its cooldown runs from now: the question has
// been asked.
void discoverystore::stopOrClear() {
    DiscoveryNote n;
    if (s_presetScanActive) {
        endScanRun(true);
        n.text = "Scan cancelled: the radio is back on " + homeText() + ".";
        finishSave(n);
    } else if (s_sweepStartedMs != 0) {
        s_sweepStartedMs = 0;
        s_sweepEndedMs = nonZero(millis());
        n.text = "Sweep cancelled.";
        finishSave(n);
    } else {
        const int dropped = clearGroups(false);
        n.text = dropped > 0 ? "Cleared, and " + countText(dropped, "neighbor report") + " dropped." : "Cleared.";
        n.text += " The groups fill again as nodes are heard.";
    }
    corehost::push(std::move(n));
    tell(true);
}

// discoverySaveJson(): a new file each time.
void discoverystore::save() {
    char path[64] = {};
    Wrote w = pickSavePath(path, sizeof(path));
    if (w == Wrote::Ok) w = writeJson(path);
    DiscoveryNote n;
    if (w != Wrote::Ok) n.text = "Not saved.";
    sayWrote(n, w, path);
    corehost::push(std::move(n));
}

// onWebCfgSaved()'s: the scan gives way to a settings change, which would
// retune the radio from under it.
void discoverystore::endScan() {
    if (!s_presetScanActive) return;
    endScanRun(true);
    DiscoveryNote n;
    n.text = "Scan ended: the settings were changed.";
    finishSave(n);
    corehost::push(std::move(n));
    tell(true);
}

// serviceDiscoverySweep(): the window, then the file, so a run that has just
// ended has its last write on the same pass.
void discoverystore::service(uint32_t nowMs) {
    if (s_sweepStartedMs != 0 && nowMs - s_sweepStartedMs >= s_windowMs) endWindow();
    else if (s_liveSave && s_sweepStartedMs != 0) serviceSave(nowMs);
    if (s_open && nowMs - s_lookedMs >= kUpdateGapMs) tell(false);
}
