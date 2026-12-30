// SPDX-License-Identifier: GPL-3.0-or-later
#include "quick_toggles.h"

#include <string.h>

namespace qtog {

const uint8_t kDefaultSlots[kSlots] = {WIFI, BT_KBD, GPS, WEB_CONFIG, MQTT};

static const char *const kKeys[COUNT] = {
    "wifi",           "bt_keyboard",   "gps",             "web_config",    "mqtt",
    "chat_server",    "share_location", "lock_screen",    "nav_bar",       "kb_blink",
    "spell_check",    "wardrive",      "neighbor_info",   "neighbor_lora", "archive_nodes",
    "show_archived",  "splash_melody", "invert_scroll",   "chat_colors",   "global_chat",
    "power_saving",   "tel_device",    "tel_env",         "auto_favorite", "ota_boot_check",
    "ota_auto_update", "mqtt_encrypt", "mqtt_map_report", "ok_to_mqtt",    "ignore_mqtt",
    "web_auth",       "rx_boost",      "gps_duty",        "vnc",
};

static bool contains(const uint8_t *slots, int from, int to, uint8_t id) {
    for (int i = from; i < to; i++)
        if (slots[i] == id) return true;
    return false;
}

static bool isSupported(SupportedFn supported, uint8_t id) {
    return id < COUNT && supported(id);
}

void sanitizeSlots(uint8_t slots[kSlots], SupportedFn supported) {
    for (int i = 0; i < kSlots; i++) {
        if (isSupported(supported, slots[i]) && !contains(slots, 0, i, slots[i])) continue;

        const uint8_t def = kDefaultSlots[i];
        if (isSupported(supported, def) && !contains(slots, 0, i, def) &&
            !contains(slots, i + 1, kSlots, def)) {
            slots[i] = def;
            continue;
        }

        uint8_t pick = def;
        for (uint8_t id = 0; id < COUNT; id++) {
            if (isSupported(supported, id) && !contains(slots, 0, kSlots, id)) {
                pick = id;
                break;
            }
        }
        slots[i] = pick;
    }
}

int pickerCandidates(const uint8_t slots[kSlots], SupportedFn supported, uint8_t *out, int max) {
    int n = 0;
    for (uint8_t id = 0; id < COUNT && n < max; id++)
        if (isSupported(supported, id) && !contains(slots, 0, kSlots, id)) out[n++] = id;
    return n;
}

const char *key(uint8_t id) { return id < COUNT ? kKeys[id] : nullptr; }

int fromKey(const char *k) {
    if (!k) return -1;
    for (int i = 0; i < COUNT; i++)
        if (strcmp(k, kKeys[i]) == 0) return i;
    return -1;
}

void formatSlots(const uint8_t slots[kSlots], char *out, size_t cap) {
    if (!out || cap == 0) return;
    size_t len = 0;
    out[0] = '\0';
    for (int i = 0; i < kSlots; i++) {
        const char *k = key(slots[i]);
        if (!k) continue;
        const size_t need = (len ? 1 : 0) + strlen(k);
        if (len + need >= cap) break;
        if (len) out[len++] = ',';
        strcpy(out + len, k);
        len += strlen(k);
    }
}

bool parseSlots(const char *in, uint8_t slots[kSlots]) {
    if (!in || !*in) return false;
    for (int i = 0; i < kSlots; i++) slots[i] = 0xFF;

    const char *p = in;
    for (int i = 0; i < kSlots && *p; i++) {
        const char *end = strchr(p, ',');
        if (!end) end = p + strlen(p);
        const char *a = p;
        const char *b = end;
        while (a < b && *a == ' ') a++;
        while (b > a && b[-1] == ' ') b--;

        char tok[32];
        const size_t len = (size_t)(b - a);
        if (len < sizeof(tok)) {
            memcpy(tok, a, len);
            tok[len] = '\0';
            const int id = fromKey(tok);
            if (id >= 0) slots[i] = (uint8_t)id;
        }
        if (!*end) break;
        p = end + 1;
    }
    return true;
}

bool chatServerIsOn(uint8_t mode) { return mode != 0; }

uint8_t chatServerModeFor(bool on, uint8_t lastNonOff) {
    if (!on) return 0;
    return (lastNonOff == 1 || lastNonOff == 2) ? lastNonOff : 1;
}

}  // namespace qtog
