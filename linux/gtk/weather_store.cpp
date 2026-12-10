// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's weather, on the core thread (core_thread.h): the firmware's
// weather client (src/weather.h) asked, for the Weather window, as the LVGL
// Weather screen asks it (src/ui/20_beacons_mqtt.inc), and for the Home view,
// as the LVGL Home dashboard does.
#include <Arduino.h>
#include <WiFi.h>

#include <math.h>
#include <string.h>

#include <optional>
#include <string>
#include <utility>

#include "config_io.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "weather.h"

namespace {

using corehost::Weather;
using corehost::WeatherUpdate;
using State = WeatherUpdate::State;

// The last reading, kept here, and the units and server it was asked of. Its
// position is in it.
std::optional<Weather> s_reading;
bool                   s_readingImperial = false;
std::string            s_readingServer;
// The fetch started here, until what it brought has been taken.
bool        s_watching = false;
bool        s_endSeen = false;
bool        s_fetchImperial = false;
std::string s_fetchServer;
// The Weather window was told the fetch running is under way, and waits for
// its end. One started for Home alone owes the window nothing.
bool        s_owed = false;

template <size_t N>
std::string fixedString(const char (&s)[N]) {
    return std::string(s, strnlen(s, N));
}

// As weatherRequest() rounds it, to compare with a reading's.
double rounded(double degrees) {
    return round(degrees * 100.0) / 100.0;
}

// Whether the reading is still the answer: recent enough, and asked of the
// units and the server that are set, and this node has not moved a decimal
// place since, if it knows where it is now. The LVGL screen keeps one after its
// units have changed, and shows it in them.
bool current(bool imperial, const std::string &server, bool located, double lat, double lon) {
    return s_reading && millis() - s_reading->fetchedMs < kWeatherTtlMs && s_readingImperial == imperial &&
           s_readingServer == server &&
           (!located || (rounded(lat) == s_reading->lat && rounded(lon) == s_reading->lon));
}

Weather fromReading(const WeatherReading &r) {
    Weather w;
    w.temp = r.temp;
    w.feels = r.feels;
    w.humidity = r.humidityPct;
    w.wind = r.wind;
    w.gust = r.gust;
    w.windFrom = r.dirDeg;
    w.code = r.code;
    w.day = r.isDay;
    w.tempUnit = fixedString(r.tempUnit);
    w.windUnit = fixedString(r.windUnit);
    w.sky = fixedString(r.desc);
    w.place = fixedString(r.place);
    w.lat = r.lat;
    w.lon = r.lon;
    w.fetchedMs = r.fetchedMs;
    return w;
}

// The client's state, told apart as weatherPoll() tells it, but for an empty
// or oversized reply: that is not this contract either, where "Could not reach
// the weather server" would send someone to look at the wrong thing.
State stateNow(int &httpStatus) {
    switch (weatherState()) {
    case WEATHER_FETCHING: return State::Fetching;
    case WEATHER_OK: return State::Fetched;
    case WEATHER_ERR_NO_SERVER: return State::NoServer;
    case WEATHER_ERR_NO_WIFI: return State::NoNetwork;
    case WEATHER_ERR_NO_POSITION: return State::NoPosition;
    case WEATHER_ERR_BADREPLY: return State::BadReply;
    default: break;
    }
    const int code = weatherHttpCode();
    if (code > 0) {
        httpStatus = code;
        return State::ServerError;
    }
    switch (code) {
    case WX_ERR_NO_WIFI: return State::NoNetwork;
    case WX_ERR_BAD_URL: return State::BadServer;
    case WX_ERR_DNS:
    case WX_ERR_DNS_HOLD: return State::Unresolved;
    case WX_ERR_BODY: return State::BadReply;
    default: return State::Unreachable;   // refused, timed out, cut off
    }
}

void send(State state, int httpStatus = 0) {
    WeatherUpdate ev;
    ev.state = state;
    ev.httpStatus = httpStatus;
    ev.reading = s_reading;
    ev.nowMs = millis();
    corehost::push(std::move(ev));
}

void sendNow() {
    int httpStatus = 0;
    const State state = stateNow(httpStatus);
    send(state, httpStatus);
}

}  // namespace

void weatherstore::fetch(bool force) {
    // A fetch going, or just ended: what it brings answers this too.
    if (s_watching) {
        s_owed = true;
        send(State::Fetching);
        return;
    }
    const bool imperial = s_cfg.displayUnits != 0;
    const std::string server = fixedString(s_cfg.weatherServer);
    int32_t latI = 0, lonI = 0;
    const bool located = nodestore::selfPosition(latI, lonI);
    const double lat = latI / 1e7, lon = lonI / 1e7;
    if (!force && current(imperial, server, located, lat, lon)) {
        send(State::Fetched);
        return;
    }
    if (!located) {
        send(State::NoPosition);
        return;
    }
    // No weatherReset() first: the error it would clear is replaced anyway.
    if (weatherRequest(server.c_str(), lat, lon, imperial)) {
        s_watching = true;
        s_owed = true;
        s_fetchImperial = imperial;
        s_fetchServer = server;
        send(State::Fetching);
        return;
    }
    sendNow();
}

// The LVGL dashboard's look (src/ui/05_sleep_lock.inc, updateGlanceHeader()),
// with fetch()'s test of whether the reading is still the answer. Nothing that
// would fail is tried: no server, no network or no position is left for the
// Weather window to say, and weatherRequest() would set its state to say it.
void weatherstore::glance() {
    if (s_watching || weatherState() == WEATHER_FETCHING) return;
    const std::string server = fixedString(s_cfg.weatherServer);
    if (server.empty() || WiFi.status() != WL_CONNECTED) return;
    int32_t latI = 0, lonI = 0;
    if (!nodestore::selfPosition(latI, lonI)) return;
    const bool imperial = s_cfg.displayUnits != 0;
    const double lat = latI / 1e7, lon = lonI / 1e7;
    if (current(imperial, server, true, lat, lon)) return;
    if (weatherRequest(server.c_str(), lat, lon, imperial)) {
        s_watching = true;
        s_owed = false;
        s_fetchImperial = imperial;
        s_fetchServer = server;
    }
}

const std::optional<Weather> &weatherstore::reading() {
    return s_reading;
}

void weatherstore::service() {
    if (!s_watching || weatherState() == WEATHER_FETCHING) return;
    // Taken a pass of the core's loop later. The fetch's thread stores its
    // reading and then its state with no barrier between them (weather.cpp),
    // so a weakly ordered CPU could show this thread the state first; a pass
    // later, the reading's stores have long landed.
    if (!s_endSeen) {
        s_endSeen = true;
        return;
    }
    s_endSeen = false;
    s_watching = false;
    WeatherReading r;
    const bool fetched = weatherState() == WEATHER_OK && weatherLatest(r);
    if (fetched) {
        s_reading = fromReading(r);
        s_readingImperial = s_fetchImperial;
        s_readingServer = s_fetchServer;
    }
    if (s_owed) sendNow();
    else if (fetched) send(State::Fetched);
    s_owed = false;
}
