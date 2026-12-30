// SPDX-License-Identifier: GPL-3.0-or-later
// The quick-settings panel's toggle model: stable toggle ids, the five-slot
// rules (defaults, sanitizing, picker candidates, YAML text) and the Chat
// Server on/off mapping. Pure, so it builds and tests on the host.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace qtog {

// Written to NVS: append only, never renumber or reuse.
enum Id : uint8_t {
    WIFI = 0,
    BT_KBD = 1,
    GPS = 2,
    WEB_CONFIG = 3,
    MQTT = 4,
    CHAT_SERVER = 5,
    SHARE_LOCATION = 6,
    LOCK_SCREEN = 7,
    NAV_BAR = 8,
    KB_BLINK = 9,
    SPELL_CHECK = 10,
    WARDRIVE = 11,
    NEIGHBOR_INFO = 12,
    NEIGHBOR_LORA = 13,
    ARCHIVE_NODES = 14,
    SHOW_ARCHIVED = 15,
    SPLASH_MELODY = 16,
    INVERT_SCROLL = 17,
    CHAT_COLORS = 18,
    GLOBAL_CHAT = 19,
    POWER_SAVING = 20,
    TEL_DEVICE = 21,
    TEL_ENV = 22,
    AUTO_FAVORITE = 23,
    OTA_BOOT_CHECK = 24,
    OTA_AUTO_UPDATE = 25,
    MQTT_ENCRYPT = 26,
    MQTT_MAP_REPORT = 27,
    OK_TO_MQTT = 28,
    IGNORE_MQTT = 29,
    WEB_AUTH = 30,
    RX_BOOST = 31,
    GPS_DUTY = 32,
    VNC = 33,
    COUNT = 34
};

constexpr int kSlots = 5;

extern const uint8_t kDefaultSlots[kSlots];  // {WIFI, BT_KBD, GPS, WEB_CONFIG, MQTT}

using SupportedFn = bool (*)(uint8_t id);

// Replaces each unsupported or duplicate slot with its default, or, when that is
// unsupported or taken, the lowest unused supported id. Never leaves a gap
// unless no supported id is left.
void sanitizeSlots(uint8_t slots[kSlots], SupportedFn supported);

// Ids that are supported and not in `slots`, ascending. Writes at most `max`
// and returns how many.
int pickerCandidates(const uint8_t slots[kSlots], SupportedFn supported, uint8_t *out, int max);

// Stable YAML key for an id, or nullptr for an unknown id.
const char *key(uint8_t id);
// The id for a key, or -1.
int fromKey(const char *k);

// Comma-separated keys, e.g. "wifi,bt_keyboard,gps,web_config,mqtt".
void formatSlots(const uint8_t slots[kSlots], char *out, size_t cap);
// Parses comma-separated keys (spaces trimmed). Unknown keys and missing
// trailing slots become 0xFF, for sanitizeSlots to fix. Returns false, leaving
// `slots` untouched, only for a null or empty input.
bool parseSlots(const char *in, uint8_t slots[kSlots]);

// Chat Server modes: 0 = Off, 1 = Auto, 2 = Manual.
bool chatServerIsOn(uint8_t mode);
// Off gives 0; on gives lastNonOff when it is 1 or 2, else 1 (Auto).
uint8_t chatServerModeFor(bool on, uint8_t lastNonOff);

}  // namespace qtog
