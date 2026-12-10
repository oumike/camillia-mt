// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's MQTT monitor, on the core thread (core_thread.h): the MQTT
// bridge's count of channels under <root>/2/e/# (src/mqtt_bridge.h), its scan
// and its file, as the LVGL MQTT Monitor screen runs them
// (src/ui/20_beacons_mqtt.inc).
#include <Arduino.h>
#include <WiFi.h>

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
#include "mesh_radio.h"
#include "mqtt_bridge.h"
#include "storage.h"

namespace {

using corehost::MqttMonitorUpdate;
using corehost::MqttScanNote;
using corehost::MqttSendResult;
using Blocked = MqttMonitorUpdate::Blocked;
using SaveError = MqttScanNote::SaveError;

static_assert(corehost::kMqttCountMax == kMqttMonitorCountMax, "core_host.h's copy of the cap");

// The LVGL screen's: one summary a minute (kMqttSendCooldownMs), and a scan's
// file rewritten every five seconds at most (kMqttScanSaveMinGapMs).
constexpr uint32_t kSendCooldownMs = 60000;
constexpr uint32_t kSaveMinGapMs = 5000;
// How often the window is told of a change, at most: the LVGL screen's
// refresh.
constexpr uint32_t kUpdateGapMs = 500;

bool     s_open = false;
uint32_t s_startMs = 0;   // when the count started over; a scan starts with it
bool     s_scanning = false;
uint32_t s_scanWindowMs = 0;
// The scan's file, while it is being saved.
bool     s_saveActive = false;
char     s_savePath[64] = {};
uint32_t s_saveTotal = 0;   // the total as it was last written
uint32_t s_saveMs = 0;
// The host's folder for the files, found once.
std::string s_saveDir;
// When the last summary went; 0: none has. Kept while the monitor is closed,
// as the LVGL screen keeps it.
uint32_t s_sendLastMs = 0;
// What the window was told last, and when it was looked at.
MqttMonitorUpdate s_told;
bool              s_haveTold = false;
uint32_t          s_lookedMs = 0;

template <size_t N>
std::string fixedString(const char (&s)[N]) {
    return std::string(s, strnlen(s, N));
}

uint32_t sendWaitMs(uint32_t nowMs) {
    if (s_sendLastMs == 0) return 0;
    const uint32_t elapsed = nowMs - s_sendLastMs;
    return elapsed >= kSendCooldownMs ? 0 : kSendCooldownMs - elapsed;
}

// mqttMonitorBlockedReason(), but for "WiFi is off" and "No WiFi network
// configured": the CardputerZero's settings keep Wi-Fi on, on the system's
// network.
Blocked blockedNow() {
    if (!mqttMonitorActive()) return Blocked::NoMemory;
    if (!s_cfg.mqttEnabled) return Blocked::BridgeOff;
    if (!s_cfg.wifiEnabled || WiFi.status() != WL_CONNECTED) return Blocked::NoNetwork;
    if (!mqttBridgeConnected()) return Blocked::Connecting;
    return Blocked::None;
}

const std::string &saveDir() {
    if (s_saveDir.empty()) s_saveDir = storageFs().hostPath("/camillia");
    return s_saveDir;
}

MqttMonitorUpdate snapshot(uint32_t nowMs) {
    MqttMonitorUpdate u;
    u.blocked = blockedNow();
    u.root = fixedString(s_cfg.mqttRoot);
    u.server = fixedString(s_cfg.mqttServer);
    const int rows = mqttMonitorTopicCount();
    for (int i = 0; i < rows; i++) {
        const MqttTopicStat *st = mqttMonitorTopicAt(i);
        if (!st) break;
        u.channels.push_back({fixedString(st->channel), st->count});
    }
    u.total = mqttMonitorTotalMsgs();
    u.offList = mqttMonitorOtherMsgs();
    u.startedMs = s_startMs;
    u.scanning = s_scanning;
    if (s_scanning) u.scanWindowMs = s_scanWindowMs;
    u.saving = s_saveActive;
    if (s_saveActive) u.savePath = storageFs().hostPath(s_savePath);
    u.saveDir = saveDir();
    u.sendWaitMs = sendWaitMs(nowMs);
    u.nowMs = nowMs;
    return u;
}

// Tells the window what has changed since it was last told; with force, tells
// it anyway.
void tell(bool force) {
    const uint32_t now = millis();
    s_lookedMs = now;
    MqttMonitorUpdate u = snapshot(now);
    if (!force && s_haveTold && u == s_told) return;
    s_told = u;
    s_haveTold = true;
    corehost::push(std::move(u));
}

const char *saveErrorText(SaveError e) {
    switch (e) {
    case SaveError::NoStorage: return "no storage";
    case SaveError::NoFreeName: return "too many this second";
    case SaveError::CannotWrite: return "cannot write";
    default: return "";
    }
}

// mqttScanJsonEscape().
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

// mqttScanPickSavePath(): a /camillia/mqtt-<stamp>.json that does not exist
// yet, in s_savePath.
SaveError pickSavePath() {
    if (!storageBegin()) return SaveError::NoStorage;
    storageFs().mkdir("/camillia");

    char stamp[32];
    const time_t nowEpoch = time(nullptr);
    if (nowEpoch >= 1700000000) {
        struct tm lt;
        localtime_r(&nowEpoch, &lt);
        strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &lt);
    } else {
        snprintf(stamp, sizeof(stamp), "boot-%lus", (unsigned long)(millis() / 1000UL));
    }

    snprintf(s_savePath, sizeof(s_savePath), "/camillia/mqtt-%s.json", stamp);
    for (int attempt = 2; attempt <= 9 && storageFs().exists(s_savePath); attempt++) {
        snprintf(s_savePath, sizeof(s_savePath), "/camillia/mqtt-%s-%d.json", stamp, attempt);
    }
    return storageFs().exists(s_savePath) ? SaveError::NoFreeName : SaveError::None;
}

// mqttScanWriteJson(): the table, over what s_savePath held, in the LVGL
// screen's format. done marks the last write, so a file cut off reads as
// unfinished.
SaveError writeJson(bool done) {
    if (!storageBegin()) return SaveError::NoStorage;
    File f = storageFs().open(s_savePath, FILE_WRITE);
    if (!f) return SaveError::CannotWrite;

    const uint32_t now = millis();
    const time_t nowEpoch = time(nullptr);
    char rootEsc[2 * sizeof(s_cfg.mqttRoot)];
    jsonEscape(s_cfg.mqttRoot, rootEsc, sizeof(rootEsc));

    f.print("{\n");
    f.printf("  \"node\": \"!%08lX\",\n", (unsigned long)s_myNodeId);
    f.printf("  \"root\": \"%s\",\n", rootEsc);
    f.printf("  \"filter\": \"%s/2/e/#\",\n", rootEsc);
    if (nowEpoch >= 1700000000) {
        char iso[32];
        struct tm lt;
        localtime_r(&nowEpoch, &lt);
        strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%S", &lt);
        f.printf("  \"generated\": \"%s\",\n", iso);
    } else {
        f.print("  \"generated\": null,\n");
    }
    f.printf("  \"uptimeMs\": %lu,\n", (unsigned long)now);
    f.printf("  \"scan\": {\"windowMs\": %lu, \"elapsedMs\": %lu, \"done\": %s},\n",
             (unsigned long)s_scanWindowMs, (unsigned long)(now - s_startMs), done ? "true" : "false");
    f.printf("  \"counts\": {\"channels\": %d, \"messages\": %lu, \"offList\": %lu},\n",
             mqttMonitorTopicCount(), (unsigned long)mqttMonitorTotalMsgs(),
             (unsigned long)mqttMonitorOtherMsgs());

    f.print("  \"channels\": [");
    const int rows = mqttMonitorTopicCount();
    bool first = true;
    for (int i = 0; i < rows; i++) {
        const MqttTopicStat *st = mqttMonitorTopicAt(i);
        if (!st) break;
        char chanEsc[2 * MQTT_MONITOR_TOPIC_MAX];
        jsonEscape(st->channel, chanEsc, sizeof(chanEsc));
        f.printf("%s\n    {\"channel\": \"%s\", \"count\": %lu}", first ? "" : ",", chanEsc,
                 (unsigned long)st->count);
        first = false;
    }
    f.print(first ? "]\n}\n" : "\n  ]\n}\n");

    const size_t bytes = (size_t)f.position();
    f.close();
    printf("[mqtt-mon] saved %s (%u bytes)\n", storageFs().hostPath(s_savePath).c_str(), (unsigned)bytes);
    return SaveError::None;
}

// mqttScanSaveBegin(): the scan goes ahead either way, saying when it is not
// being saved.
void beginSave() {
    s_saveActive = false;
    SaveError error = pickSavePath();
    const bool picked = error == SaveError::None;
    if (picked) error = writeJson(false);
    if (error != SaveError::None) {
        printf("[mqtt-mon] save while scanning unavailable: %s\n", saveErrorText(error));
        MqttScanNote note;
        note.kind = MqttScanNote::Kind::NotSaving;
        note.windowMs = s_scanWindowMs;
        if (picked) note.path = storageFs().hostPath(s_savePath);
        note.error = error;
        corehost::push(std::move(note));
        return;
    }
    s_saveActive = true;
    s_saveTotal = mqttMonitorTotalMsgs();
    s_saveMs = millis();
    printf("[mqtt-mon] saving as it scans to %s\n", storageFs().hostPath(s_savePath).c_str());
}

// mqttScanSaveService(): rewritten when something new has come, every few
// seconds at most. A failed write is tried again: a busy disk should not end
// the saving.
void serviceSave(uint32_t nowMs) {
    if (!s_saveActive || nowMs - s_saveMs < kSaveMinGapMs) return;
    const uint32_t total = mqttMonitorTotalMsgs();
    if (total == s_saveTotal) return;
    s_saveTotal = total;
    s_saveMs = nowMs;
    const SaveError error = writeJson(false);
    if (error != SaveError::None) printf("[mqtt-mon] live save failed: %s\n", saveErrorText(error));
}

// mqttScanFinish(): the scan's end, after its file's last write. Before
// mqttMonitorStop() frees the table.
void finishScan(MqttScanNote::Kind kind) {
    if (!s_scanning) return;
    s_scanning = false;
    MqttScanNote note;
    note.kind = kind;
    note.windowMs = s_scanWindowMs;
    if (s_saveActive) {
        s_saveActive = false;
        note.path = storageFs().hostPath(s_savePath);
        note.error = writeJson(true);
    }
    const char *why = kind == MqttScanNote::Kind::Done ? "done" : "stopped";
    if (note.path.empty()) printf("[mqtt-mon] scan %s\n", why);
    else if (note.error == SaveError::None) printf("[mqtt-mon] scan %s - saved %s\n", why, note.path.c_str());
    else printf("[mqtt-mon] scan %s - not saved: %s\n", why, saveErrorText(note.error));
    corehost::push(std::move(note));
}

// mqttMonitorReset(): what the count had is saved before it goes.
void startOver() {
    finishScan(MqttScanNote::Kind::Stopped);
    mqttMonitorStop();
    (void)mqttMonitorStart();
    s_startMs = millis();
}

}  // namespace

void mqttmonitorstore::open() {
    if (!s_open) {
        s_open = true;
        // A table that could not be had is told as such.
        (void)mqttMonitorStart();
        s_startMs = millis();
    }
    tell(true);
}

void mqttmonitorstore::close() {
    if (!s_open) return;
    finishScan(MqttScanNote::Kind::Stopped);
    mqttMonitorStop();
    s_open = false;
    s_haveTold = false;
}

void mqttmonitorstore::reset() {
    if (!s_open) return;
    startOver();
    tell(true);
}

// mqttScanDurationApply().
void mqttmonitorstore::startScan(uint32_t windowMs, bool save) {
    if (!s_open) return;
    startOver();
    s_scanning = true;
    s_scanWindowMs = windowMs;
    if (save) beginSave();
    printf("[mqtt-mon] scan started (%lu s)\n", (unsigned long)(windowMs / 1000));
    tell(true);
}

// mqttSendConfirmed(), with the text the window showed, and the composer's
// checks.
void mqttmonitorstore::send(int channel, const std::string &text) {
    using Outcome = MqttSendResult::Outcome;
    MqttSendResult res;
    res.channel = channel;
    const uint32_t now = millis();
    const uint32_t waitMs = sendWaitMs(now);
    if (waitMs > 0) {
        res.outcome = Outcome::Wait;
        res.waitS = (waitMs + 999) / 1000;
    } else if (text.empty() || text.size() > corehost::kMaxTextBytes || s_myNodeId == 0 || channel < 0 ||
               channel >= MESH_CHANNELS) {
        res.outcome = Outcome::Failed;
    } else if (!Radio.isReady()) {
        res.outcome = Outcome::NoRadio;
    } else if (Channels.sendText(s_myNodeId, text.c_str(), s_cfg.okToMqtt, channel, 0)) {
        // Only a send that went starts the minute.
        s_sendLastMs = now ? now : 1;
        res.outcome = Outcome::Sent;
    } else {
        res.outcome = Outcome::Failed;
    }
    if (res.outcome != Outcome::Sent) {
        const char *why = res.outcome == Outcome::Wait      ? "sent one under a minute ago"
                          : res.outcome == Outcome::NoRadio ? "the radio is not running"
                                                            : "it failed";
        printf("[mqtt-mon] summary for channel %d not sent: %s\n", channel, why);
    }
    corehost::push(std::move(res));
    if (s_open) tell(true);
}

void mqttmonitorstore::service(uint32_t nowMs) {
    if (!s_open) return;
    // mqttScanService(). The window hears of the end with the note.
    if (s_scanning && nowMs - s_startMs >= s_scanWindowMs) {
        finishScan(MqttScanNote::Kind::Done);
        tell(false);
        return;
    }
    if (s_scanning) serviceSave(nowMs);
    if (nowMs - s_lookedMs >= kUpdateGapMs) tell(false);
}
