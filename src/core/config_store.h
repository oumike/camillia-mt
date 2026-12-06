// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Settings and channel-plan persistence, owned by the core (issue #180): s_cfg
// as one blob in the "camillia" NVS namespace with the few keys kept beside it,
// CHANNEL_KEYS as one blob in "mesh_ch", the migrations from the per-key
// formats that came before both, provisioning from the web flasher, and
// licensed mode, which is a transaction on all of them. What it needs from a
// front end it asks for through ConfigStoreHooks.
//
// Everything here runs on the thread running the core -- loop() on the ESP32
// boards.
#include <stddef.h>
#include <stdint.h>
#include <nvs.h>
#include "config.h"

class Preferences;

// What the store needs from the front end. Every hook is optional; a null one
// is skipped. Install them before the first config load.
struct ConfigStoreHooks {
    // Runs at the start of every settings and channel-plan save: the mesh
    // beacon's payload follows the saved setup, and channel 0 is its offer.
    void (*beforeSave)() = nullptr;
    // The Wi-Fi picker's "AP" choice: the device hosts its own network instead
    // of joining one. The front end keeps it; saves store it as "wifiForceAp".
    // Without this hook a save leaves that key as it is.
    bool (*wifiForceAp)() = nullptr;
    // A load found "wifiForceAp" set: select the picker's "AP" entry again.
    void (*restoreWifiForceAp)() = nullptr;
    // HAS_RUNTIME_ORIENTATION boards: the orientation the panel was set to this
    // boot, from the "uiOrient" key. Every load mirrors it into
    // s_cfg.uiOrientation; see the note on that field in config_io.h.
    uint8_t (*uiOrientation)() = nullptr;
};
void configStoreSetHooks(const ConfigStoreHooks &hooks);

// ── Settings ─────────────────────────────────────────────────────────────────
// Writes s_cfg, and the keys read before the blob is unpacked, now. False when
// NVS refused the write.
bool persistConfigToPrefs();
// Writes the settings now if markConfigDirty() is pending.
void flushConfigIfDirty();
// The debounced write: once markConfigDirty() is far enough behind nowMs.
// core::service() runs it every pass.
void serviceConfigFlush(uint32_t nowMs);
// Everything debounced that must survive the reboot about to happen: the
// settings, and the chat and DM transcripts. No-op when nothing is pending, so
// it is cheap to call on every restart path.
void flushPersistentState();

// The boot-time load into s_cfg, over cfgInitDefaults(): the blob, or the
// per-key format before it, which it migrates. Sets s_firstBoot,
// s_webCfgEnabled and s_vncEnabled.
void loadConfigFromPrefs();
// Cross-setting rules every load path finishes with: clamps values that could
// be nonsense whatever wrote them, and re-derives the radio parameters.
void applyLoadedConfigInvariants();
// What the boot-time load did. It runs before USB CDC enumerates on some
// boards, so its Serial output is lost there; restate this once Serial is up.
extern char s_cfgLoadReport[112];

// Kept in "camillia" outside the blob, because they are read before it is
// unpacked: whether the web config server and the VNC host start at boot.
extern bool s_webCfgEnabled;
#if HAS_VNC_HOST
extern bool s_vncEnabled;
#endif

// One-shot boot flags in "camillia", read before any config is loaded; the
// blob migration keeps them. NVS keys are limited to 15 chars on ESP32.
static constexpr const char *kPrefSkipWebAutoOnce = "skipWebAuto1";
static constexpr const char *kPrefOtaWorkerOnce = "otaWorker1";

// ── Channel plan ─────────────────────────────────────────────────────────────
// Writes CHANNEL_KEYS now. False when NVS refused the write.
bool persistChannelsToPrefs();
// The boot-time load into CHANNEL_KEYS, over the compiled defaults; migrates
// the per-channel keys written before the blob.
void loadChannelsFromPrefs();
void recomputeChannelHashes();
// True while channel 0 still carries a preset-derived name (or none): nobody
// has deliberately renamed the primary channel.
bool primaryChannelNameIsPresetDefault();
// Keeps channel 0's name in step with the modem preset, while it is still
// preset-derived.
void syncPrimaryChannelName();

// ── Pre-configuration from the web flasher ───────────────────────────────────
// The flasher's Customize dialog sends `cfg set` / `cfg commit` over serial
// right after it writes the firmware, which on a fresh install is while the
// onboarding modal is up. Committing then cannot touch the "camillia"
// namespace: its absence is what marks first boot, and writing it would skip
// onboarding on the next boot. So a first-boot commit goes to a namespace of
// its own, is applied to s_cfg at every load until a boot is no longer the
// first, and is reclaimed on the first boot that is not. onboardingFinalize()
// then saves it with everything else.
static constexpr const char *kProvNs = "cm_prov";
extern bool s_presetProvisioned;   // onboarding must not replace it
// A pinned slot (1-based, as Meshtastic's channel_num) is the preset's modem
// settings as custom ones: the preset path always hashes for its slot.
void applyProvisionedPreset(uint8_t preset, uint8_t slot = 0);
// Called once config is loaded.
void loadProvisionedConfig();

// ── Licensed (amateur) mode ──────────────────────────────────────────────────
// "Am I licensed" is lic::active() (licensed_mode.h), fixed at boot.
//
// Every channel open (keyLen 0, key zeroed) and any channel named "admin"
// disabled, as upstream's ensureLicensedOperation(). True when that changed
// what is stored; a key in a slot whose stored record was already keyless
// (keylessMask) is the loader's compiled default and does not count.
bool licStripChannels(uint32_t keylessMask);
// Boot: after the config and channel plan load, before the radio and the
// channel hashes. Re-applies the licensed channel rules and the TX inhibit.
void licensedModeBootSetup();
// The transactions, for the device UI and the web config alike:
//   enterLicensedMode: normalises the call sign, sets the long name, strips
//     every channel key, disables "admin", forces LOCAL_ONLY, sets TX power
//     (1..MESH_POWER), saves and reboots. Returns false with a reason in err
//     (invalid call sign, or not built with FEATURE_LICENSED_MODE) and changes
//     nothing; on success it does not return.
//   exitLicensedMode: clears the flag; from a ham region moves to MY_REGION and
//     holds TX (licTxHold); clamps power to the region; saves and reboots. The
//     stripped channel keys are not restored.
//   resumeTxAfterLicensedExit: clears licTxHold and lifts the TX inhibit; no
//     reboot.
//   licensedTxInhibited: the radio is refusing to transmit (licTxHold, or
//     licensed as N0CALL).
// enter (on success) and exit block ~0.5 s and reboot: send any HTTP reply first.
bool enterLicensedMode(const char *callSign, const char *longSuffix, uint8_t txPower,
                       char *err, size_t errCap);
void exitLicensedMode();
void resumeTxAfterLicensedExit();
bool licensedTxInhibited();
#if FEATURE_LICENSED_MODE
// A config import on a licensed device, or one that turns licensed mode on:
// makes every channel keyless and disables "admin", as entering the mode does.
// Run before the import is persisted. True when a key or role was changed.
bool licStripChannelsForImport();
#endif

// ── NVS helpers ──────────────────────────────────────────────────────────────
// Preferences::getBytes() returns 0 for a stored blob longer than maxLen, which
// is what a newer build leaves behind after a downgrade. Every blob here is
// append-only, so this reads it whole and keeps the prefix this build
// understands. Returns the number of bytes placed in buf.
size_t prefsGetBytesPrefix(Preferences &p, const char *key, void *buf, size_t maxLen);
// nvs_entry_find()/nvs_entry_next() across the IDF 4 and 5 signatures, over
// every type. nullptr when there is no (further) entry.
nvs_iterator_t nvsEntryFindCompat(const char *partition, const char *namespaceName);
nvs_iterator_t nvsEntryNextCompat(nvs_iterator_t iterator);
