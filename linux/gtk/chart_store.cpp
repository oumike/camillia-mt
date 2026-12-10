// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's charts, on the core thread (core_thread.h): the LVGL Live
// screen's chart history (src/ui/01_core.inc, ChartHist), fed as its listener
// feeds it (src/ui/27_rx_relay.inc), for the chart windows and the web
// config page's sparklines.
#include <Arduino.h>

#include <utility>
#include <vector>

#include "core/core_events.h"
#include "core_thread.h"
#include "mesh_proto.h"
#include "web_config.h"

namespace {

static_assert(corehost::kChartSamples == WebChartSnapshot::CAP, "the windows chart what the page does");

// How often the windows are told of a change, at most.
constexpr uint32_t kUpdateGapMs = 250;

struct ChartHist {
    static constexpr int kCap = corehost::kChartSamples;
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
    std::vector<float> values() const {
        std::vector<float> out;
        out.reserve(count);
        for (int i = 0; i < count; i++) out.push_back(v[(head + i) % kCap]);
        return out;
    }
};

ChartHist s_chUtil;
ChartHist s_airUtil;
ChartHist s_snr;
ChartHist s_rssi;
uint32_t  s_samples = 0;   // one more for each sample, to any chart

// LvglMeshListener's chart samples.
class ChartListener : public core::Listener {
public:
    void onPacket(const MeshPacket &pkt) override {
        s_snr.push(pkt.snr);
        s_rssi.push(pkt.rssi);
        s_samples++;
    }
    void onTelemetry(uint32_t, const TelemetryInfo &t) override {
        if (!t.hasDeviceMetrics) return;
        s_chUtil.push(t.chUtil);
        s_airUtil.push(t.airUtil);
        s_samples++;
    }
};
ChartListener s_listener;

int      s_open = 0;   // the windows open
uint32_t s_toldSamples = 0;
uint32_t s_toldMs = 0;

void tell(uint32_t nowMs) {
    corehost::ChartsUpdate u;
    u.snr = s_snr.values();
    u.rssi = s_rssi.values();
    u.chUtil = s_chUtil.values();
    u.airUtil = s_airUtil.values();
    corehost::push(std::move(u));
    s_toldSamples = s_samples;
    s_toldMs = nowMs;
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

void chartstore::begin() {
    core::addListener(&s_listener);
}

void chartstore::open() {
    s_open++;
    // A window opening has nothing to show until it is told.
    tell(millis());
}

void chartstore::close() {
    if (s_open > 0) s_open--;
}

void chartstore::service(uint32_t nowMs) {
    if (s_open == 0 || s_samples == s_toldSamples || nowMs - s_toldMs < kUpdateGapMs) return;
    tell(nowMs);
}
