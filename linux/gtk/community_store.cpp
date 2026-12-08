// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's community presets, on the core thread (core_thread.h): the
// web flasher's community setups (community_presets.h), offered and applied as
// the LVGL Config screen's Community Preset and the web config's LoRa Radio
// section apply them (communityPresetApply(), src/ui/30_build_ui.inc). The
// LVGL apps run each through their `cfg` CLI, which camillia-gtk does not
// have: this makes the CLI's checks, then what its commit writes.
#include <Arduino.h>

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <string>
#include <utility>

#include "app/czero_app.h"
#include "base64_util.h"
#include "channel_mgr.h"
#include "community_presets.h"
#include "config.h"
#include "config_io.h"
#include "core/config_store.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "dm_mgr.h"
#include "licensed_mode.h"
#include "mesh_channel_plan.h"
#include "mesh_proto.h"
#include "node_db.h"
#include "utf8_utils.h"

namespace {

// presetFromCliName(): a preset by its channel name ("LongMod") or its label
// without the spaces ("LongModerate"), in any case. -1: none, or not known.
int radioIndex(const CommunityPreset &cp) {
    if (!cp.preset[0]) return -1;
    for (uint8_t i = 0; i < PRESET_COUNT; i++) {
        if (!strcasecmp(cp.preset, kPresets[i].channelName)) return i;
        std::string label;
        for (const char *s = kPresets[i].name; *s; s++) {
            if (*s != ' ') label += *s;
        }
        if (!strcasecmp(cp.preset, label.c_str())) return i;
    }
    return -1;
}

std::string countText(unsigned n, const char *one, const char *many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

// The radio it sets, as the LVGL confirmation says it.
std::string radioText(const CommunityPreset &cp) {
    const int radio = radioIndex(cp);
    if (radio < 0) return "unchanged";
    std::string text = kPresets[radio].name;
    if (cp.slot) text += ", slot " + std::to_string(cp.slot);
    return text;
}

// The LVGL picker's line under the name ("US  LongFast  2 ch  MQTT").
std::string detail(const CommunityPreset &cp) {
    std::string text = std::string(cp.region) + " \u00b7 " +
                       (radioIndex(cp) < 0 ? std::string("preset unchanged") : radioText(cp)) + " \u00b7 " +
                       countText(cp.channelCount, "channel", "channels");
    if (cp.mqtt.host[0]) text += " \u00b7 MQTT";
    return text;
}

// communityPresetSummary(): what applying it changes, and the community's own
// notes.
std::string summary(const CommunityPreset &cp) {
    std::string text = std::string("Region: ") + cp.region + "\nRadio: " + radioText(cp) +
                       "\nChannels: replaced with " + std::to_string(cp.channelCount) + "\nMQTT: " +
                       (cp.mqtt.host[0] ? std::string(cp.mqtt.host) + " (" + cp.mqtt.root + "), turned on"
                                        : std::string("unchanged")) +
                       "\n\nYour channels are overwritten, messages and non-favorite nodes are cleared, and "
                       "Camillia restarts.";
    if (cp.notes[0]) text += std::string("\n\n") + cp.notes;
    return text;
}

// cfgSetChannel()'s staged slot. One not set is unused: an unnamed secondary
// on the default key, as the firmware ships its empty slots.
struct Staged {
    char    name[12] = {};   // Meshtastic's limit is 11 bytes
    uint8_t key[32] = {0x01};
    uint8_t keyLen = 1;
    uint8_t role = 1;
    bool    shareLocation = false;
    bool    uplink = false;
    bool    downlink = false;
};

// The `cfg` commands' checks: the region's, cfgSetChannel()'s and
// cfgSetMqtt()'s, in their words, less the "[cfg] err " before them. "": all
// passed, and `chans` and `region` hold what to write.
std::string stage(const CommunityPreset &cp, Staged (&chans)[MESH_CHANNELS], int &region) {
    region = -1;
    for (uint8_t i = 0; i < kRegionCount; i++) {
        if (strcasecmp(cp.region, kRegions[i].code)) continue;
        // Amateur bands only while licensed: staged, it would land the node in
        // TX hold.
        if (!regionSelectable(kRegions[i].code, lic::active())) return "region: requires licensed mode";
        region = i;
        break;
    }
    if (region < 0) return std::string("region: unknown \"") + cp.region + "\"";

    for (Staged &c : chans) c = Staged{};
    for (int i = 0; i < cp.channelCount; i++) {
        const CommunityPresetChannel &ch = kCommunityPresetChannels[cp.firstChannel + i];
        const std::string what = "channel " + std::to_string(i) + ": ";
        Staged &c = chans[i];
        c.role = i == 0 ? 0 : 1;
        if (strlen(ch.name) >= sizeof(c.name)) return what + "name must be 11 bytes or fewer";
        memcpy(c.name, ch.name, strlen(ch.name));
        if (!strcasecmp(ch.psk, "default")) {
            c.key[0] = 0x01;
        } else if (!strcasecmp(ch.psk, "none")) {
            c.key[0] = 0x00;   // Meshtastic's "no encryption"
        } else {
            uint8_t kb[33];
            const int kl = base64Decode(ch.psk, kb, sizeof(kb));
            if (kl != 1 && kl != 16 && kl != 32) return what + "psk must decode to 1, 16 or 32 bytes";
            memcpy(c.key, kb, kl);
            c.keyLen = (uint8_t)kl;
        }
        c.shareLocation = ch.pos;
        c.uplink = ch.up;
        c.downlink = ch.down;
        if (c.role == 1 && !c.name[0]) return what + "a secondary channel needs a name";
    }

    if (cp.mqtt.host[0]) {
        const struct {
            const char *key, *value;
            size_t      size;
        } texts[] = {
            {"host", cp.mqtt.host, sizeof(s_cfg.mqttServer)},
            {"user", cp.mqtt.user, sizeof(s_cfg.mqttUser)},
            {"pass", cp.mqtt.pass, sizeof(s_cfg.mqttPass)},
            {"root", cp.mqtt.root, sizeof(s_cfg.mqttRoot)},
        };
        for (const auto &t : texts) {
            if (strlen(t.value) >= t.size) {
                return std::string("mqtt: ") + t.key + " must be " + std::to_string(t.size - 1) + " bytes or fewer";
            }
        }
        if (!cp.mqtt.port) return "mqtt: bad port \"0\"";
        if (!cp.mqtt.root[0]) return "mqtt: host and root are required";
    }
    return "";
}

// cfgApplyStagedChannels(): the plan over CHANNEL_KEYS. True when licensed
// mode took its keys.
bool writeChannels(const Staged (&chans)[MESH_CHANNELS]) {
    for (int i = 0; i < MESH_CHANNELS; i++) {
        const Staged &c = chans[i];
        ChannelKey &ck = CHANNEL_KEYS[i];
        memset(ck.name_buf, 0, sizeof(ck.name_buf));
        strncpy(ck.name_buf, c.name, sizeof(ck.name_buf) - 1);
        ck.name = ck.name_buf;
        memset(ck.key, 0, sizeof(ck.key));
        memcpy(ck.key, c.key, c.keyLen);
        ck.keyLen = c.keyLen;
        ck.role = c.role;
        ck.uplinkEnabled = c.uplink;
        ck.downlinkEnabled = c.downlink;
        ck.shareLocation = c.shareLocation;
        ck.muted = false;
        ck.hopLimitPlus1 = 0;
        ck.useAead = false;
    }
    // Licensed: the plan is taken, its keys are not.
    const bool stripped = lic::active() && licStripChannels(0);
    syncPrimaryChannelName();   // an unnamed primary takes the preset's name
    recomputeChannelHashes();
    for (int i = 0; i < MESH_CHANNELS; i++) Channels.get(i).name = CHANNEL_KEYS[i].name;
    return stripped;
}

// communityPresetApply(), less the CLI it goes through: the checks, then the
// commit's writes, and Camillia restarted into them. Returns only to say why
// not, nothing changed. Unlike the LVGL apps', the region is set first, the
// messages and nodes are cleared only once the settings are saved, and
// settings that could not all be saved are put back as they were.
std::string applyPreset(int idx) {
    if (const char *why = communityPresetProblem(idx)) return why;
    // Setup saves its own answers, which the commit leaves to it.
    if (s_firstBoot) return "finish setup first";
    const CommunityPreset &cp = kCommunityPresets[idx];
    static Staged chans[MESH_CHANNELS];
    int region = -1;
    if (std::string why = stage(cp, chans, region); !why.empty()) return why;

    // A preset scan's retune and channel name are not settings: put back
    // before they are saved with the rest, or kept to restore.
    discoverystore::endScan();
    static RhinoConfig cfgBefore;
    static ChannelKey keysBefore[MAX_CHANNELS];
    cfgBefore = s_cfg;
    for (int i = 0; i < MAX_CHANNELS; i++) keysBefore[i] = CHANNEL_KEYS[i];
    const bool provisionedBefore = s_presetProvisioned;
    printf("[gtk] applying community preset %s\n", cp.id);

    // The region before the preset, which the LVGL commit sets after it: the
    // preset is checked against the region it is set in, and in the one being
    // left a ham band would swap it for its own, or a pinned slot past that
    // region's last would be dropped.
    utf8util::copyTruncate(s_cfg.region, sizeof(s_cfg.region), kRegions[region].code);
    cfgCoerceLicensed(s_cfg);   // a ham region must not persist unlicensed
    // Before the channels, so an unnamed primary takes the new preset's name.
    const int radio = radioIndex(cp);
    if (radio >= 0) applyProvisionedPreset((uint8_t)radio, cp.slot);
    // cfgApplyStagedMqtt(): Wi-Fi is the bridge's master switch, and goes on
    // too when there is a network to join.
    if (cp.mqtt.host[0]) {
        utf8util::copyTruncate(s_cfg.mqttServer, sizeof(s_cfg.mqttServer), cp.mqtt.host);
        utf8util::copyTruncate(s_cfg.mqttUser, sizeof(s_cfg.mqttUser), cp.mqtt.user);
        utf8util::copyTruncate(s_cfg.mqttPass, sizeof(s_cfg.mqttPass), cp.mqtt.pass);
        utf8util::copyTruncate(s_cfg.mqttRoot, sizeof(s_cfg.mqttRoot), cp.mqtt.root);
        s_cfg.mqttPort = cp.mqtt.port;
        s_cfg.mqttEncryption = cp.mqtt.encryption;
        s_cfg.mqttEnabled = true;
        if (s_cfg.wifiSsid[0]) s_cfg.wifiEnabled = true;
        if (cp.mqtt.okToMqtt >= 0) s_cfg.okToMqtt = cp.mqtt.okToMqtt != 0;
    }
    const bool stripped = writeChannels(chans);
    applyPresetParams(s_cfg);   // the region and the primary's name move the frequency
    if (!persistChannelsToPrefs() || !persistConfigToPrefs()) {
        s_cfg = cfgBefore;
        for (int i = 0; i < MAX_CHANNELS; i++) CHANNEL_KEYS[i] = keysBefore[i];
        s_presetProvisioned = provisionedBefore;
        recomputeChannelHashes();
        for (int i = 0; i < MESH_CHANNELS; i++) Channels.get(i).name = CHANNEL_KEYS[i].name;
        // The channels may have been saved before the settings failed.
        const bool channelsBack = persistChannelsToPrefs();
        const bool settingsBack = persistConfigToPrefs();
        if (!channelsBack || !settingsBack) {
            printf("[gtk] community preset: the settings before it were not saved again\n");
        }
        printf("[gtk] community preset %s not applied: the settings could not be saved\n", cp.id);
        return "the settings could not be saved (storage full?)";
    }

    // A different mesh: what was heard on the old one is noise on this one.
    // Config's Clear Messages/Nodes with both ticked, which keeps favorites.
    Channels.clearAllMessages(true);
    DMs.clearAll(true);
    const int removed = Nodes.clearNonFavorites();
    printf("[gtk] community preset: messages cleared, %d nodes cleared, %d favorites kept\n", removed,
           Nodes.count());
    std::string notice = std::string("Community preset ") + cp.label + " applied.";
    if (stripped) notice += " Licensed mode: channels imported without their keys.";
    settingsstore::leaveNotice(notice, stripped);
    printf("[gtk] community preset %s applied: restarting\n", cp.id);
    flushPersistentState();
    czeroRestart();
}

}  // namespace

// main_lvgl.cpp's, for the web config's list and refusals too.
const char *communityPresetProblem(int idx) {
    if (idx < 0 || idx >= kCommunityPresetCount) return "unknown preset";
    const CommunityPreset &cp = kCommunityPresets[idx];
    if (cp.channelCount > MESH_CHANNELS) {
        static char why[48];
        snprintf(why, sizeof(why), "needs %u channels, this device has %d", (unsigned)cp.channelCount,
                 MESH_CHANNELS);
        return why;
    }
    const int radio = radioIndex(cp);
    if (cp.preset[0] && (radio < 0 || !presetUsableOnThisRadio((uint8_t)radio))) {
        return "its radio preset is not supported by this radio";
    }
    // A slot is only ever published with the preset it pins.
    if (cp.slot && radio >= 0) {
        const uint32_t slots = regionSlotCount(cp.region, kPresets[radio].bw);
        if (slots && cp.slot > slots) return "its frequency slot is outside the region";
    }
    return nullptr;
}

// openCfgCommunityModal(): only the presets this device can take, in the
// list's order, which keeps each area's together.
void communitystore::open() {
    corehost::CommunityPresets offer;
    if (s_firstBoot) {
        offer.why = "Finish setup first.";
    } else {
        for (int i = 0; i < kCommunityPresetCount; i++) {
            if (communityPresetProblem(i)) continue;
            const CommunityPreset &cp = kCommunityPresets[i];
            corehost::CommunityPresetOffer o;
            o.index = i;
            o.label = cp.label;
            o.area = cp.area;
            o.detail = detail(cp);
            o.summary = summary(cp);
            o.url = cp.url;
            offer.presets.push_back(std::move(o));
        }
        if (offer.presets.empty()) offer.why = "None of the community presets fits this device.";
    }
    corehost::push(std::move(offer));
}

void communitystore::apply(int idx) {
    corehost::push(corehost::CommunityPresetResult{applyPreset(idx)});
}

// serviceWebCommunityPreset(): the page has said it is being applied, so a
// refusal is told here too.
void communitystore::applyFromWeb(int idx) {
    const std::string why = applyPreset(idx);
    printf("[web] community preset not applied: %s\n", why.c_str());
    corehost::Notice notice;
    notice.text = "The web config's community preset was not applied: " + why + ".";
    notice.warning = true;
    corehost::push(std::move(notice));
}
