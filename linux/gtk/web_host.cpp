// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's web config, on the core thread (core_thread.h): what
// main_lvgl.cpp does to run src/web_config.cpp beside the core, less its
// screens. The server answers in webCfgLoop(), on this thread, so what its
// routes read and queue needs no lock. Not served: the remote admin terminal
// (HAS_WEB_ADMIN_TERMINAL), and community presets, which are listed but
// refused.
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>

#include <stdio.h>

#include <string>

#include "ble_keyboard.h"
#include "community_presets.h"
#include "config_io.h"
#include "core/announce.h"
#include "core/config_store.h"
#include "core/core_events.h"
#include "core/core_state.h"
#include "core/mesh_rx.h"
#include "core_thread.h"
#include "mesh_proto.h"
#include "web_config.h"

// app/ble_keyboard_linux.cpp's, which camillia-gtk does not build. Web config
// asks it before turning Wi-Fi power save off, which the system keeps anyway.
bool bleKeyboardHoldsWifiModemSleep() {
    return false;
}

// main_lvgl.cpp's. The LVGL app applies a preset through its cfg CLI, which
// camillia-gtk does not have: the page lists each preset with this as why
// not, and refuses it (handlePostCommunityPreset()).
const char *communityPresetProblem(int idx) {
    if (idx < 0 || idx >= kCommunityPresetCount) return "unknown preset";
    return "not yet in the desktop app";
}

namespace {

// The Live screen's chart history (src/ui/14_live.inc), kept for the page's
// sparklines.
struct ChartHist {
    static constexpr int kCap = WebChartSnapshot::CAP;
    float v[kCap] = {};
    int   count = 0;   // 0..kCap
    int   head = 0;    // the oldest, once count is kCap
    float lastVal = 0.0f;
    bool  hasLast = false;

    void push(float value) {
        if (count < kCap) {
            v[(head + count) % kCap] = value;
            count++;
        } else {
            v[head] = value;
            head = (head + 1) % kCap;
        }
        lastVal = value;
        hasLast = true;
    }

    // Oldest first.
    void fill(WebChartSnapshot &out) const {
        out.count = count;
        out.hasLast = hasLast;
        out.lastVal = lastVal;
        for (int i = 0; i < kCap; i++) out.values[i] = i < count ? v[(head + i) % kCap] : 0.0f;
    }
};

ChartHist s_chUtil;
ChartHist s_airUtil;
ChartHist s_snr;
ChartHist s_rssi;

// LvglMeshListener's chart samples (src/ui/27_rx_relay.inc).
class ChartListener : public core::Listener {
public:
    void onPacket(const MeshPacket &pkt) override {
        s_snr.push(pkt.snr);
        s_rssi.push(pkt.rssi);
    }
    void onTelemetry(uint32_t, const TelemetryInfo &t) override {
        if (!t.hasDeviceMetrics) return;
        s_chUtil.push(t.chUtil);
        s_airUtil.push(t.airUtil);
    }
};
ChartListener s_chartListener;

// Why web config went off, when it was not the user's doing.
enum class Stopped { None, Failed, Idle };

bool    s_awaitNetwork = false;   // on, and waiting for the system's network
Stopped s_stopped = Stopped::None;

// persistWebCfgEnabled() (src/ui/03_wifi_ota.inc).
void persist() {
    Preferences p;
    if (!p.begin("camillia", false)) return;
    p.putBool("webCfgEnabled", s_webCfgEnabled);
    p.end();
}

// startWebConfigAuto() (src/ui/25_webcfg_time_touch.inc), less its notices,
// and waiting for the system's network rather than giving up: webCfgBegin()
// would hold the core for ten seconds looking for it, then fail for want of
// an AP the system does not let it raise. True unless it failed.
bool start() {
    if (webCfgRunning()) return true;
    s_stopped = Stopped::None;
    if (s_cfg.wifiEnabled && WiFi.getMode() == WIFI_OFF) WiFi.mode(WIFI_STA);
    if (WiFi.status() != WL_CONNECTED) {
        if (!s_awaitNetwork) printf("[web] web config waits for a network\n");
        s_awaitNetwork = true;
        return true;
    }
    s_awaitNetwork = false;
    // wifiGetActiveCreds(): the system owns the network, and there are no
    // credentials of Camillia's to give.
    const String ssid = WiFi.SSID();
    webCfgSetStaCreds(ssid.length() ? ssid.c_str() : "system network", "");
    const bool ok = webCfgBegin(&s_cfg, settingsstore::webSaved);
    // The network went between the two looks, and MQTT ruled the AP out.
    s_awaitNetwork = !ok && webCfgStartDeferred();
    if (ok || s_awaitNetwork) return true;
    printf("[web] web config did not start\n");
    s_stopped = Stopped::Failed;
    s_webCfgEnabled = false;
    persist();
    // The AP it fell back to left the mode there, and webCfgEnd() puts it
    // back only after a start.
    if (s_cfg.wifiEnabled && WiFi.getMode() != WIFI_STA) WiFi.mode(WIFI_STA);
    return false;
}

// serviceWebChatSend() (src/ui/27_rx_relay.inc).
void serviceChatSend() {
    bool isDm = false;
    uint32_t target = 0, replyId = 0, emoji = 0;
    char text[MESH_TEXT_MAX_LEN + 1];
    if (!webCfgTakeChatSend(isDm, target, text, sizeof(text), replyId, emoji) || !text[0]) return;
    chatstore::sendFromWeb(isDm, target, text, replyId, emoji);
}

// serviceWebManualTime() and serviceWebCommunityPreset(), which have nothing
// to do here: the page offers neither the clock, which is the system's
// (HAS_SYSTEM_SETTINGS), nor a preset it can apply. Drained all the same.
void serviceRefused() {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    if (webCfgTakeManualTime(y, mo, d, h, mi)) printf("[web] manual clock not set: the system keeps the time\n");
    int idx = -1;
    if (webCfgTakeCommunityPreset(idx)) printf("[web] community preset not applied\n");
}

// serviceWebChatServer(): passed on after the chat server client's own pass.
void serviceChatServer() {
    if (s_myNodeId == 0) return;
    uint32_t node = 0;
    if (webCfgTakeChatServerSet(node)) {
        if (node) chatServerSetManual(node);
        else chatServerClear();
    }
    if (webCfgTakeChatServerCheck()) {
        const char *why = nullptr;
        webCfgSetChatServerResult(chatServerCheckNow(&why) ? (why ? "searching" : "checking")
                                                            : (why ? why : "unavailable"));
    }
}

}  // namespace

void webChartSnapshotChUtil(WebChartSnapshot &out) {
    s_chUtil.fill(out);
}
void webChartSnapshotAirUtil(WebChartSnapshot &out) {
    s_airUtil.fill(out);
}
void webChartSnapshotSnr(WebChartSnapshot &out) {
    s_snr.fill(out);
}
void webChartSnapshotRssi(WebChartSnapshot &out) {
    s_rssi.fill(out);
}

void webhost::begin() {
    core::addListener(&s_chartListener);
    // Announces hold off while a browser waits on the page (core/announce.h).
    announceSetWebRequestAgeHook(webCfgMsSinceRequest);
}

void webhost::startAtBoot() {
    if (s_webCfgEnabled) start();
}

// main_lvgl.cpp's loop(), from webCfgLoop() to serviceWebChatServer().
void webhost::service() {
    if (s_awaitNetwork && WiFi.status() == WL_CONNECTED) start();
    if (webCfgRunning()) {
        webCfgLoop();
        serviceChatSend();
        serviceRefused();
        // Saved off, as switching it off is, so it does not come back on.
        if (webCfgIdleExpired()) {
            printf("[web] idle timeout - stopping web config\n");
            s_webCfgEnabled = false;
            persist();
            webCfgEnd();
            s_stopped = Stopped::Idle;
        }
    }
    if (s_radioReady) serviceChatServer();
}

// CFG_ACTION_WEBCFG (src/ui/22_cfg_actions.inc).
const char *webhost::setEnabled(bool on) {
    s_webCfgEnabled = on;
    persist();
    if (on) return start() ? nullptr : "Could not start: no network connection";
    s_awaitNetwork = false;
    s_stopped = Stopped::None;
    webCfgEnd();
    return nullptr;
}

bool webhost::enabled() {
    return s_webCfgEnabled;
}

const char *webhost::stateNote() {
    if (s_awaitNetwork) return "Waiting for a network connection";
    switch (s_stopped) {
    case Stopped::Failed:
        return "Could not start: no network connection";
    case Stopped::Idle:
        return "Turned off after going unused";
    case Stopped::None:
        break;
    }
    return nullptr;
}

std::string webhost::address() {
    return webCfgRunning() ? std::string("http://") + webCfgIP() + "/" : std::string();
}
