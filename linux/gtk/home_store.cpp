// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's Home view, on the core thread (core_thread.h): what the LVGL
// Home dashboard's status band and hero show of this node
// (src/ui/05_sleep_lock.inc, updateGlanceHeader()), and the weather it keeps
// fresh while it is up.
#include <Arduino.h>
#include <WiFi.h>

#include <stdio.h>

#include <string>
#include <utility>

#include "battery_util.h"
#include "config_io.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "gps.h"
#include "live_util.h"
#include "weather.h"

namespace {

using corehost::HomeStatus;

// How often the status is read, and the weather looked at: the LVGL dashboard
// looks at the weather on its repaint, once a minute.
constexpr uint32_t kPollMs = 1000;
constexpr uint32_t kGlanceMs = 60000;

bool       s_open = false;
bool       s_glanced = false;
uint32_t   s_glancedMs = 0;
uint32_t   s_polledMs = 0;
HomeStatus s_told;   // as the view was last told

HomeStatus status() {
    HomeStatus s;
    s.clock12 = liveClockIs12Hour();
    s.role = settingsstore::roleName();
    s.version = APP_VERSION;
    if (gpsIsEnabled()) {
        s.gps = gpsHasFix() ? HomeStatus::Gps::Fix : HomeStatus::Gps::NoFix;
        s.sats = gpsSats();
    }
    s.network = WiFi.status() == WL_CONNECTED;
    // Only where there is a battery to read, unlike the LVGL band, which says
    // "0%" on a desktop.
    batteryExternalPowerPresent(&s.battery);
    if (s.battery) {
        char text[16];
        if (s_cfg.battDisplayMode == BATT_DISPLAY_VOLTAGE)
            snprintf(text, sizeof text, "%.2fV", (double)batteryReadVoltage());
        else
            snprintf(text, sizeof text, "%u%%", (unsigned)batteryReadPercent());
        s.batteryText = text;
    }
    const std::optional<corehost::Weather> &reading = weatherstore::reading();
    if (reading && millis() - reading->fetchedMs < kWeatherGlanceMaxAgeMs) s.weather = reading;
    s.nowMs = millis();
    return s;
}

void tell(bool always) {
    HomeStatus s = status();
    if (!always && s == s_told) return;
    s_told = s;
    corehost::push(std::move(s));
}

}  // namespace

void homestore::open() {
    s_open = true;
    s_glanced = false;
    tell(true);
}

void homestore::close() { s_open = false; }

void homestore::service(uint32_t nowMs) {
    if (!s_open) return;
    if (!s_glanced || nowMs - s_glancedMs >= kGlanceMs) {
        s_glanced = true;
        s_glancedMs = nowMs;
        weatherstore::glance();
    }
    if (nowMs - s_polledMs < kPollMs) return;
    s_polledMs = nowMs;
    tell(false);
}
