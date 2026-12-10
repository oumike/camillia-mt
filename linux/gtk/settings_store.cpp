// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's settings, on the core thread (core_thread.h): what the
// Preferences window lists, and what a change to each does. The rows, their
// limits and their effects are the LVGL Config screen's (kCfgGenRows and
// cfgGenFinish() in src/ui/22_cfg_actions.inc, and the rows it keeps apart:
// the node name, the modem preset, the community presets (which
// community_store.cpp applies), units and clock format, location sharing
// and precision, wardriving, neighborhood info, the chat server, the mesh
// beacon, the MQTT bridge, signed packets, licensed mode, the node archive,
// exporting and importing the config, Clear Messages/Nodes and Factory
// Reset). The channel slots are its channel editor's
// (src/ui/10_cfg_channels.inc), which the window has its own dialog for.
#include <Arduino.h>
#include <Preferences.h>

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "app/czero_app.h"
#include "base64_util.h"
#include "channel_mgr.h"
#include "config.h"
#include "config_io.h"
#include "core/announce.h"
#include "core/beacon_broadcast.h"
#include "core/config_store.h"
#include "core/core_state.h"
#include "core/identity.h"
#include "core/mesh_rx.h"
#include "core_thread.h"
#include "debug_flags.h"
#include "dm_mgr.h"
#include "gps.h"
#include "licensed_mode.h"
#include "live_util.h"
#include "mesh_beacon.h"
#include "mesh_channel_plan.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "mqtt_bridge.h"
#include "node_db.h"
#include "storage.h"
#include "ui_theme_presets.h"
#include "utf8_utils.h"
#include "wardrive_log.h"
#include "web_config.h"

namespace {

using corehost::ChannelSetting;
using corehost::ChannelSettingsChanged;
using corehost::Setting;
using corehost::SettingChange;
using Kind = Setting::Kind;

// Settings change at the user's hand, and each change is sent at once; the
// once a second is for what changes them otherwise.
constexpr uint32_t kServiceIntervalMs = 1000;

// The window keeps a setting by its id, for as long as the process runs.
enum Id : int {
    kLongName = 1,
    kShortName,
    kNodeId,
    kRegion,
    kPreset,
    kTxPower,
    kHopLimit,
    kRole,
    kRxBoost,
    kCustomModem,
    kCustomBw,
    kCustomSf,
    kCustomCr,
    kCustomSlot,
    kIdFromKey,
    kIdOverride,
    kTheme,
    kClockFormat,
    kUnits,
    kNotifications,
    kShareLocation,
    kPrecision,
    kPosInterval,
    kFixedLat,
    kFixedLon,
    kFixedAlt,
    kWardrive,
    kRebroadcast,
    kNodeInfo,
    kTelDevice,
    kTelInterval,
    kNeighbor,
    kNeighborInterval,
    kNeighborLora,
    kChatServer,
    kChatServerNode,
    kAutoFav,
    kAutoFavRange,
    kBeaconListen,
    kBeaconBroadcast,
    kBeaconTarget,
    kBeaconOfferKey,
    kBeaconInterval,
    kBeaconMessage,
    kLosServer,
    kWeatherServer,
    kMqtt,
    kMqttServer,
    kMqttPort,
    kMqttUser,
    kMqttPass,
    kMqttRoot,
    kMqttEncryption,
    kMqttMapReport,
    kOkToMqtt,
    kIgnoreMqtt,
    kSigPolicy,
    kLicCall,
    kLicSuffix,
    kLicPower,
    kLicMode,
    kLicResume,
    kArchiveNodes,
    kShowArchived,
    kDebugLog,
    kExportConfig,
    kImportConfig,
    kClearData,
    kFactoryReset,
    kWebConfig,
    kWebAddress,
    kWebIdle,
    kWebLogin,
    kWebPass,
    kWebFiles,
    kCommunityPreset,
    kChannel0,   // a row for each slot, kChannel0 + slot
    kChannelLast = kChannel0 + MESH_CHANNELS - 1,
};

// What a change does once made: cfgGenFinish()'s save, onWebCfgSaved(), or a
// save and a restart.
enum class Apply { Save, Live, Restart };

struct Row {
    Setting proto;   // what does not change: id, page, group, title, kind, limits
    Apply   apply = Apply::Save;
    std::function<void(Setting &)> read;
    // Makes the change in s_cfg; nullptr, or why not (and s_cfg is put back).
    std::function<const char *(const SettingChange &)> write;
    std::function<const char *()> disabled;   // nullptr, or why it cannot be changed now
    std::function<const char *()> note;       // nullptr, or a subtitle for now in place of proto's
    std::function<void(Setting &)> ask;       // what a change asks first for now, in place of proto's
    std::function<bool()> shown;              // false: listed, but out of sight and refused
    std::function<void()> after;              // once a change is made, before it is applied

    Row &live() {
        apply = Apply::Live;
        return *this;
    }
    Row &restart() {
        apply = Apply::Restart;
        proto.restarts = true;
        return *this;
    }
    Row &warn(const char *text) {
        proto.warning = text;
        return *this;
    }
    Row &placeholder(const char *text) {
        proto.placeholder = text;
        return *this;
    }
    Row &masked() {
        proto.masked = true;
        return *this;
    }
    Row &disabledWhen(std::function<const char *()> why) {
        disabled = std::move(why);
        return *this;
    }
    Row &withNote(std::function<const char *()> f) {
        note = std::move(f);
        return *this;
    }
    // f sets the warning and whether it restarts.
    Row &asking(std::function<void(Setting &)> f) {
        ask = std::move(f);
        return *this;
    }
    Row &shownWhen(std::function<bool()> f) {
        shown = std::move(f);
        return *this;
    }
    Row &then(std::function<void()> f) {
        after = std::move(f);
        return *this;
    }
};

struct Opt {
    uint32_t    value;
    const char *label;
};

// Rows are added under the page and group last set. Each adder returns the
// row, for the Row's own setters, until the next row is added.
class Table {
public:
    std::vector<Row> rows;

    void page(const char *name) { m_page = name; }
    void group(const char *name) { m_group = name; }

    Row &toggle(int id, const char *title, const char *subtitle, std::function<bool()> get,
                std::function<void(bool)> set) {
        Row &r = add(id, title, subtitle, Kind::Toggle);
        r.read = [get](Setting &s) { s.on = get(); };
        r.write = [set](const SettingChange &c) -> const char * {
            set(c.on);
            return nullptr;
        };
        return r;
    }

    // A toggle whose set() can refuse: nullptr, or why not.
    Row &refusableToggle(int id, const char *title, const char *subtitle, std::function<bool()> get,
                         std::function<const char *(bool)> set) {
        Row &r = add(id, title, subtitle, Kind::Toggle);
        r.read = [get](Setting &s) { s.on = get(); };
        r.write = [set](const SettingChange &c) { return set(c.on); };
        return r;
    }

    // read() lists the options and marks the one in force; set() gets an
    // index into them.
    Row &choice(int id, const char *title, const char *subtitle, std::function<void(Setting &)> read,
                std::function<const char *(int)> set) {
        Row &r = add(id, title, subtitle, Kind::Choice);
        r.read = std::move(read);
        r.write = [set](const SettingChange &c) { return set(c.index); };
        return r;
    }

    // A value from a fixed list. One off the list (a config file can hold
    // anything) is shown as cfgGenValueText() shows it.
    Row &list(int id, const char *title, const char *subtitle, std::vector<Opt> opts,
              std::function<uint32_t()> get, std::function<void(uint32_t)> set) {
        return choice(
            id, title, subtitle,
            [opts, get](Setting &s) {
                const uint32_t v = get();
                for (const Opt &o : opts) {
                    if (o.value == v) s.index = (int)s.options.size();
                    s.options.push_back(o.label);
                }
                if (s.index < 0) s.value = "Custom (" + std::to_string(v) + ")";
            },
            [opts, set](int idx) -> const char * {
                set(opts[idx].value);
                return nullptr;
            });
    }

    // Every whole number from lo to hi.
    Row &range(int id, const char *title, const char *subtitle, int lo, int hi,
               std::function<std::string(int)> label, std::function<int()> get, std::function<void(int)> set) {
        return choice(
            id, title, subtitle,
            [lo, hi, label, get](Setting &s) {
                const int v = get();
                for (int i = lo; i <= hi; i++) s.options.push_back(label(i));
                if (v >= lo && v <= hi) s.index = v - lo;
                else s.value = label(v);
            },
            [lo, set](int idx) -> const char * {
                set(lo + idx);
                return nullptr;
            });
    }

    Row &text(int id, const char *title, const char *subtitle, size_t maxBytes, std::function<std::string()> get,
              std::function<const char *(const std::string &)> set) {
        Row &r = add(id, title, subtitle, Kind::Text);
        r.proto.maxBytes = maxBytes;
        r.read = [get](Setting &s) { s.value = get(); };
        r.write = [set](const SettingChange &c) { return set(c.text); };
        return r;
    }

    Row &info(int id, const char *title, const char *subtitle, std::function<std::string()> get) {
        Row &r = add(id, title, subtitle, Kind::Info);
        r.read = [get](Setting &s) { s.value = get(); };
        return r;
    }

    // A button labelled `label`, beside what get() says it acts on. run() does
    // it: nullptr, or why not. Like any change, it is saved and applied only
    // if it changed a setting.
    Row &action(int id, const char *title, const char *subtitle, const char *label,
                std::function<std::string()> get, std::function<const char *()> run) {
        Row &r = add(id, title, subtitle, Kind::Action);
        r.proto.action = label;
        r.read = [get](Setting &s) { s.value = get(); };
        r.write = [run](const SettingChange &) { return run(); };
        return r;
    }

    // A button labelled `label` that opens one of the window's own editors,
    // which saves through a call of its own. read() fills in the title too.
    Row &opener(int id, Setting::Opens opens, int slot, const char *label, std::function<void(Setting &)> read) {
        Row &r = add(id, "", nullptr, Kind::Action);
        r.proto.action = label;
        r.proto.opens = opens;
        r.proto.slot = slot;
        r.read = std::move(read);
        return r;
    }

    // A button labelled `label` that has the window pick a file, from
    // anywhere or from `folder`, Camillia's own. run() gets its path, and
    // gives nullptr or why not.
    Row &fileAction(int id, Setting::Opens opens, const char *title, const char *subtitle, const char *label,
                    std::string folder, std::function<const char *(const std::string &)> run) {
        Row &r = add(id, title, subtitle, Kind::Action);
        r.proto.action = label;
        r.proto.opens = opens;
        r.proto.folder = std::move(folder);
        r.read = [](Setting &) {};
        r.write = [run](const SettingChange &c) -> const char * {
            if (c.text.empty()) return "No file was picked";
            return run(c.text);
        };
        return r;
    }

private:
    Row &add(int id, const char *title, const char *subtitle, Kind kind) {
        Row r;
        r.proto.id = id;
        r.proto.page = m_page;
        r.proto.group = m_group;
        r.proto.title = title;
        r.proto.subtitle = subtitle ? subtitle : "";
        r.proto.kind = kind;
        rows.push_back(std::move(r));
        return rows.back();
    }

    std::string m_page;
    std::string m_group;
};

bool                   s_sent = false;
std::vector<Setting>   s_settings;   // as last sent
bool                   s_channelsSent = false;
ChannelSettingsChanged s_channels;   // as last sent
uint32_t               s_lastServiceMs = 0;

template <size_t N>
std::string fixedString(const char (&s)[N]) {
    return std::string(s, strnlen(s, N));
}

std::string trimmed(const std::string &s) {
    const char *space = " \t\r\n";
    const size_t a = s.find_first_not_of(space);
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(space) - a + 1);
}

std::string nodeIdText(uint32_t id) {
    char buf[12];
    snprintf(buf, sizeof(buf), "!%08lx", (unsigned long)id);
    return buf;
}

// cfgGenParseLong().
bool parseLong(const std::string &in, long lo, long hi, long &out) {
    if (in.empty()) return false;
    char *end = nullptr;
    const long v = strtol(in.c_str(), &end, 10);
    if (end == in.c_str() || *end || v < lo || v > hi) return false;
    out = v;
    return true;
}

// cfgGenParseDegrees(), less the NaN its range test lets through.
bool parseDegrees(const std::string &in, double limit, int32_t &outE7) {
    if (in.empty()) return false;
    char *end = nullptr;
    const double v = strtod(in.c_str(), &end);
    if (end == in.c_str() || *end || !(v >= -limit && v <= limit)) return false;
    outE7 = (int32_t)lround(v * 1e7);
    return true;
}

std::string degreesText(int32_t e7) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%.7f", e7 * 1e-7);
    return buf;
}

// cfgGenStore(): a value too long for its field is refused, not cut short. A
// truncated server name or password is a wrong one.
template <size_t N>
const char *storeText(char (&dst)[N], const std::string &in) {
    if (in.size() >= N) return "Too long";
    snprintf(dst, N, "%s", in.c_str());
    return nullptr;
}

// A node as Nodes names it (ui::displayName()).
std::string nodeLabel(uint32_t id) {
    const corehost::NodeName n = corehost::nodeName(id);
    if (!n.longName.empty()) return n.longName;
    if (!n.shortName.empty()) return n.shortName;
    return nodeIdText(id);
}

// onboardingDeriveShortFromLong() (src/ui/23_ota_onboarding.inc).
void deriveShortName(const char *longName, char *out, size_t outLen) {
    size_t o = 0;
    for (const char *p = longName; *p && o + 1 < outLen; ++p) {
        const unsigned char c = (unsigned char)*p;
        if (c > 0x20 && c < 0x7F) out[o++] = (char)c;
    }
    out[o] = '\0';
    if (o == 0) utf8util::copyTruncate(out, outLen, MY_SHORT_NAME);
}

// regionPickCount() and regionPickAt() (src/ui/23_ota_onboarding.inc).
std::vector<const RegionPlan *> regionChoices() {
    std::vector<const RegionPlan *> out;
    const bool licensed = lic::active();
    for (uint8_t i = 0; i < kRegionCount; i++) {
        if (regionSelectable(kRegions[i].code, licensed)) out.push_back(&kRegions[i]);
    }
    return out;
}

// kOnboardRoles (src/ui/23_ota_onboarding.inc), for setup and the Device Role
// row alike, and the one setup offers first.
const std::vector<Opt> kRoles = {
    {0, "Client"},
    {1, "Client (mute)"},
    {5, "Tracker"},
    {8, "Client (hidden)"},
#if UI_OFFER_CLIENT_BASE
    {12, "Client base"},
#endif
};
constexpr uint32_t kSetupRole = 1;   // CLIENT_MUTE

// The preset picker's list (src/ui/11_cfg_modals_system.inc), less the presets
// the region does not allow, which applyPresetParams() would only swap for its
// default.
std::vector<uint8_t> presetChoices() {
    std::vector<uint8_t> out;
    for (uint8_t p = 0; p < PRESET_COUNT; p++) {
        if (presetUsableOnThisRadio(p) && presetAllowedInRegion(s_cfg.region, p)) out.push_back(p);
    }
    return out;
}

std::string bandwidthLabel(uint16_t code) {
    const float khz = loraBwFromCode(code);
    char buf[16];
    if (khz == (float)(int)khz) snprintf(buf, sizeof(buf), "%d kHz", (int)khz);
    else snprintf(buf, sizeof(buf), "%.2f kHz", (double)khz);
    return buf;
}

// onWebCfgSaved() (src/ui/25_webcfg_time_touch.inc), less what is the LVGL
// UI's or the system's: the theme, font and backlight, the timezone, Wi-Fi and
// NTP. What the window cannot change but the web config can, the identity and
// GPS, is settingsstore::webSaved()'s. Its rescheduling of the mesh beacon is
// persistConfigToPrefs()'s here (meshBeaconConfigSaved()), and only when a
// beacon setting moved. False when the settings could not be written.
bool liveApply() {
    // Before the channels are saved and the radio retuned: a preset scan's
    // retune is not a setting.
    discoverystore::endScan();
#if !HAS_ENV_SENSOR_TELEMETRY
    s_cfg.telEnvEnabled = false;
#endif
    if (s_cfg.telDeviceIntervalS < 3600UL) s_cfg.telDeviceIntervalS = 3600UL;
    if (s_cfg.telEnvIntervalS < 3600UL) s_cfg.telEnvIntervalS = 3600UL;
    if (s_cfg.neighborInfoIntervalS < NEIGHBORINFO_MIN_INTERVAL_S) {
        s_cfg.neighborInfoIntervalS = NEIGHBORINFO_MIN_INTERVAL_S;
    }
    const bool saved = persistConfigToPrefs();
    syncPrimaryChannelName();
    applyPresetParams(s_cfg);
    persistChannelsToPrefs();
    myDeviceRole = s_cfg.deviceRole;
    recomputeChannelHashes();
    const bool debugMonitor = s_cfg.debugAcks || s_cfg.debugMessages || s_cfg.debugGps;
    s_cfg.debugAcks = debugMonitor;
    s_cfg.debugMessages = debugMonitor;
    s_cfg.debugGps = debugMonitor;
    debugSetFlags(debugMonitor, debugMonitor, debugMonitor);
    meshSetHopLimit(s_cfg.loraHopLimit);
    if (s_radioReady) {
        Radio.reconfigure(s_cfg.loraFreq, s_cfg.loraBw, s_cfg.loraSf, s_cfg.loraCr, s_cfg.loraPower);
    }
    return saved;
}

// cfgGenCustomModemChanged(): the custom values drive the radio only while
// Custom is in force; otherwise they are what turning it on starts from.
void customModemChanged() {
    if (!s_cfg.loraUsePreset) liveApply();
}

// The node name modal's save (src/ui/12_cfg_beacon_lang.inc): the mesh learns
// a name only from a NODEINFO, and the next one may be an hour away.
void namesChanged() {
    queueAnnounce();
    printf("[gtk] node name set to \"%s\" (%s); NODEINFO queued\n", s_cfg.nodeLong, s_cfg.nodeShort);
    corehost::NodeName self;
    self.id = s_myNodeId;
    self.longName = fixedString(s_cfg.nodeLong);
    self.shortName = fixedString(s_cfg.nodeShort);
    corehost::push(corehost::NodeChanged{std::move(self)});
}

const char *customModemNote() {
    return s_cfg.loraUsePreset ? "Used when Custom Modem is on" : nullptr;
}

const char *sharingNote() {
    return s_cfg.shareLocation ? nullptr : "Used when Share Location is on";
}

const char *fixedWhileLicensed() {
    return lic::active() ? "Fixed while licensed" : nullptr;
}

const char *setWhileLicensed() {
    return lic::active() ? "Set in Licensed Mode" : nullptr;
}

#if FEATURE_LICENSED_MODE
// What follows "CALL//" in the long name: the suffix licensed mode was entered
// with, read back as the device's Licensed mode screen reads it.
std::string licSuffixOf(const RhinoConfig &cfg) {
    const std::string call = fixedString(cfg.callSign);
    const std::string name = fixedString(cfg.nodeLong);
    if (call.empty() || name.compare(0, call.size() + 2, call + "//") != 0) return {};
    return name.substr(call.size() + 2);
}

// What turning licensed mode on uses, kept here until then: enterLicensedMode()
// is what saves them. Staged from the config, as the device's Licensed mode
// screen stages them.
struct LicStage {
    std::string call;
    std::string suffix;
    int         power = MESH_POWER;
};

LicStage &licStage() {
    static LicStage stage = [] {
        LicStage s;
        s.call = fixedString(s_cfg.callSign);
        s.suffix = licSuffixOf(s_cfg);
        s.power = std::clamp((int)s_cfg.loraPower, 1, (int)MESH_POWER);
        return s;
    }();
    return stage;
}

// The call sign shown: the config's while licensed, else the staged one.
std::string licCall() {
    return lic::active() ? fixedString(s_cfg.callSign) : licStage().call;
}

std::string licSuffix() {
    return lic::active() ? licSuffixOf(s_cfg) : licStage().suffix;
}

// The suffix's room after "CALL//", in bytes; composeLongName() cuts the rest.
size_t licSuffixRoom(const std::string &call) {
    return MESH_LONG_NAME_MAX_BYTES - 2 - call.size();
}
#endif

const char *neighborNote() {
    return s_cfg.neighborInfoEnabled ? nullptr : "Used when Neighborhood Info is on";
}

// cfgPosPrecLabelFor() (src/ui/09_cfg_modals_display.inc).
std::string precisionLabel(int i) {
    if (kPositionPrecisions[i].bits >= 32) return "Precise";
    return std::string("Within ") + kPositionPrecisions[i].label;
}

// The auto-favorite distances, in the units the device shows
// (cfgGenAutoFavOpts()).
const std::vector<Opt> &autoFavRanges() {
    static const std::vector<Opt> metric = {{250, "250 m"},   {500, "500 m"},   {1000, "1 km"},
                                            {2000, "2 km"},   {5000, "5 km"},   {10000, "10 km"}};
    static const std::vector<Opt> imperial = {{402, "1/4 mi"}, {805, "1/2 mi"}, {1609, "1 mi"},
                                              {3219, "2 mi"},  {8047, "5 mi"},  {16093, "10 mi"}};
    return s_cfg.displayUnits ? imperial : metric;
}

// A distance off that list, as web config, which takes any, shows it.
std::string autoFavRangeText(uint32_t m) {
    char buf[24];
    if (s_cfg.displayUnits) snprintf(buf, sizeof(buf), "%.2f mi", m / 1609.344);
    else snprintf(buf, sizeof(buf), "%.2f km", m / 1000.0);
    return buf;
}

// The server is the first found that carries one of this node's channels,
// and is kept until cleared (csc::Client::onAnnounce()).
const char *chatServerNodeNote() {
    if (lic::active()) return "Not used while licensed";
    if (s_cfg.chatServerMode == CHAT_SERVER_MODE_OFF) return "Used when Chat Server is on";
    if (!s_cfg.chatServerNodeId) return "None yet: the first one found is used";
    if (s_cfg.chatServerFlags & CHAT_SERVER_FLAG_MANUAL) return "Picked by hand; clear it to find another";
    return "The first one found; clear it to find another";
}

// The settings the beacon broadcast alone uses.
const char *beaconNote() {
    if (lic::active()) return "Not used while licensed";
    return s_cfg.meshBeaconBroadcast ? nullptr : "Used when Broadcast is on";
}

// The preset the beacon goes to (cfgCoerceMeshBeacon()).
uint8_t beaconTarget() {
    return s_cfg.meshBeaconTargetPreset < PRESET_COUNT ? s_cfg.meshBeaconTargetPreset : (uint8_t)PRESET_LONG_FAST;
}

// The Target Preset picker's (src/ui/12_cfg_beacon_lang.inc): every preset this
// radio can run, whatever the region.
std::vector<uint8_t> beaconTargets() {
    std::vector<uint8_t> out;
    for (uint8_t p = 0; p < PRESET_COUNT; p++) {
        if (presetUsableOnThisRadio(p)) out.push_back(p);
    }
    return out;
}

// meshBeaconStatus()'s HELD_PRESET: a preset whose bandwidth the region's band
// cannot hold.
const char *beaconTargetNote() {
    if (const char *note = beaconNote()) return note;
    const uint8_t target = beaconTarget();
    if (!presetUsableOnThisRadio(target) || meshBeaconTargetRunnable(target)) return nullptr;
    static std::string note;
    note = "Not available in " + fixedString(s_cfg.region) + ": none is sent";
    return note.c_str();
}

const char *beaconKeyNote() {
    if (const char *note = beaconNote()) return note;
    if (!s_cfg.meshBeaconOfferPsk) return nullptr;
    static std::string note;
    note = std::string("Anyone on ") + kPresets[beaconTarget()].channelName + " can join " +
           meshBeaconHomeChannelName();
    return note.c_str();
}

// A fix is copied over the fixed position (sampleGpsPosition() in
// src/core/core.cpp), so one typed in now would not last.
const char *fixedFromGps() {
    return gpsIsEnabled() && gpsHasFix() ? "From the GPS while it has a fix" : nullptr;
}

#if HAS_FILE_STORAGE
// Why a log that is on is writing nothing (wardriveLogNoteSighting()).
const char *wardriveNote() {
    if (!s_cfg.wardriveLogEnabled) return nullptr;
    if (!wardriveLogAvailable()) return "No storage to write to";
    if (wardriveLogIsFull()) return "The log is full";
    if (!gpsHasFix()) return "Waiting for a GPS fix";
    return nullptr;
}
#endif

// cfgGenMqttChanged(): the bridge drops its session and connects again with
// what was just set.
void mqttChanged() {
    if (s_cfg.mqttEnabled) mqttBridgeConfigChanged();
}

// What each policy drops: kSigPolicyDesc (src/ui/01_core.inc), but Balanced as
// 2.8.2 left it (src/sig_policy.h).
const char *sigPolicyNote() {
    switch (sigPolicyCoerce(s_cfg.packetSigPolicy)) {
    case SIG_POLICY_BALANCED: return "Unsigned packets are accepted, but cannot rename a node that signs";
    case SIG_POLICY_STRICT: return "Only signed packets are accepted, so 2.7 nodes go unheard";
    default: return "Unsigned packets are accepted";
    }
}

// channelName() (src/ui/26_header_channels.inc).
std::string slotName(int slot) {
    const ChannelKey &ck = CHANNEL_KEYS[slot];
    const char *nm = ck.name_buf[0] ? ck.name_buf : ck.name;
    return nm ? std::string(nm, strnlen(nm, sizeof(ck.name_buf))) : std::string();
}

std::vector<uint8_t> slotKey(int slot) {
    const ChannelKey &ck = CHANNEL_KEYS[slot];
    return std::vector<uint8_t>(ck.key, ck.key + std::min<size_t>(ck.keyLen, sizeof(ck.key)));
}

// What the primary channel is called while nobody has named it
// (syncPrimaryChannelName()).
std::string primaryDefaultName() {
    const uint8_t pi = s_cfg.modemPreset < PRESET_COUNT ? s_cfg.modemPreset : 0;
    return s_cfg.loraUsePreset ? kPresets[pi].channelName : CUSTOM_CHANNEL_NAME;
}

ChannelSetting channelSetting(int slot) {
    const ChannelKey &ck = CHANNEL_KEYS[slot];
    ChannelSetting c;
    c.slot = slot;
    c.name = slotName(slot);
    c.enabled = slot == 0 || ck.role != 2;
    char key[48];
    base64Encode(ck.key, std::min<size_t>(ck.keyLen, sizeof(ck.key)), key);
    c.key = key;
    c.aead = channelUsesAead(ck);
    c.shareLocation = ck.shareLocation;
    c.hopLimit = chanHopLimitSet(ck.hopLimitPlus1) ? chanHopLimitGet(ck.hopLimitPlus1) : -1;
    c.uplink = ck.uplinkEnabled;
    c.downlink = ck.downlinkEnabled;
    return c;
}

ChannelSettingsChanged channelSettings() {
    ChannelSettingsChanged out;
    for (int i = 0; i < MESH_CHANNELS; i++) out.channels.push_back(channelSetting(i));
    out.hopLimit = s_cfg.loraHopLimit;
    out.primaryName = primaryDefaultName();
    out.nameSetsFrequency = !s_cfg.loraUsePreset && s_cfg.loraCustomSlot == 0;   // applyPresetParams()
    out.sharingLocation = s_cfg.shareLocation;
    out.mqtt = s_cfg.mqttEnabled;
    out.licensed = lic::active();
    return out;
}

// A slot's row on the Channels page: its name, how it is encrypted, and what
// else it does that is not the default.
void describeChannel(int slot, Setting &s) {
    const ChannelKey &ck = CHANNEL_KEYS[slot];
    const std::string name = slotName(slot);
    if (!name.empty()) s.title = name;
    else s.title = slot == 0 ? primaryDefaultName() : "Channel " + std::to_string(slot);
    if (slot > 0 && name.empty()) {
        s.value = "Unused";
        return;
    }
    if (slot > 0 && ck.role == 2) {
        s.value = "Disabled";
        return;
    }
    const std::string label = corehost::channelKeyLabel(slotKey(slot));
    s.value = label == "None" ? "No encryption" : label;
    std::vector<std::string> facts;
    if (channelUsesAead(ck)) facts.push_back("AEAD");
    if (chanHopLimitSet(ck.hopLimitPlus1)) {
        facts.push_back("Hop limit " + std::to_string(chanHopLimitGet(ck.hopLimitPlus1)));
    }
    // Each needs its switch in the settings too.
    if (s_cfg.shareLocation && ck.shareLocation) facts.push_back("Shares location");
    if (s_cfg.mqttEnabled && ck.uplinkEnabled) facts.push_back("MQTT uplink");
    if (s_cfg.mqttEnabled && ck.downlinkEnabled) facts.push_back("MQTT downlink");
    for (size_t i = 0; i < facts.size(); i++) s.subtitle += (i ? " · " : "") + facts[i];
}

// chanEditSave() (src/ui/10_cfg_channels.inc), with what only web config sets
// there besides: whether the slot is on, and its MQTT traffic. Empty, or why
// not.
std::string storeChannel(const ChannelSetting &c) {
    if (c.slot < 0 || c.slot >= MESH_CHANNELS) return "There is no such channel";
    const std::string name = trimmed(c.name);
    if (name.size() > corehost::kChannelNameMaxBytes) return "Too long: a channel name holds 11 bytes";
    const bool licensed = lic::active();
    std::vector<uint8_t> key;
    if (!licensed && !corehost::decodeChannelKey(c.key, key)) return "Not a key: enter base64, of up to 32 bytes";
    if (c.hopLimit < -1 || c.hopLimit > 7) return "Enter a hop limit of 0 to 7";
    // licStripChannels() would only turn it off again at the next start.
    if (licensed && c.slot > 0 && c.enabled && !strcasecmp(name.c_str(), "admin")) {
        return "A channel named admin stays off while licensed";
    }

    ChannelKey &ck = CHANNEL_KEYS[c.slot];
    const ChannelKey before = ck;
    const std::string nameBefore = slotName(c.slot);

    memset(ck.name_buf, 0, sizeof(ck.name_buf));
    memcpy(ck.name_buf, name.data(), name.size());
    ck.name = ck.name_buf;
    // Licensed: saved keyless, whatever was entered. Otherwise no key is
    // stored as the editor's None, the one byte 0.
    memset(ck.key, 0, sizeof(ck.key));
    ck.keyLen = 0;
    if (!licensed) {
        if (key.empty()) key.push_back(0x00);
        memcpy(ck.key, key.data(), key.size());
        ck.keyLen = (uint8_t)key.size();
    }
    // The primary is always on; a secondary turned back on is a secondary.
    if (c.slot > 0) {
        if (!c.enabled) ck.role = 2;
        else if (ck.role == 2) ck.role = 1;
    }
    ck.shareLocation = c.shareLocation;
    ck.hopLimitPlus1 = c.hopLimit < 0 ? 0 : chanHopLimitMake((uint8_t)c.hopLimit);
    ck.uplinkEnabled = c.uplink;
    ck.downlinkEnabled = c.downlink;
    // Cleared without a key, as Meshtastic's fixupChannel() does.
    ck.useAead = c.aead;
    if (!channelUsesAead(ck)) ck.useAead = false;

    const bool renamed = slotName(c.slot) != nameBefore;
    if (!renamed && ck.keyLen == before.keyLen && !memcmp(ck.key, before.key, sizeof(ck.key)) &&
        ck.role == before.role && ck.shareLocation == before.shareLocation &&
        ck.hopLimitPlus1 == before.hopLimitPlus1 && ck.uplinkEnabled == before.uplinkEnabled &&
        ck.downlinkEnabled == before.downlinkEnabled && ck.useAead == before.useAead) {
        return {};
    }
    if (c.slot == 0 && renamed) {
        // A blank name goes back to the preset's, and a custom modem's
        // frequency can follow the name: onWebCfgSaved()'s work.
        liveApply();
    } else {
        discoverystore::endScan();   // channel 0's name is a scan's to put back
        recomputeChannelHashes();
        persistChannelsToPrefs();
    }
    // Channel::name is bound once, in ChannelMgr::init().
    Channels.get(c.slot).name = ck.name;
    printf("[gtk] channel %d saved as \"%s\"\n", c.slot, slotName(c.slot).c_str());
    return {};
}

// sdRmDirRecursive() (src/ui/17_nodes_actions.inc), which is the LVGL app's.
void removeTree(const std::string &path) {
    File dir = storageFs().open(path.c_str());
    if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        storageFs().remove(path.c_str());
        return;
    }
    for (File child = dir.openNextFile(); child; child = dir.openNextFile()) {
        const std::string name = child.name();
        const bool isDir = child.isDirectory();
        child.close();
        const std::string childPath = !name.empty() && name[0] == '/' ? name : path + "/" + name;
        if (isDir) removeTree(childPath);
        else storageFs().remove(childPath.c_str());
    }
    dir.close();
    storageFs().rmdir(path.c_str());
}

// clearNodeDbOnSd() (src/ui/17_nodes_actions.inc): the whole-list node files
// older versions kept, and the archive of dropped nodes if asked. True if the
// archive was cleared.
bool clearNodeFiles(bool archive) {
    if (!sdBegin()) return false;
    const bool archiveCleared = archive && nodeArchiveClear();
    for (const char *path : {"/camillia/nodes.db", "/camillia/nodes.bin", "/camillia/nodes.json",
                             "/camillia/node_db.bin", "/camillia/node_db.json"}) {
        if (storageFs().exists(path)) storageFs().remove(path);
    }
    if (storageFs().exists("/camillia/nodes")) removeTree("/camillia/nodes");
    return archiveCleared;
}

// CFG_ACTION_FACTORY_RESET (src/ui/22_cfg_actions.inc): every message, node
// and setting, and the keys with them.
[[noreturn]] void factoryReset() {
    printf("[gtk] Factory Reset: erasing everything, then restarting\n");
    Channels.clearAllMessages(true);
    DMs.clearAll(true);
    Nodes.clearPersisted();
    clearNodeFiles(true);
    if (sdBegin()) removeTree("/camillia/dms");
    // Before the erase, unlike the LVGL app: what is waiting to be saved is
    // then erased with the rest, where saved after it would bring a setting
    // back.
    flushPersistentState();
    cfgFactoryEraseNvs();
    czeroRestart();
}

// cfgImportFrom()'s kCfgImportMaxBytes (src/config_io.cpp): the most a config
// file holds.
constexpr size_t kConfigMaxBytes = 32 * 1024;

// What a restart leaves to be said once Camillia is back (leaveNotice()):
// Preferences, which is written at once.
constexpr const char *kNoticeNs = "camillia-gtk";
constexpr const char *kNoticeKey = "notice";
constexpr const char *kNoticeWarnKey = "noticeWarn";
// Desktop notifications, kept there too, out of the config the LVGL apps
// share and of the files it is exported to.
constexpr const char *kNotifyKey = "notify";
int s_notify = -1;   // -1: not read yet

void setNotifications(bool on) {
    Preferences prefs;
    if (prefs.begin(kNoticeNs, false)) {
        prefs.putBool(kNotifyKey, on);
        prefs.end();
    }
    s_notify = on ? 1 : 0;
}

std::string s_exportedTo;   // the file last exported to
std::string s_fileError;    // why a file was not exported or imported

// A path as people write it: ~ for the home folder.
std::string shownPath(const std::string &path) {
    const char  *home = getenv("HOME");
    const size_t n = home ? strlen(home) : 0;
    if (n > 1 && path.compare(0, n, home) == 0 && (path.size() == n || path[n] == '/')) return "~" + path.substr(n);
    return path;
}

std::string baseName(const std::string &path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

const char *fileError(const std::string &why) {
    s_fileError = why;
    return s_fileError.c_str();
}

const char *fileError(const char *what, int err) {
    return fileError(std::string(what) + ": " + strerror(err));
}

// cfgExportAs() (src/config_io.cpp) to a file of the user's, not to one of
// the backups /camillia keeps: written beside it, then renamed over it, so
// it is never left half written. Readable by its owner alone, as mkstemp()
// makes it: it holds this node's private key and the channel keys.
const char *exportConfig(const std::string &path) {
    String yaml;
    if (!yaml.reserve(8192)) return fileError("Not exported: out of memory");
    cfgToYaml(s_cfg, yaml);
    std::string tmp = path + ".XXXXXX";
    const int fd = mkstemp(&tmp[0]);
    if (fd < 0) return fileError("Not exported", errno);
    const char *p = yaml.c_str();
    size_t left = yaml.length();
    int err = 0;
    while (left > 0 && !err) {
        const ssize_t n = write(fd, p, left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            err = n < 0 ? errno : EIO;
        } else {
            p += n;
            left -= (size_t)n;
        }
    }
    if (!err && fsync(fd) != 0) err = errno;
    if (close(fd) != 0 && !err) err = errno;
    if (!err && rename(tmp.c_str(), path.c_str()) != 0) err = errno;
    if (err) {
        unlink(tmp.c_str());
        return fileError("Not exported", err);
    }
    s_exportedTo = path;
    printf("[gtk] config exported to %s (%u bytes)\n", path.c_str(), (unsigned)yaml.length());
    return nullptr;
}

// The file, as cfgImportFrom() reads a backup: refused when empty or bigger
// than a config file is, and, as a file picked from anywhere can be, when not
// a file or not text.
const char *readConfigFile(const std::string &path, std::string &out) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return fileError("Not imported", errno);
    const char *why = nullptr;
    struct stat st;
    if (fstat(fd, &st) != 0) why = fileError("Not imported", errno);
    else if (!S_ISREG(st.st_mode)) why = fileError("Not a file");
    else if ((uint64_t)st.st_size > kConfigMaxBytes) why = fileError("Too big for a config file");
    if (!why) {
        out.resize((size_t)st.st_size);
        size_t got = 0;
        while (got < out.size()) {
            const ssize_t n = read(fd, &out[got], out.size() - got);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) why = fileError("Not imported", errno);
            if (n <= 0) break;
            got += (size_t)n;
        }
        out.resize(got);   // shorter now than when it was looked at
        if (!why && out.empty()) why = fileError("The file is empty");
        else if (!why && out.find('\0') != std::string::npos) why = fileError("Not a config file");
    }
    close(fd);
    return why;
}

// cfgImportNamed() (src/ui/22_cfg_actions.inc) for a file of the user's:
// imported, saved, and Camillia restarted into it, what it has to say left
// for once it is back. Returns only to say why not, nothing changed.
const char *importConfig(const std::string &path) {
    std::string text;
    if (const char *why = readConfigFile(path, text)) return why;
    if (!cfgImportFromBuf(text.c_str(), text.size(), s_cfg)) return fileError("The file is empty or cut short");
#if FEATURE_LICENSED_MODE
    // Licensed now, or by the imported config: its channels come in keyless,
    // stripped before liveApply() saves them.
    const bool licKeysStripped = (lic::active() || s_cfg.licensedMode) && licStripChannelsForImport();
#else
    const bool licKeysStripped = false;
#endif
    liveApply();
    persistImportedIdentityKeys("gtk");
    std::string notice = "Settings imported from " + baseName(path) + ".";
    if (licKeysStripped) notice += " Licensed mode: channels imported without their keys.";
    const char *warning = cfgImportWarning();
    if (warning) notice += std::string(" ") + warning + ".";
    settingsstore::leaveNotice(notice, licKeysStripped || warning != nullptr);
    printf("[gtk] config imported from %s: restarting\n", path.c_str());
    flushPersistentState();
    czeroRestart();
}

std::vector<Row> buildTable() {
    Table t;

    t.page("Radio & Identity");
    t.group("Identity");
    t.text(kLongName, "Long Name", "What other nodes call this one", MESH_LONG_NAME_MAX_BYTES,
           [] { return fixedString(s_cfg.nodeLong); },
           [](const std::string &in) -> const char * {
               const std::string name = trimmed(in);
               if (name.empty()) return "Long name cannot be empty";
               utf8util::copyTruncate(s_cfg.nodeLong, MESH_LONG_NAME_MAX_BYTES + 1, name.c_str());
               return nullptr;
           })
        .disabledWhen(setWhileLicensed)   // CALL//suffix
        .then(namesChanged);
    t.text(kShortName, "Short Name", "Shown where the long name does not fit", sizeof(s_cfg.nodeShort) - 1,
           [] { return fixedString(s_cfg.nodeShort); },
           [](const std::string &in) -> const char * {
               const std::string name = trimmed(in);
               if (name.empty()) deriveShortName(s_cfg.nodeLong, s_cfg.nodeShort, sizeof(s_cfg.nodeShort));
               else utf8util::copyTruncate(s_cfg.nodeShort, sizeof(s_cfg.nodeShort), name.c_str());
               return nullptr;
           })
        .placeholder("From the long name")
        .then(namesChanged);
    t.info(kNodeId, "Node ID", "This node's address on the mesh", [] { return nodeIdText(s_myNodeId); });

    t.group("Radio");
    t.choice(kRegion, "Region", "Where the radio is used, which sets its band",
             [](Setting &s) {
                 for (const RegionPlan *r : regionChoices()) {
                     if (!strcasecmp(r->code, s_cfg.region)) s.index = (int)s.options.size();
                     s.options.push_back(r->code);
                 }
                 if (s.index < 0) s.value = s_cfg.region[0] ? fixedString(s_cfg.region) : "Unset";
             },
             [](int idx) -> const char * {
                 utf8util::copyTruncate(s_cfg.region, sizeof(s_cfg.region), regionChoices()[idx]->code);
                 applyPresetParams(s_cfg);   // the frequency and slot follow the region
                 return nullptr;
             })
        .restart();
    t.choice(kPreset, "Modem Preset", "The same as the other nodes on the mesh",
             [](Setting &s) {
                 for (uint8_t p : presetChoices()) {
                     if (s_cfg.loraUsePreset && s_cfg.modemPreset == p) s.index = (int)s.options.size();
                     s.options.push_back(kPresets[p].name);
                 }
                 if (s.index >= 0) return;
                 s.value = s_cfg.loraUsePreset && s_cfg.modemPreset < PRESET_COUNT ? kPresets[s_cfg.modemPreset].name
                                                                                   : "Custom";
             },
             [](int idx) -> const char * {
                 // Picking a preset is also how Custom is left (cfgPresetCommit()).
                 s_cfg.modemPreset = presetChoices()[idx];
                 s_cfg.loraUsePreset = true;
                 applyPresetParams(s_cfg);
                 return nullptr;
             })
        .restart();
    // Under the preset, as on the LVGL Config screen: the other way to pick
    // one, with the region and channels a local mesh uses.
    t.opener(kCommunityPreset, Setting::Opens::CommunityPreset, -1, "Choose…", [](Setting &s) {
        s.title = "Community Preset";
        s.subtitle = "The region, radio, channels and MQTT a local mesh uses";
    });
    // Licensed mode owns the power level while it is on.
    t.range(kTxPower, "TX Power", nullptr, 1, MESH_POWER, [](int v) { return std::to_string(v) + " dBm"; },
            [] { return (int)s_cfg.loraPower; }, [](int v) { s_cfg.loraPower = (uint8_t)v; })
        .live()
        .disabledWhen(setWhileLicensed);
    t.range(kHopLimit, "Hop Limit", "How many times this node's messages may be relayed", 1, 7,
            [](int v) { return std::to_string(v); }, [] { return (int)s_cfg.loraHopLimit; },
            [](int v) { s_cfg.loraHopLimit = (uint8_t)v; })
        .live();
    t.list(kRole, "Device Role", "How this node takes part in the mesh", kRoles,
           [] { return (uint32_t)s_cfg.deviceRole; },
           [](uint32_t v) { s_cfg.deviceRole = cfgCoerceDeviceRole((uint8_t)v); })
        .live();
    // Only read when the radio is brought up.
    t.toggle(kRxBoost, "RX Boosted Gain", "Better reception, for a little more power",
             [] { return s_cfg.loraRxBoostedGain; }, [](bool on) { s_cfg.loraRxBoostedGain = on; })
        .restart();

    t.group("Custom Modem");
    // Leaving or entering Custom changes what the radio and the primary
    // channel's slot are, which the preset row restarts for too.
    t.toggle(kCustomModem, "Custom Modem", "The settings below instead of a preset",
             [] { return !s_cfg.loraUsePreset; },
             [](bool on) {
                 s_cfg.loraUsePreset = !on;
                 applyPresetParams(s_cfg);
             })
        .restart();
    t.choice(kCustomBw, "Bandwidth", nullptr,
             [](Setting &s) {
                 const uint16_t cur = loraCoerceBwCode(s_cfg.loraCustomBwKhz);
                 for (uint8_t i = 0; i < kBwCodeCount; i++) {
                     if (kBwCodes[i] == cur) s.index = i;
                     s.options.push_back(bandwidthLabel(kBwCodes[i]));
                 }
                 if (s.index < 0) s.value = bandwidthLabel(cur);
             },
             [](int idx) -> const char * {
                 s_cfg.loraCustomBwKhz = kBwCodes[idx];
                 return nullptr;
             })
        .withNote(customModemNote)
        .then(customModemChanged);
    t.list(kCustomSf, "Spreading Factor", nullptr,
           {{7, "SF7"}, {8, "SF8"}, {9, "SF9"}, {10, "SF10"}, {11, "SF11"}, {12, "SF12"}},
           [] { return (uint32_t)s_cfg.loraCustomSf; }, [](uint32_t v) { s_cfg.loraCustomSf = (uint8_t)v; })
        .withNote(customModemNote)
        .then(customModemChanged);
    t.list(kCustomCr, "Coding Rate", nullptr, {{5, "4/5"}, {6, "4/6"}, {7, "4/7"}, {8, "4/8"}},
           [] { return (uint32_t)s_cfg.loraCustomCr; }, [](uint32_t v) { s_cfg.loraCustomCr = (uint8_t)v; })
        .withNote(customModemNote)
        .then(customModemChanged);
    t.text(kCustomSlot, "Frequency Slot", "0 picks one from the channel name", 3,
           [] { return std::to_string((unsigned)s_cfg.loraCustomSlot); },
           [](const std::string &in) -> const char * {
               long v = 0;
               if (!parseLong(trimmed(in), 0, 255, v)) return "Enter 0 (auto) to 255";
               s_cfg.loraCustomSlot = (uint8_t)v;
               return nullptr;
           })
        .withNote(customModemNote)
        .then(customModemChanged);

    t.group("Node ID");
    t.toggle(kIdFromKey, "Node ID from Key", "Other nodes see a new node", [] { return s_cfg.nodeIdFromPubKey; },
             [](bool on) { s_cfg.nodeIdFromPubKey = on; })
        .restart();
    t.text(kIdOverride, "Node ID Override", "A fixed node ID instead of the derived one", 11,
           [] { return s_cfg.nodeIdOverride ? nodeIdText(s_cfg.nodeIdOverride) : std::string(); },
           [](const std::string &raw) -> const char * {
               const std::string in = trimmed(raw);
               const uint32_t id = parseNodeIdText(in.c_str());
               // Blank, "none" or 0 is off; anything else must name a node.
               const bool blank = in.empty() || !strcasecmp(in.c_str(), "none") || in == "0";
               if (!blank && (id == 0 || id == 0xFFFFFFFFUL)) return "Enter a node ID like !1a2b3c4d, or blank for off";
               s_cfg.nodeIdOverride = blank ? 0 : id;
               return nullptr;
           })
        .placeholder("Off")
        .restart()
        .warn("This replaces this node's ID. Every other node will see a new node, and existing direct "
              "messages and favorites stay with the old ID. Two nodes with the same ID disrupt each other "
              "on the mesh.");

    // Read per packet (processMeshPacket()), so it needs no restart.
    t.group("Security");
    t.list(kSigPolicy, "Signed Packets", nullptr,
           {{SIG_POLICY_COMPATIBLE, "Compatible"}, {SIG_POLICY_BALANCED, "Balanced"}, {SIG_POLICY_STRICT, "Strict"}},
           [] { return (uint32_t)sigPolicyCoerce(s_cfg.packetSigPolicy); },
           [](uint32_t v) { s_cfg.packetSigPolicy = (uint8_t)v; })
        .withNote(sigPolicyNote)
        .then([] { meshSetSignPolicy(s_cfg.packetSigPolicy); });

#if FEATURE_LICENSED_MODE
    // The device's Licensed mode screen (src/ui/12_cfg_beacon_lang.inc), in its
    // order. While licensed mode is off, the call sign, suffix and power wait
    // for it to be turned on. While it is on they are the config's, changed as
    // the web config changes them: the suffix and power at once, and the call
    // sign by entering licensed mode again under the new one.
    t.group("Licensed (Ham) Mode");
    t.text(kLicCall, "Call Sign", "Your amateur radio call sign", lic::kCallSignMax, licCall,
           [](const std::string &in) -> const char * {
               const std::string typed = trimmed(in);
               if (typed.empty() && !lic::active()) {
                   licStage().call.clear();
                   return nullptr;
               }
               char call[lic::kCallSignMax + 1];
               if (!lic::normalizeCallSign(typed.c_str(), call, sizeof(call))) {
                   return "Enter a call sign of 1 to 15 letters, digits or /";
               }
               if (!lic::active()) {
                   licStage().call = call;
                   return nullptr;
               }
               if (fixedString(s_cfg.callSign) == call) return nullptr;
               static char err[96];
               enterLicensedMode(call, licSuffixOf(s_cfg).c_str(), s_cfg.loraPower, err, sizeof(err));
               return err[0] ? err : "Invalid call sign";
           })
        .placeholder("None")
        .withNote([]() -> const char * {
            return lic::isNoCall(licCall().c_str()) ? "A test call sign: nothing is transmitted under it" : nullptr;
        })
        .asking([](Setting &s) { s.restarts = lic::active(); });
    t.text(kLicSuffix, "Long Name Suffix", "The long name becomes CALL//suffix", MESH_LONG_NAME_MAX_BYTES - 3,
           licSuffix,
           [](const std::string &in) -> const char * {
               const std::string suffix = trimmed(in);
               const std::string call = licCall();
               if (!call.empty() && suffix.size() > licSuffixRoom(call)) {
                   static char err[96];
                   snprintf(err, sizeof(err), "Too long: %zu bytes, and after %s// the long name has room for %zu",
                            suffix.size(), call.c_str(), licSuffixRoom(call));
                   return err;
               }
               if (!lic::active()) {
                   licStage().suffix = suffix;
                   return nullptr;
               }
               lic::composeLongName(s_cfg.callSign, suffix.c_str(), s_cfg.nodeLong, MESH_LONG_NAME_MAX_BYTES + 1);
               return nullptr;
           })
        .placeholder("None")
        // A call sign staged after the suffix can leave it no room.
        .withNote([]() -> const char * {
            static char note[96];
            const std::string call = licCall();
            if (call.empty() || licSuffix().size() <= licSuffixRoom(call)) return nullptr;
            snprintf(note, sizeof(note), "Cut to %zu bytes: that is the room after %s//", licSuffixRoom(call),
                     call.c_str());
            return note;
        })
        .then(namesChanged);
    t.range(kLicPower, "TX Power", "Used while licensed, in place of Radio's", 1, MESH_POWER,
            [](int v) { return std::to_string(v) + " dBm"; },
            [] { return lic::active() ? (int)s_cfg.loraPower : licStage().power; },
            [](int v) {
                if (lic::active()) s_cfg.loraPower = (uint8_t)v;
                else licStage().power = v;
            })
        .live();
    // enterLicensedMode() and exitLicensedMode() save and restart, and return
    // only to refuse.
    t.refusableToggle(kLicMode, "Licensed Mode", "Amateur radio under your own call sign", [] { return lic::active(); },
                      [](bool on) -> const char * {
                          if (on == lic::active()) return nullptr;
                          if (!on) {
                              exitLicensedMode();
                              return nullptr;
                          }
                          const LicStage &stage = licStage();
                          static char err[96];
                          if (enterLicensedMode(stage.call.c_str(), stage.suffix.c_str(), (uint8_t)stage.power, err,
                                                sizeof(err))) {
                              return nullptr;
                          }
                          return err[0] ? err : "Invalid call sign";
                      })
        .restart()
        .asking([](Setting &s) {
            // The device's confirmations, less their reboot, which the window adds.
            if (!lic::active()) {
                s.warning = "Every channel's key will be removed. Encrypted DMs, remote admin and relaying for "
                            "unlicensed nodes will stop. You must hold an amateur licence for the band you use. "
                            "Camillia does not verify your licence.";
                return;
            }
            s.warning = "Channel keys will not come back.";
            const RegionPlan *r = regionPlan(s_cfg.region);
            if (r && r->licensedOnly) {
                s.warning += " Region will change to " MY_REGION " and transmit stays off until you resume.";
            }
        })
        .disabledWhen([]() -> const char * {
            return !lic::active() && licStage().call.empty() ? "Enter a call sign first" : nullptr;
        });
    // Held since licensed mode was left on a ham band (exitLicensedMode()).
    t.action(kLicResume, "Transmit", "Stopped when Camillia left an amateur band", "Resume",
             [] { return std::string(); },
             []() -> const char * {
                 resumeTxAfterLicensedExit();
                 return nullptr;
             })
        .shownWhen([] { return s_cfg.licTxHold; });
#endif

    t.page("Channels");
    for (int slot = 0; slot < MESH_CHANNELS; slot++) {
        if (slot < 2) t.group(slot == 0 ? "Primary" : "Secondary");
        t.opener(kChannel0 + slot, Setting::Opens::Channel, slot, "Edit",
                 [slot](Setting &s) { describeChannel(slot, s); });
    }

    t.page("Location");
    t.group("Sharing");
    t.toggle(kShareLocation, "Share Location", "Sends this node's position on the mesh",
             [] { return s_cfg.shareLocation; }, [](bool on) { s_cfg.shareLocation = on; });
    t.choice(kPrecision, "Location Precision", "How exact the position sent is",
             [](Setting &s) {
                 const uint8_t cur = positionPrecisionCoerce(s_cfg.positionPrecision);
                 for (int i = 0; i < kPositionPrecisionCount; i++) {
                     if (kPositionPrecisions[i].bits == cur) s.index = i;
                     s.options.push_back(precisionLabel(i));
                 }
             },
             [](int idx) -> const char * {
                 s_cfg.positionPrecision = positionPrecisionCoerce(kPositionPrecisions[idx].bits);
                 return nullptr;
             })
        .withNote(sharingNote);
    t.list(kPosInterval, "Position Broadcast", "How often the position is sent",
           {{300, "5 min"},
            {600, "10 min"},
            {900, "15 min"},
            {1800, "30 min"},
            {3600, "1 hour"},
            {7200, "2 hours"},
            {21600, "6 hours"},
            {43200, "12 hours"},
            {86400, "24 hours"}},
           [] { return s_cfg.posIntervalS; }, [](uint32_t v) { s_cfg.posIntervalS = v; })
        .withNote(sharingNote);

    t.group("Fixed Position");
    t.text(kFixedLat, "Latitude", "Sent while there is no GPS fix", 12, [] { return degreesText(s_cfg.latI); },
           [](const std::string &in) -> const char * {
               int32_t v = 0;
               if (!parseDegrees(trimmed(in), 90.0, v)) return "Enter -90 to 90";
               s_cfg.latI = v;
               return nullptr;
           })
        .withNote(sharingNote)
        .disabledWhen(fixedFromGps);
    t.text(kFixedLon, "Longitude", nullptr, 13, [] { return degreesText(s_cfg.lonI); },
           [](const std::string &in) -> const char * {
               int32_t v = 0;
               if (!parseDegrees(trimmed(in), 180.0, v)) return "Enter -180 to 180";
               s_cfg.lonI = v;
               return nullptr;
           })
        .withNote(sharingNote)
        .disabledWhen(fixedFromGps);
    t.text(kFixedAlt, "Altitude (m)", nullptr, 6, [] { return std::to_string((int)s_cfg.alt); },
           [](const std::string &in) -> const char * {
               long v = 0;
               if (!parseLong(trimmed(in), -500, 20000, v)) return "Enter -500 to 20000";
               s_cfg.alt = (int32_t)v;
               return nullptr;
           })
        .withNote(sharingNote)
        .disabledWhen(fixedFromGps);

#if HAS_FILE_STORAGE
    // core::service() hands the flag to wardrive_log each pass.
    t.group("Wardriving");
    t.toggle(kWardrive, "Wardriving", "Logs each node heard, and where this node was",
             [] { return s_cfg.wardriveLogEnabled; }, [](bool on) { s_cfg.wardriveLogEnabled = on; })
        .withNote(wardriveNote)
        .disabledWhen([]() -> const char * {
            return !s_cfg.wardriveLogEnabled && !wardriveLogAvailable() ? "No storage to write to" : nullptr;
        });
#endif

    t.page("Mesh Services");
    t.group("Mesh");
    // Licensed mode pins these to Local only and the station-ID interval.
    t.list(kRebroadcast, "Rebroadcast", "What this node relays for others",
           {{0, "All"}, {1, "All, skip decoding"}, {2, "Local only"}, {3, "Known only"}, {4, "Core apps only"}},
           [] { return (uint32_t)s_cfg.rebroadcastMode; }, [](uint32_t v) { s_cfg.rebroadcastMode = (uint8_t)v; })
        .disabledWhen(fixedWhileLicensed);
    t.list(kNodeInfo, "NodeInfo Broadcast", "How often this node announces itself",
           {{900, "15 min"},
            {1800, "30 min"},
            {3600, "1 hour"},
            {10800, "3 hours"},
            {21600, "6 hours"},
            {43200, "12 hours"},
            {86400, "24 hours"}},
           [] { return s_cfg.nodeInfoIntervalS; }, [](uint32_t v) { s_cfg.nodeInfoIntervalS = v; })
        .disabledWhen(fixedWhileLicensed);

    t.group("Telemetry");
    t.toggle(kTelDevice, "Device Telemetry", "Sends battery and airtime readings",
             [] { return s_cfg.telDeviceEnabled; }, [](bool on) { s_cfg.telDeviceEnabled = on; });
    // One interval for both kinds, as in web config.
    t.list(kTelInterval, "Interval", nullptr,
           {{3600, "1 hour"}, {7200, "2 hours"}, {10800, "3 hours"}, {21600, "6 hours"}, {43200, "12 hours"},
            {86400, "24 hours"}},
           [] { return s_cfg.telDeviceIntervalS; },
           [](uint32_t v) {
               s_cfg.telDeviceIntervalS = v;
               s_cfg.telEnvIntervalS = v;
           })
        .withNote([]() -> const char * {
            return s_cfg.telDeviceEnabled ? nullptr : "Used when Device Telemetry is on";
        });

    // Sent only while both toggles are on (announce.cpp).
    t.group("Neighborhood Info");
    t.toggle(kNeighbor, "Neighborhood Info", "Tells the mesh which nodes this one hears directly",
             [] { return s_cfg.neighborInfoEnabled; }, [](bool on) { s_cfg.neighborInfoEnabled = on; })
        .withNote([]() -> const char * {
            return s_cfg.neighborInfoEnabled && !s_cfg.neighborInfoOverLora ? "Sends nothing while Over LoRa is off"
                                                                            : nullptr;
        })
        .then([] {
            if (s_cfg.neighborInfoEnabled) scheduleNeighborInfoNow();
        });
    t.list(kNeighborInterval, "Interval", nullptr,
           {{14400, "4 hours"}, {21600, "6 hours"}, {43200, "12 hours"}, {86400, "24 hours"}},
           [] { return s_cfg.neighborInfoIntervalS; }, [](uint32_t v) { s_cfg.neighborInfoIntervalS = v; })
        .withNote(neighborNote);
    t.toggle(kNeighborLora, "Over LoRa", nullptr, [] { return s_cfg.neighborInfoOverLora; },
             [](bool on) { s_cfg.neighborInfoOverLora = on; })
        .withNote(neighborNote);

    t.group("Chat Server");
    t.list(kChatServer, "Chat Server", "Replays channel messages missed while away",
           {{CHAT_SERVER_MODE_OFF, "Off"}, {CHAT_SERVER_MODE_AUTO, "Automatic"}, {CHAT_SERVER_MODE_MANUAL, "Manual only"}},
           [] { return (uint32_t)s_cfg.chatServerMode; }, [](uint32_t v) { s_cfg.chatServerMode = (uint8_t)v; })
        .disabledWhen([]() -> const char * { return lic::active() ? "Off while licensed" : nullptr; })
        .then(chatServerModeChanged);
    t.action(kChatServerNode, "Server Node", nullptr, "Clear",
             [] { return s_cfg.chatServerNodeId ? nodeLabel(s_cfg.chatServerNodeId) : std::string(); },
             []() -> const char * {
                 chatServerClear();
                 return nullptr;
             })
        .withNote(chatServerNodeNote)
        .disabledWhen([]() -> const char * { return s_cfg.chatServerNodeId ? nullptr : ""; });

    t.group("Auto-Favorite");
    t.toggle(kAutoFav, "Auto-Favorite Nearby", "Favorites nodes within range of this one",
             [] { return s_cfg.autoFavoriteEnabled; }, [](bool on) { s_cfg.autoFavoriteEnabled = on; });
    t.choice(kAutoFavRange, "Range", nullptr,
             [](Setting &s) {
                 for (const Opt &o : autoFavRanges()) {
                     if (o.value == s_cfg.autoFavoriteRangeM) s.index = (int)s.options.size();
                     s.options.push_back(o.label);
                 }
                 if (s.index < 0) s.value = autoFavRangeText(s_cfg.autoFavoriteRangeM);
             },
             [](int idx) -> const char * {
                 s_cfg.autoFavoriteRangeM = autoFavRanges()[idx].value;
                 return nullptr;
             })
        .withNote([]() -> const char * {
            return s_cfg.autoFavoriteEnabled ? nullptr : "Used when Auto-Favorite Nearby is on";
        });

    // The LVGL Mesh Beacons settings (src/ui/12_cfg_beacon_lang.inc). Saving
    // one reschedules the beacon (meshBeaconConfigSaved()), and turning Listen
    // off drops the beacons heard (beacon_store.cpp).
    t.group("Mesh Beacons");
    t.toggle(kBeaconListen, "Listen", "Lists the beacons other meshes send, in Beacons",
             [] { return s_cfg.meshBeaconListen; }, [](bool on) { s_cfg.meshBeaconListen = on; });
    t.toggle(kBeaconBroadcast, "Broadcast", "Retunes now and then to tell another preset's mesh about this one",
             [] { return s_cfg.meshBeaconBroadcast; }, [](bool on) { s_cfg.meshBeaconBroadcast = on; })
        .disabledWhen([]() -> const char * { return lic::active() ? "Off while licensed" : nullptr; });
    t.choice(kBeaconTarget, "Target Preset", "The preset whose default channel it goes to",
             [](Setting &s) {
                 const uint8_t target = beaconTarget();
                 for (const uint8_t p : beaconTargets()) {
                     if (p == target) s.index = (int)s.options.size();
                     s.options.push_back(kPresets[p].name);
                 }
                 if (s.index < 0) s.value = std::string(kPresets[target].name) + " (not available on this radio)";
             },
             [](int idx) -> const char * {
                 s_cfg.meshBeaconTargetPreset = beaconTargets()[idx];
                 return nullptr;
             })
        .withNote(beaconTargetNote);
    t.toggle(kBeaconOfferKey, "Include Key", "Sends the primary channel's key with its name",
             [] { return s_cfg.meshBeaconOfferPsk; }, [](bool on) { s_cfg.meshBeaconOfferPsk = on; })
        .withNote(beaconKeyNote)
        .asking([](Setting &s) {
            if (s_cfg.meshBeaconOfferPsk) return;
            s.warning = std::string("Anyone on ") + kPresets[beaconTarget()].channelName +
                        " who hears a beacon can then join " + meshBeaconHomeChannelName() +
                        " and read what is said there.";
        });
    t.list(kBeaconInterval, "Interval", "How often one is sent",
           {{1, "1 hour"}, {2, "2 hours"}, {3, "3 hours"}, {6, "6 hours"}, {12, "12 hours"}, {24, "24 hours"}},
           [] { return (uint32_t)clampBeaconIntervalH(s_cfg.meshBeaconIntervalH); },
           [](uint32_t v) { s_cfg.meshBeaconIntervalH = (uint8_t)v; })
        .withNote(beaconNote);
    t.text(kBeaconMessage, "Message", "A line of your own, sent with it", sizeof(s_cfg.meshBeaconMessage) - 1,
           [] { return fixedString(s_cfg.meshBeaconMessage); },
           [](const std::string &in) { return storeText(s_cfg.meshBeaconMessage, trimmed(in)); })
        .placeholder("None")
        .withNote(beaconNote);

    // The LVGL LOS Elevation Server (src/ui/22_cfg_actions.inc), which Line of
    // Sight (los_store.cpp) reads at each fetch.
    t.group("Line of Sight");
    t.text(kLosServer, "Elevation Server", "Sent the path between this node and another, for Line of Sight",
           sizeof(s_cfg.losElevServer) - 1, [] { return fixedString(s_cfg.losElevServer); },
           [](const std::string &in) -> const char * {
               // As the Weather Server's.
               const std::string v = trimmed(in);
               if (!v.empty() && v.compare(0, 7, "http://") != 0) return "Must start with http://";
               return storeText(s_cfg.losElevServer, v);
           })
        .placeholder("http://host:port")
        .withNote([]() -> const char * {
            return s_cfg.losElevServer[0] ? nullptr : "Line of Sight is off while there is none";
        });

    // The LVGL Weather Server (src/ui/22_cfg_actions.inc), which Weather
    // (weather_store.cpp) reads at each fetch.
    t.group("Weather");
    t.text(kWeatherServer, "Weather Server", "Sent this node's position, to about a kilometre, for Weather",
           sizeof(s_cfg.weatherServer) - 1, [] { return fixedString(s_cfg.weatherServer); },
           [](const std::string &in) -> const char * {
               // cfgGenStoreHttpUrl(): there is no TLS client to fetch with.
               const std::string v = trimmed(in);
               if (!v.empty() && v.compare(0, 7, "http://") != 0) return "Must start with http://";
               return storeText(s_cfg.weatherServer, v);
           })
        .placeholder("http://host:port")
        .withNote([]() -> const char * {
            return s_cfg.weatherServer[0] ? nullptr : "Weather is off while there is none";
        });

    t.page("MQTT");
    t.group("Bridge");
    // The device restarts for this too, so the bridge starts or stops cleanly.
    t.toggle(kMqtt, "MQTT Bridge", "Carries mesh traffic to and from a broker", [] { return s_cfg.mqttEnabled; },
             [](bool on) { s_cfg.mqttEnabled = on; })
        .restart();
    t.text(kMqttServer, "Server", "The broker's host name or address", sizeof(s_cfg.mqttServer) - 1,
           [] { return fixedString(s_cfg.mqttServer); },
           [](const std::string &in) { return storeText(s_cfg.mqttServer, trimmed(in)); })
        .then(mqttChanged);
    // The bridge has no TLS client and connects to 1883 in 8883's place
    // (mqtt_bridge.cpp).
    t.text(kMqttPort, "Port", "Plain MQTT, without TLS", 5, [] { return std::to_string((unsigned)s_cfg.mqttPort); },
           [](const std::string &in) -> const char * {
               long v = 0;
               if (!parseLong(trimmed(in), 1, 65535, v)) return "Enter a port, 1 to 65535";
               s_cfg.mqttPort = (uint16_t)v;
               return nullptr;
           })
        .withNote([]() -> const char * {
            return s_cfg.mqttPort == 8883 ? "8883 is TLS, which is not supported; 1883 is used" : nullptr;
        })
        .then(mqttChanged);
    t.text(kMqttUser, "Username", nullptr, sizeof(s_cfg.mqttUser) - 1, [] { return fixedString(s_cfg.mqttUser); },
           [](const std::string &in) { return storeText(s_cfg.mqttUser, trimmed(in)); })
        .placeholder("None")
        .then(mqttChanged);
    // Taken as typed: spaces can be part of a password.
    t.text(kMqttPass, "Password", nullptr, sizeof(s_cfg.mqttPass) - 1, [] { return fixedString(s_cfg.mqttPass); },
           [](const std::string &in) { return storeText(s_cfg.mqttPass, in); })
        .placeholder("None")
        .masked()
        .then(mqttChanged);
    // Required: the bridge builds every topic from it.
    t.text(kMqttRoot, "Root Topic", "Where its topics start, such as msh/US", sizeof(s_cfg.mqttRoot) - 1,
           [] { return fixedString(s_cfg.mqttRoot); },
           [](const std::string &raw) -> const char * {
               const std::string in = trimmed(raw);
               if (in.empty()) return "A root topic is required";
               return storeText(s_cfg.mqttRoot, in);
           })
        .then(mqttChanged);
    // Channel traffic goes up encrypted either way; this adds other nodes'
    // direct messages, which stay end-to-end encrypted (mesh_rx.cpp).
    t.toggle(kMqttEncryption, "Encryption", "Uploads others' direct messages, still encrypted",
             [] { return s_cfg.mqttEncryption; }, [](bool on) { s_cfg.mqttEncryption = on; })
        .then(mqttChanged);

    t.group("Traffic");
    // Sent with the position or not at all (announce.cpp).
    t.toggle(kMqttMapReport, "Map Report", "Puts this node on MQTT maps every 15 minutes",
             [] { return s_cfg.mqttMapReport; }, [](bool on) { s_cfg.mqttMapReport = on; })
        .withNote([]() -> const char * {
            if (!s_cfg.mqttEnabled) return "Used when MQTT Bridge is on";
            return s_cfg.shareLocation ? nullptr : "Sends nothing while Share Location is off";
        });
    t.toggle(kOkToMqtt, "OK to MQTT", "Lets gateways upload this node's packets", [] { return s_cfg.okToMqtt; },
             [](bool on) { s_cfg.okToMqtt = on; });
    t.toggle(kIgnoreMqtt, "Ignore MQTT Packets", "Drops packets that came through MQTT",
             [] { return s_cfg.ignoreMqtt; }, [](bool on) { s_cfg.ignoreMqtt = on; });

    // The LVGL Config screen's Web Config rows, and the address it shows once
    // started (issue #162): on the system's network, on a port of its own.
    t.page("Web Config");
    t.group("Server");
    // Changes no setting of s_cfg's: webhost::setEnabled() keeps it.
    t.refusableToggle(kWebConfig, "Web Config", "Serves these settings to a browser on the network",
                      [] { return webhost::enabled(); }, webhost::setEnabled)
        .withNote(webhost::stateNote);
    t.info(kWebAddress, "Address", "Typed in full: the port is not the usual 80",
           [] { return webhost::address(); })
        .shownWhen([] { return webCfgRunning(); });
    t.list(kWebIdle, "Idle Off", "Turns it off after this long without a visit",
           {{300, "5 min"}, {600, "10 min"}, {900, "15 min"}, {1800, "30 min"}, {3600, "1 hour"}, {0, "Never"}},
           [] { return cfgCoerceWebCfgIdle((long)s_cfg.webCfgIdleTimeoutS); },
           [](uint32_t v) { s_cfg.webCfgIdleTimeoutS = cfgCoerceWebCfgIdle((long)v); })
        .then([] { webCfgSetIdleTimeoutS(s_cfg.webCfgIdleTimeoutS); });

    t.group("Access");
    t.toggle(kWebLogin, "Login", "Asks for the password before showing anything",
             [] { return s_cfg.webCfgAuthEnabled; }, [](bool on) { s_cfg.webCfgAuthEnabled = on; });
    // Blank is the default password, as it is in web config. Taken as typed:
    // spaces can be part of a password.
    t.text(kWebPass, "Password", nullptr, sizeof(s_cfg.webCfgPass) - 1,
           [] { return fixedString(s_cfg.webCfgPass); },
           [](const std::string &in) { return storeText(s_cfg.webCfgPass, in); })
        .placeholder("admin")
        .masked();
#if HAS_WEB_FILES
    // The page reads it each time it is built, and each request for a file
    // checks it again, so off locks the files at once.
    t.toggle(kWebFiles, "Files Tab", "Lets the page browse and change Camillia's files",
             [] { return cfgWebFilesEnabled(s_cfg); },
             [](bool on) { s_cfg.webFilesEnabled = on ? kWebFilesOn : 0; });
#endif

    t.page("Display");
    t.group("Appearance");
    // The LVGL theme screen's list: the built-in themes, then the custom ones
    // (src/ui/02_theme_alerts.inc, uiThemeChoiceAt()). The window takes it up
    // from the core within the pass (theme_store.cpp), as from web config.
    t.choice(
        kTheme, "Theme", "As on Camillia's own screen",
        [](Setting &st) {
            const uint8_t theme = s_cfg.uiTheme;
            const uint8_t mode = uiThemeForcesDark(theme) ? (uint8_t)UI_MODE_DARK : s_cfg.uiMode;
            for (const UiThemePresetLite &p : kUiThemePresets) {
                if (!uiThemeIsCustom(theme) && p.theme == theme && p.mode == mode) st.index = (int)st.options.size();
                st.options.push_back(p.name);
            }
            for (int slot = 0; slot < UI_CUSTOM_THEME_SLOTS; slot++) {
                const UiCustomTheme *ct = uiCustomThemeGet(slot);
                if (!ct) continue;
                if (theme == uiThemeFromCustomSlot(slot)) st.index = (int)st.options.size();
                st.options.push_back(fixedString(ct->name));
            }
            // An emptied custom slot, or a number from a config file.
            if (st.index < 0) st.value = "Unknown (" + std::to_string(theme) + ")";
        },
        [](int idx) -> const char * {
            if (idx < 0) return "No such theme";
            if (idx < kUiThemePresetCount) {
                s_cfg.uiTheme = kUiThemePresets[idx].theme;
                s_cfg.uiMode = kUiThemePresets[idx].mode;
                return nullptr;
            }
            int want = idx - kUiThemePresetCount;
            for (int slot = 0; slot < UI_CUSTOM_THEME_SLOTS; slot++) {
                const UiCustomTheme *ct = uiCustomThemeGet(slot);
                if (!ct || want-- != 0) continue;
                s_cfg.uiTheme = uiThemeFromCustomSlot(slot);
                s_cfg.uiMode = ct->mode;
                return nullptr;
            }
            return "That theme was deleted";
        });
    t.group("Formats");
    t.list(kClockFormat, "Clock Format", nullptr, {{CLOCK_FORMAT_24H, "24-hour"}, {CLOCK_FORMAT_12H, "12-hour"}},
           [] { return (uint32_t)cfgCoerceClockFormat(s_cfg.clockFormat); },
           [](uint32_t v) { s_cfg.clockFormat = (uint8_t)v; })
        .then([] { liveClockSet12Hour(s_cfg.clockFormat == CLOCK_FORMAT_12H); });
    t.list(kUnits, "Units", "For distances and readings in Nodes", {{0, "Metric"}, {1, "Imperial"}},
           [] { return (uint32_t)(s_cfg.displayUnits ? 1 : 0); },
           [](uint32_t v) {
               s_cfg.displayUnits = (uint8_t)v;
               // The radius is entered in the display's units, so an untouched
               // one re-rounds to the new system's 1 km or 1 mi.
               if (cfgAutoFavRangeIsDefault(s_cfg.autoFavoriteRangeM)) {
                   s_cfg.autoFavoriteRangeM = cfgDefaultAutoFavRangeM(s_cfg.displayUnits);
               }
           });

    t.group("Notifications");
    // Changes no setting of s_cfg's, so nothing more is saved or applied.
    t.toggle(kNotifications, "Desktop Notifications", "Shows new messages while Camillia is in the background",
             [] { return settingsstore::notificationsOn(); }, setNotifications);

    t.page("Data");
    t.group("Nodes");
    // Handed to the node list on every pass of the core (core.cpp).
    t.toggle(kArchiveNodes, "Archive Dropped Nodes", "Saves nodes dropped from a full node list to a file",
             [] { return s_cfg.nodeArchiveEnabled; }, [](bool on) { s_cfg.nodeArchiveEnabled = on; })
        .withNote([]() -> const char * {
            return s_cfg.nodeArchiveEnabled && !nodeArchiveAvailable() ? "No storage: dropped nodes are not saved"
                                                                       : nullptr;
        });
    // Read by the node list within the second (node_store.cpp). Archiving
    // need not be on: what it kept is shown either way.
    t.toggle(kShowArchived, "Show Archived Nodes", "Lists the archived nodes in Nodes, after the others",
             [] { return s_cfg.nodeArchiveShow; }, [](bool on) { s_cfg.nodeArchiveShow = on; })
        .withNote([]() -> const char * {
            return s_cfg.nodeArchiveShow && !nodeArchiveAvailable() ? "No storage: there is no archive to show"
                                                                    : nullptr;
        });

    t.group("Logging");
    // The three kinds go together, as onWebCfgSaved() has them, which is also
    // what sets them; the rest of what it applies is not needed here.
    t.toggle(kDebugLog, "Debug Logging", "Adds ACK, message and GPS detail to what Camillia prints",
             [] { return s_cfg.debugAcks || s_cfg.debugMessages || s_cfg.debugGps; },
             [](bool on) { s_cfg.debugAcks = s_cfg.debugMessages = s_cfg.debugGps = on; })
        .then([] { debugSetFlags(s_cfg.debugAcks, s_cfg.debugMessages, s_cfg.debugGps); });

    t.group("Backup");
    // Where the LVGL app's Export Config writes, under the data folder, which
    // a file chooser hides.
    const std::string backups = storageFs().hostPath("/camillia");
    t.fileAction(kExportConfig, Setting::Opens::ExportConfig, "Export Config",
                 "Saves the settings, the channels and this node's keys to a file", "Export…", backups,
                 exportConfig)
        .withNote([]() -> const char * {
            static std::string note;
            if (s_exportedTo.empty()) return nullptr;
            note = "Exported to " + shownPath(s_exportedTo);
            return note.c_str();
        });
    t.fileAction(kImportConfig, Setting::Opens::ImportConfig, "Import Config",
                 "Takes the settings and channels from a file, then restarts", "Import…", backups, importConfig)
        .restart()
        .warn("The file's settings and channels replace these, and any keys it holds replace this node's: a file "
              "from another node gives this one that node's identity. Messages and nodes are kept.")
        .asking([](Setting &s) {
            if (lic::active()) s.warning += " Licensed mode is on, so the channels come without their keys.";
        });

    t.group("Reset");
    t.opener(kClearData, Setting::Opens::ClearData, -1, "Clear…", [](Setting &s) {
        s.title = "Clear Messages and Nodes";
        s.subtitle = "Deletes chat history, nodes or both, then restarts";
    });
    t.action(kFactoryReset, "Factory Reset", "Erases every setting, message and node, and this node's keys",
             "Reset…", [] { return std::string(); }, []() -> const char * { factoryReset(); })
        .restart()
        .warn("Every setting goes back to its default, and every message and node is deleted. This node's keys "
              "are replaced: nodes that knew the old ones may warn that its key changed, and cannot send it "
              "direct messages until they have the new one. Config files exported earlier are kept.");

    return std::move(t.rows);
}

const std::vector<Row> &rows() {
    static const std::vector<Row> table = buildTable();
    return table;
}

Setting current(const Row &r) {
    Setting s = r.proto;
    r.read(s);
    if (r.ask) r.ask(s);
    if (r.shown) s.shown = r.shown();
    if (r.note) {
        if (const char *note = r.note()) s.subtitle = note;
    }
    if (r.disabled) {
        if (const char *why = r.disabled()) {
            s.enabled = false;
            s.disabledWhy = why;
        }
    }
    return s;
}

void refresh() {
    std::vector<Setting> settings;
    settings.reserve(rows().size());
    for (const Row &r : rows()) settings.push_back(current(r));
    if (!s_sent || !(settings == s_settings)) {
        s_settings = settings;
        s_sent = true;
        corehost::push(corehost::SettingsChanged{std::move(settings)});
    }
    ChannelSettingsChanged channels = channelSettings();
    if (!s_channelsSent || channels != s_channels) {
        s_channels = channels;
        s_channelsSent = true;
        corehost::push(std::move(channels));
    }
}

// cfgGenFinish().
void finish(const Row &row) {
    if (row.after) row.after();
    switch (row.apply) {
    case Apply::Restart:
        persistConfigToPrefs();
        printf("[gtk] %s changed: restarting\n", row.proto.title.c_str());
        flushPersistentState();
        czeroRestart();
    case Apply::Live:
        liveApply();
        break;
    case Apply::Save:
        persistConfigToPrefs();
        break;
    }
}

}  // namespace

void settingsstore::service(uint32_t nowMs) {
    if (s_sent && nowMs - s_lastServiceMs < kServiceIntervalMs) return;
    s_lastServiceMs = nowMs;
    refresh();
}

void settingsstore::set(const SettingChange &change) {
    const Row *row = nullptr;
    for (const Row &r : rows()) {
        if (r.proto.id == change.id) row = &r;
    }
    std::string error;
    if (!row || !row->write) {
        error = "This setting cannot be changed";
    } else if (const Setting cur = current(*row); !cur.enabled || !cur.shown) {
        error = cur.disabledWhy.empty() ? "This setting cannot be changed now" : cur.disabledWhy;
    } else if (cur.kind == Kind::Choice &&
               (change.index < 0 || change.index >= (int)cur.options.size() ||
                (!change.text.empty() && change.text != cur.options[change.index]))) {
        // The list moved under the pick (a region changed the presets).
        error = "The choices have changed; pick again";
    } else {
        static RhinoConfig before;
        memcpy(&before, &s_cfg, sizeof(before));
        if (const char *why = row->write(change)) {
            memcpy(&s_cfg, &before, sizeof(before));
            error = why;
        } else if (memcmp(&before, &s_cfg, sizeof(before)) != 0) {
            finish(*row);
        }
    }
    refresh();
    corehost::push(corehost::SettingResult{change.id, error});
}

void settingsstore::saveChannel(const corehost::ChannelSetting &channel) {
    const std::string error = storeChannel(channel);
    refresh();
    corehost::push(corehost::ChannelResult{channel.slot, error});
}

// CFG_ACTION_CLEAR_NODES (src/ui/22_cfg_actions.inc).
void settingsstore::clearData(const corehost::ClearData &what) {
    if (!what.messages && !what.nodes) return;
    const bool archive = what.nodes && what.archive;
    std::string done;
    if (what.messages) {
        Channels.clearAllMessages(true);
        DMs.clearAll(true);
        done = "messages, ";
    }
    if (what.nodes) {
        bool archiveCleared = false;
        if (what.favorites) {
            Nodes.clearPersisted();
            archiveCleared = clearNodeFiles(archive);
            done += "every node";
        } else {
            const int removed = Nodes.clearNonFavorites();
            // Not clearNodeFiles(): the old whole-list files hold the
            // favorites too.
            if (archive) archiveCleared = sdBegin() && nodeArchiveClear();
            done += std::to_string(removed) + " nodes, keeping " + std::to_string(Nodes.count()) + " favorites";
        }
        if (archive) done += archiveCleared ? ", the archive" : ", not the archive";
    } else {
        done.resize(done.size() - 2);
    }
    printf("[gtk] cleared %s: restarting\n", done.c_str());
    flushPersistentState();
    czeroRestart();
}

// onWebCfgSaved() (src/ui/25_webcfg_time_touch.inc): liveApply(), and the
// identity and GPS the page can change too. The page restarts Camillia after
// most saves (handlePostSave()).
bool settingsstore::webSaved() {
    const bool saved = liveApply();
    persistImportedIdentityKeys("web/config-screen");
    deriveNodeId();
    gpsSetEnabled(s_cfg.gpsEnabled);
    refresh();
    return saved;
}

// openOnboardingModal(): US and CLIENT_MUTE first, and the SD config to offer,
// cfgImport()'s, or the copy of it an interrupted export leaves.
corehost::SetupOffer settingsstore::setupOffer() {
    static const char kSaved[] = "/camillia/config.yaml";
    static const char kSavedBak[] = "/camillia/config.yaml.bak";
    corehost::SetupOffer offer;
    for (const RegionPlan *r : regionChoices()) {
        if (!strcmp(r->code, MY_REGION)) offer.region = (int)offer.regions.size();
        offer.regions.push_back({r->code, r->licensedOnly});
    }
    for (const Opt &o : kRoles) {
        if (o.value == kSetupRole) offer.role = (int)offer.roles.size();
        offer.roles.push_back({(uint8_t)o.value, o.label});
    }
    offer.longMaxBytes = MESH_LONG_NAME_MAX_BYTES;
    offer.shortMaxBytes = sizeof(s_cfg.nodeShort) - 1;
    offer.shortFallback = MY_SHORT_NAME;
    offer.configFolder = storageFs().hostPath("/camillia");
    if (cfgSdConfigExists()) offer.savedConfig = storageFs().hostPath(storageFs().exists(kSaved) ? kSaved : kSavedBak);
    return offer;
}

// onboardingFinalize(). It has no Wi-Fi to ask on Linux, where the OS owns the
// network, so its answers there are empty.
void settingsstore::setUp(const corehost::SetupAnswer &answer) {
    const std::string longName = trimmed(answer.longName);
    if (longName.empty()) {
        corehost::push(corehost::SetupResult{"Long name cannot be empty"});
        return;
    }
    static RhinoConfig before;
    memcpy(&before, &s_cfg, sizeof(before));
    utf8util::copyTruncate(s_cfg.nodeLong, MESH_LONG_NAME_MAX_BYTES + 1, longName.c_str());
    const std::string shortName = trimmed(answer.shortName);
    if (shortName.empty()) deriveShortName(s_cfg.nodeLong, s_cfg.nodeShort, sizeof(s_cfg.nodeShort));
    else utf8util::copyTruncate(s_cfg.nodeShort, sizeof(s_cfg.nodeShort), shortName.c_str());
    utf8util::copyTruncate(s_cfg.region, sizeof(s_cfg.region), answer.region.c_str());
    s_cfg.deviceRole = cfgCoerceDeviceRole(answer.role);
    s_cfg.wifiSsid[0] = '\0';
    s_cfg.wifiPass[0] = '\0';
    // Meshtastic 2.8's preset for a fresh US node, which its neighbours are on.
    if (s_firstBoot && !s_presetProvisioned && s_cfg.modemPreset == PRESET_LONG_FAST &&
        strcmp(s_cfg.region, "US") == 0) {
        s_cfg.modemPreset = PRESET_LONG_TURBO;
        printf("[gtk] setup: US region: preset defaulted to Long Turbo (Meshtastic 2.8 default)\n");
    }
    cfgCoerceLicensed(s_cfg);
    applyPresetParams(s_cfg);
    printf("[gtk] setup: saving nodeLong=\"%s\" nodeShort=\"%s\" region=\"%s\" role=%u preset=\"%s\"\n",
           s_cfg.nodeLong, s_cfg.nodeShort, s_cfg.region, s_cfg.deviceRole, kPresets[s_cfg.modemPreset].channelName);
    // Restarted unsaved, it would come back to setup (issue #173). Nothing is
    // changed, then, so a second try starts again from the same config.
    if (!persistConfigToPrefs()) {
        memcpy(&s_cfg, &before, sizeof(before));
        printf("[gtk] setup: save failed - not restarting\n");
        corehost::push(corehost::SetupResult{"Not saved: device storage full"});
        return;
    }
    s_firstBoot = false;
    printf("[gtk] setup complete: restarting\n");
    flushPersistentState();
    czeroRestart();
}

// onboardingAcceptImport(), from whichever file was picked: Import Config's
// import.
void settingsstore::importSetup(const std::string &path) {
    if (const char *why = importConfig(path)) corehost::push(corehost::SetupResult{why});
}

// Said once, by the restart after it.
void settingsstore::started() {
    Preferences prefs;
    if (!prefs.begin(kNoticeNs, false)) return;
    if (prefs.isKey(kNoticeKey)) {
        corehost::Notice notice;
        notice.text = prefs.getString(kNoticeKey).c_str();
        notice.warning = prefs.getBool(kNoticeWarnKey);
        prefs.remove(kNoticeKey);
        prefs.remove(kNoticeWarnKey);
        corehost::push(std::move(notice));
    }
    prefs.end();
}

// What a change about to restart Camillia leaves for started() to say.
void settingsstore::leaveNotice(const std::string &text, bool warning) {
    Preferences prefs;
    if (!prefs.begin(kNoticeNs, false)) return;
    prefs.putString(kNoticeKey, text.c_str());
    prefs.putBool(kNoticeWarnKey, warning);
    prefs.end();
}

bool settingsstore::notificationsOn() {
    if (s_notify < 0) {
        Preferences prefs;
        bool on = true;   // also while the namespace is yet to be written to
        if (prefs.begin(kNoticeNs, true)) {
            on = prefs.getBool(kNotifyKey, true);
            prefs.end();
        }
        s_notify = on ? 1 : 0;
    }
    return s_notify == 1;
}

std::string settingsstore::roleName() {
    for (const Opt &role : kRoles)
        if (role.value == s_cfg.deviceRole) return role.label;
    // Client base, which this build keeps but does not offer; any other role
    // is made Client as it is loaded (cfgCoerceDeviceRole()).
    return s_cfg.deviceRole == 12 ? "Client base" : "Client";
}
