// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's settings, on the core thread (core_thread.h): what the
// Preferences window lists, and what a change to each does. The rows, their
// limits and their effects are the LVGL Config screen's (kCfgGenRows and
// cfgGenFinish() in src/ui/22_cfg_actions.inc, and the rows it keeps apart:
// the node name, the modem preset, units and clock format).
#include <Arduino.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "app/czero_app.h"
#include "config.h"
#include "config_io.h"
#include "core/announce.h"
#include "core/config_store.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "debug_flags.h"
#include "licensed_mode.h"
#include "live_util.h"
#include "mesh_channel_plan.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "utf8_utils.h"

namespace {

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
    kClockFormat,
    kUnits,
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
    Row &disabledWhen(std::function<const char *()> why) {
        disabled = std::move(why);
        return *this;
    }
    Row &withNote(std::function<const char *()> f) {
        note = std::move(f);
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

bool                 s_sent = false;
std::vector<Setting> s_settings;   // as last sent
uint32_t             s_lastServiceMs = 0;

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
// UI's or comes from settings this window does not have: the theme, font and
// backlight, the timezone, GPS, Wi-Fi and NTP, and the mesh beacon.
void liveApply() {
#if !HAS_ENV_SENSOR_TELEMETRY
    s_cfg.telEnvEnabled = false;
#endif
    if (s_cfg.telDeviceIntervalS < 3600UL) s_cfg.telDeviceIntervalS = 3600UL;
    if (s_cfg.telEnvIntervalS < 3600UL) s_cfg.telEnvIntervalS = 3600UL;
    if (s_cfg.neighborInfoIntervalS < NEIGHBORINFO_MIN_INTERVAL_S) {
        s_cfg.neighborInfoIntervalS = NEIGHBORINFO_MIN_INTERVAL_S;
    }
    persistConfigToPrefs();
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
    // Licensed mode owns the power level while it is on.
    t.range(kTxPower, "TX Power", nullptr, 1, MESH_POWER, [](int v) { return std::to_string(v) + " dBm"; },
            [] { return (int)s_cfg.loraPower; }, [](int v) { s_cfg.loraPower = (uint8_t)v; })
        .live()
        .disabledWhen([]() -> const char * { return lic::active() ? "Set in Licensed mode" : nullptr; });
    t.range(kHopLimit, "Hop Limit", "How many times this node's messages may be relayed", 1, 7,
            [](int v) { return std::to_string(v); }, [] { return (int)s_cfg.loraHopLimit; },
            [](int v) { s_cfg.loraHopLimit = (uint8_t)v; })
        .live();
    t.list(kRole, "Device Role", "How this node takes part in the mesh",
           {
               {0, "Client"},
               {1, "Client (mute)"},
               {5, "Tracker"},
               {8, "Client (hidden)"},
#if UI_OFFER_CLIENT_BASE
               {12, "Client base"},
#endif
           },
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

    t.page("Display");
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

    return std::move(t.rows);
}

const std::vector<Row> &rows() {
    static const std::vector<Row> table = buildTable();
    return table;
}

Setting current(const Row &r) {
    Setting s = r.proto;
    r.read(s);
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
    if (s_sent && settings == s_settings) return;
    s_settings = settings;
    s_sent = true;
    corehost::push(corehost::SettingsChanged{std::move(settings)});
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
    } else if (const Setting cur = current(*row); !cur.enabled) {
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
