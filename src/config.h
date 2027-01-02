#pragma once
// ════════════════════════════════════════════════════════════════════════════
// config.h — Project-wide compile-time configuration
//
// This file provides two categories of constants:
//
//   1. Hardware pin and board definitions — delegated to src/hal/board.h,
//      which selects the appropriate per-device header based on the
//      DEVICE_* build flag set in platformio.ini.
//
//   2. Radio, node identity, and UI defaults — compile-time values that can
//      be overridden before flashing via platformio.ini build_flags.
//
// To add a new hardware target, see the instructions in src/hal/board.h.
// ════════════════════════════════════════════════════════════════════════════

// Default to T-Deck when no device is specified (useful for IDE code analysis).
//
// Every DEVICE_* target must be listed here. A target missing from this list
// still gets DEVICE_TDECK forced on underneath it, and because board.h tests
// DEVICE_TDECK first, the build then silently compiles against the T-Deck pin
// map — the real target's header is never included at all.
#if !defined(DEVICE_TDECK) && !defined(DEVICE_TDECK_PRO) && !defined(DEVICE_TLORA_PAGER_TFT) && !defined(DEVICE_CARDPUTER_LORA_HAT) && !defined(DEVICE_HELTEC_V4_EXPANSION) && !defined(DEVICE_MESH_DECK) && !defined(DEVICE_M9) && !defined(DEVICE_WIO_TRACKER_L2) && !defined(DEVICE_TDISPLAY_P4) && !defined(DEVICE_CROWPANEL_35) && !defined(DEVICE_CROWPANEL_50) && !defined(DEVICE_TANMATSU) && !defined(DEVICE_CARDPUTER_ZERO)
#  define DEVICE_TDECK 1
#endif

#ifndef DEVICE_UI_VERTICAL
#  define DEVICE_UI_VERTICAL 0
#endif

// What a device with no orientation key yet takes as its own, once, on the boot
// that finds the key missing (issue #77). Fresh installs are landscape unless
// their environment explicitly seeds portrait, as T-Display P4 does.
//
// There are no seeded -vertical envs any more: a Heltec comes up landscape and
// is turned portrait in Config -> Orientation. A unit still on the old separate
// vertical firmware does not migrate over the air; it needs reflashing once.
#ifndef ORIENTATION_SEED_PORTRAIT
#  define ORIENTATION_SEED_PORTRAIT 0
#endif

#if defined(DEVICE_WIO_TRACKER_L2)
#  define HAS_ENV_SENSOR_TELEMETRY 0
#elif defined(DEVICE_HELTEC_V4_EXPANSION)
#  define HAS_ENV_SENSOR_TELEMETRY 1
#else
#  define HAS_ENV_SENSOR_TELEMETRY 0
#endif

// Terrain line-of-sight ("LOS") between this node and a contact.
//
// On everywhere. It was off on the Cardputer, and the reason was never memory —
// a 24-point line costs nothing next to a decoded PNG — but that the elevation
// endpoint had to be configured somewhere, and that board serves web config in
// lite form with no Utilities tab to put the field on.
//
// That is fixed rather than worked around: losElevServer is in the YAML now
// (config_io.cpp), so the microSD config import every Cardputer already has is
// a way to set it. The same change also stopped a config backup silently
// dropping the address on every other board.
#define HAS_NODE_LOS 1

// Weather (Tools -> Weather). Current conditions for wherever the node is,
// fetched through an operator-run proxy — see docs/WEATHER.md.
//
// On everywhere, for the same reason LOS now is: weatherServer rides in the
// YAML, so the Cardputer can be told where its proxy is through the microSD
// config it already supports. It also ships with a working default, so on that
// board the screen needs no configuration at all to be useful.
#define HAS_WEATHER 1

// ── Hardware pin definitions (per-device) ────────────────────────────────────
// All BOARD_*, TFT_*, LORA_*, GPS_*, BATT_*, HAS_* macros are defined here.
#include "hal/board.h"

// Everything below this line is NOT device-specific — it applies to all builds.

// ── Meshtastic LoRa (LongFast preset, US 915 MHz) ────────────
// These match the Meshtastic LONG_FAST channel preset and can be tuned via
// runtime web config, but the compile-time values serve as hardware defaults.
#define MESH_FREQ       906.875f  // MHz
#define MESH_BW         250.0f    // kHz
#define MESH_SF         11
#define MESH_CR         5         // 4/5 coding rate (Meshtastic LONG_FAST default)
#define MESH_SYNC       0x2B      // Meshtastic sync word
#define MESH_PREAMBLE   16
#ifndef MESH_POWER                // a board header may set a lower hardware max
#define MESH_POWER      22        // dBm (hardware max; ribl_config requests 30)
#endif
#define MESH_HOP_LIMIT   7        // from ribl_config
// SX1262 RX boosted gain. ~2 dB more sensitivity for ~2 mA more receive
// current, paid continuously because the radio idles in RX. 1 keeps the
// long-standing behaviour; set 0 (or loraRxBoostedGain in YAML) to trade a
// little range for battery.
#define MY_LORA_RX_BOOST 1

// Narrowest bandwidth this board's radio can actually produce, as a Meshtastic
// bandwidth code (see loraBwFromCode(): 16 means 15.6 kHz, 31 means 31.25 kHz,
// 62 means 62.5 kHz). Anything narrower than this is removed from every UI
// rather than accepted into config and then rejected by setBandwidth() at
// reconfigure time — a silently dead radio is a far worse outcome than an
// option that was never offered.
//
// Two separate limits are in play:
//
//   * The LR1121 has no sub-GHz LoRa bandwidth below 62.5 kHz at all.
//   * 15.6 kHz — Meshtastic 2.8's Tiny presets — needs an SX126x *and* a real
//     TCXO. At that bandwidth the frequency error of a plain crystal is a large
//     fraction of the channel, so a crystal-clocked board would tune up and
//     hear nothing. MESH_TCXO_V is 0 on exactly those boards (the Mesh Deck's
//     Ra-01SH is crystal-clocked), which is why the test is written against it
//     rather than against a list of board macros that would need editing every
//     time one is added. The LR1110 on the M9 is excluded for the radio reason,
//     not the clock one — it has a TCXO and still is not an SX126x.
//
// MESH_TCXO_V is a float, and the preprocessor has no float arithmetic, so the
// crystal-clocked boards are named here instead of tested. config_io.cpp carries
// a static_assert that this flag and MESH_TCXO_V agree, so adding a board with
// no TCXO and forgetting this line fails the build rather than the radio.
#if defined(DEVICE_MESH_DECK)
#  define MESH_RADIO_HAS_TCXO 0
#else
#  define MESH_RADIO_HAS_TCXO 1
#endif

#if defined(DEVICE_TLORA_PAGER_TFT) && (PAGER_LORA_USE_LR1121)
#  define LORA_BW_CODE_MIN 62
#elif defined(DEVICE_M9) || !MESH_RADIO_HAS_TCXO
#  define LORA_BW_CODE_MIN 31
#else
#  define LORA_BW_CODE_MIN 16
#endif

// ── Node identity (change to your callsign/name) ─────────────
#define MY_LONG_NAME    "Camillia"
#define MY_SHORT_NAME   "CaMi"

// ── Meshtastic HardwareModel advertised in NODEINFO ─────────
// Source: meshtastic/protobufs meshtastic/mesh.proto (HardwareModel enum).
// Use per-target values so each firmware reports its actual hardware class.
// Other nodes' apps turn the number into a name and picture through
// Meshtastic's device list (api.meshtastic.org/resource/deviceHardware); see
// "Hardware model on the mesh" in docs/HARDWARE.md. Each arm below also sets
// MY_HW_MODEL_NAME, the enum name, for the boot log and web config.
#define MESH_HW_MODEL_T_DECK        50
#define MESH_HW_MODEL_T_DECK_PRO   102
#define MESH_HW_MODEL_T_LORA_PAGER  103
#define MESH_HW_MODEL_HELTEC_V4     110
#define MESH_HW_MODEL_M5STACK_CARDPUTER_ADV  112
// The newest values: THINKNODE_M9 first shipped in protobufs v2.7.22,
// HELTEC_V4_R8 in v2.7.24 and SEEED_WIO_TRACKER_L2 in v2.7.25. A peer built on
// older protobufs shows these boards as unknown until it updates.
#define MESH_HW_MODEL_THINKNODE_M9  131
#define MESH_HW_MODEL_HELTEC_V4_R8  132
#define MESH_HW_MODEL_SEEED_WIO_TRACKER_L2  137
// CROWPANEL = 97 covers the whole CrowPanel Advance family; Meshtastic's own
// elecrow-adv-35-tft build advertises it (custom_meshtastic_hw_model = 97).
#define MESH_HW_MODEL_CROWPANEL      97
// PRIVATE_HW is what Meshtastic reserves for hardware with no enum value of its
// own, so a node advertises "custom hardware" rather than impersonating another
// board. The device list has no entry for it, so apps show these nodes as
// unknown hardware. Four targets use it — the Mesh Deck, the T-Display P4, the
// Tanmatsu and the CardputerZero — because upstream has no value for them yet.
// Take a real ID once one is allocated; never borrow another board's.
#define MESH_HW_MODEL_PRIVATE_HW    255

#if defined(DEVICE_TDECK)
#define MY_HW_MODEL      MESH_HW_MODEL_T_DECK
#define MY_HW_MODEL_NAME "T_DECK"
#elif defined(DEVICE_TDECK_PRO)
#define MY_HW_MODEL      MESH_HW_MODEL_T_DECK_PRO
#define MY_HW_MODEL_NAME "T_DECK_PRO"
#elif defined(DEVICE_TLORA_PAGER_TFT)
#define MY_HW_MODEL      MESH_HW_MODEL_T_LORA_PAGER
#define MY_HW_MODEL_NAME "T_LORA_PAGER"
#elif defined(DEVICE_CARDPUTER_LORA_HAT)
// This build is for the Cardputer-Adv, which is what 112 names (the device list
// calls it "Cardputer Mesh Kit": the Adv with the Cap LoRa-1262). The Cap plugs
// into the Adv's EXT 2.54-14P bus, which the original Cardputer does not have,
// and the LoRa and GPS pins in hw_cardputer.h (3, 4, 5, 6, 13, 15) are input
// lines of the original's keyboard matrix. They match Meshtastic's
// m5stack_cardputer_adv variant pin for pin.
#define MY_HW_MODEL      MESH_HW_MODEL_M5STACK_CARDPUTER_ADV
#define MY_HW_MODEL_NAME "M5STACK_CARDPUTER_ADV"
#elif defined(DEVICE_HELTEC_R8)
// Ahead of the V4 arm: the heltec-r8 env defines DEVICE_HELTEC_V4_EXPANSION
// as well, and would otherwise advertise itself as a plain V4.
#define MY_HW_MODEL      MESH_HW_MODEL_HELTEC_V4_R8
#define MY_HW_MODEL_NAME "HELTEC_V4_R8"
#elif defined(DEVICE_HELTEC_V4_EXPANSION)
#define MY_HW_MODEL      MESH_HW_MODEL_HELTEC_V4
#define MY_HW_MODEL_NAME "HELTEC_V4"
#elif defined(DEVICE_MESH_DECK)
// The Mesh Deck has no HardwareModel of its own — it is not in the upstream
// enum at all, which is exactly the case PRIVATE_HW exists for.
#define MY_HW_MODEL      MESH_HW_MODEL_PRIVATE_HW
#define MY_HW_MODEL_NAME "PRIVATE_HW"
#elif defined(DEVICE_WIO_TRACKER_L2)
#define MY_HW_MODEL      MESH_HW_MODEL_SEEED_WIO_TRACKER_L2
#define MY_HW_MODEL_NAME "SEEED_WIO_TRACKER_L2"
#elif defined(DEVICE_CROWPANEL_35) || defined(DEVICE_CROWPANEL_50)
#define MY_HW_MODEL      MESH_HW_MODEL_CROWPANEL
#define MY_HW_MODEL_NAME "CROWPANEL"
#elif defined(DEVICE_TDISPLAY_P4)
// No Meshtastic HardwareModel has been allocated for the T-Display P4.
#define MY_HW_MODEL      MESH_HW_MODEL_PRIVATE_HW
#define MY_HW_MODEL_NAME "PRIVATE_HW"
#elif defined(DEVICE_TANMATSU)
// Nor for the Tanmatsu.
#define MY_HW_MODEL      MESH_HW_MODEL_PRIVATE_HW
#define MY_HW_MODEL_NAME "PRIVATE_HW"
#elif defined(DEVICE_M9)
// The value Meshtastic's own ThinkNode M9 build advertises.
#define MY_HW_MODEL      MESH_HW_MODEL_THINKNODE_M9
#define MY_HW_MODEL_NAME "THINKNODE_M9"
#elif defined(DEVICE_CARDPUTER_ZERO)
// No HardwareModel for the CardputerZero either. Not PORTDUINO (37), the
// generic Linux value: upstream marks it "TODO: REPLACE" and the device list has
// no entry for it, so apps would show unknown all the same.
#define MY_HW_MODEL      MESH_HW_MODEL_PRIVATE_HW
#define MY_HW_MODEL_NAME "PRIVATE_HW"
#else
// A target without an arm used to fall back to T_DECK here, and so went on the
// mesh as a T-Deck. Give it its own upstream value, or PRIVATE_HW.
#error "No Meshtastic HardwareModel for this DEVICE_* target: add a MY_HW_MODEL arm in config.h"
#endif

#define MY_GPS_ENABLED  1     // runtime default (can be toggled via web config)
// Park the receiver in standby between position samples, using gpsPollIntervalS
// as the period. Continuous tracking is ~20-25 mA, which dominates the current
// draw of a screen-off device — but the standby command dialect ("L76K" ships
// as both CASIC and MediaTek silicon) cannot be probed at runtime, so this is
// opt-in until confirmed working on a given unit. It self-disables if a wake
// ever fails to produce NMEA.
#define MY_GPS_DUTY_CYCLE 0

// ── Fixed position (from ribl_config) ────────────────────────
// Used as the startup default when HAS_GPS == 0.
#define MY_LAT_I        424935424   // lat * 1e7  (42.4935424°N)
#define MY_LON_I       -833880064   // lon * 1e7  (-83.3880064°W)
#define MY_ALT          228         // meters

#define MY_DEVICE_ROLE      0      // CLIENT
// Whether onboarding and the web config offer CLIENT_BASE (12): the boards
// that make sense as a powered base station -- an external PA (Heltec V4/R8),
// mains or USB power (CrowPanel, P4), or an external antenna on a desk build
// (Mesh Deck). The role is accepted everywhere else too, from an imported
// config, the customizer or remote admin; it is just not suggested on a
// battery handheld, which is the node a base exists to serve.
#if defined(DEVICE_HELTEC_V4_EXPANSION) || defined(DEVICE_CROWPANEL_35) \
    || defined(DEVICE_CROWPANEL_50) || defined(DEVICE_TDISPLAY_P4) || defined(DEVICE_MESH_DECK)
#define UI_OFFER_CLIENT_BASE 1
#else
#define UI_OFFER_CLIENT_BASE 0
#endif
#define MY_REBROADCAST      0      // ALL
#define MY_NODEINFO_INTV  900      // 15 min (seconds)
#define MY_POS_INTV      1800      // 30 min (seconds)
// Master switch for putting our coordinates on the mesh. On by default: every
// build before this setting existed broadcast position, and a device that
// silently stopped after an update would be the surprise, not the reverse.
//
// Meshtastic 2.8 went the other way and made position and telemetry opt-in: a
// version-gated migration zeroes position precision on every public channel,
// clears all five telemetry broadcast flags, and stops map reports carrying a
// location. We deliberately do not follow it, and the reasoning is worth
// recording because "we never got round to it" and "we decided not to" look
// identical from the outside.
//
// What the upstream defaults are protecting against is a node beaconing an
// exact position on a channel anyone can decrypt. That specific harm is now
// handled directly: an outgoing position on a publicly-decryptable channel is
// capped at ~700 m whatever this setting says, and the MQTT map report is
// capped the same way regardless of channel (see MESH_MAX_POSITION_PRECISION_
// PUBLIC and channelKeyIsPublic()). With the leak closed at the point of
// transmission, switching the feature off by default would cost a handheld
// messenger the thing people carry it for.
//
// Three deliberate divergences follow from that, all one-line changes if the
// judgement ever shifts:
//   * position sharing stays on, where upstream disables it on public channels
//     (upstream sets precision 0, i.e. sends nothing; we send ~700 m);
//   * device telemetry stays on — it carries battery and channel utilisation,
//     no location;
//   * map reports still include a location, coarsened, where upstream keeps
//     only anonymous presence.
#define MY_SHARE_LOCATION   1
// How much of our coordinates actually goes on the air, in bits kept per
// coordinate (Meshtastic's position_precision). 32 = exact. Defaults to exact
// because every build before this setting broadcast exact coordinates, and
// quietly starting to lie about where a device is would be the surprise.
// Coarsening is a decision the operator makes; see kPositionPrecisions.
#define MY_POSITION_PRECISION 32
#define MY_GPS_POLL_S      60      // seconds between GPS position samples into s_cfg
#define MY_REGION        "US"
#define MY_TZ_DEF        "EST5EDT,M3.2.0,M11.1.0"   // Eastern (Detroit)

// ── Display defaults ──────────────────────────────────────────
// Backlight level as a percentage, adjustable in 10% steps. The default is
// derived from the board's TFT_BRIGHTNESS_DEFAULT duty (0-255) and rounded to
// the nearest step, so an unconfigured device keeps the brightness its hardware
// profile always used.
#define MY_BRIGHTNESS_PCT \
    ((((TFT_BRIGHTNESS_DEFAULT * 100 + 127) / 255) + 5) / 10 * 10)
#define BRIGHTNESS_PCT_MIN  10
// Backlight percent for the lock screen, independent of MY_BRIGHTNESS_PCT.
// Deliberately the floor: the glance surface exists to be read at arm's length
// for a moment, and it is the state the device spends the most time in.
#define MY_LOCKSCREEN_BRIGHTNESS  10
#define BRIGHTNESS_PCT_MAX  100
#define BRIGHTNESS_PCT_STEP 10

#define MY_SCREEN_ON_SECS   30     // 30 s
#define MY_DISPLAY_UNITS    0      // METRIC
// How the local battery reads in the chat header and the web status chip.
// 0 = PERCENT (the behavior before the setting existed), 1 = VOLTAGE.
#define MY_BATT_DISPLAY     0
// How a time reads wherever a person sees one.
// 0 = 24-hour (the behavior before the setting existed), 1 = 12-hour with AM/PM.
#define MY_CLOCK_FORMAT     0
#define MY_UI_THEME         0      // 0=CAMELLIA, 1=EVERGREEN, 2=EARTHEN, 3=SOLARIZED, 4=CRIMSON, 5=SCARLET_POP, 6=INK_WASH, 7=LAVENDAR_FIELDS, 8=WILD_FLOWERS, 9=QUIET_LUXURY, 10=MORNING_DEW, 11=WINTER_CHILL, 12=CAMELLIA_BLACK
#if defined(DEVICE_TDECK_PRO)
#define MY_UI_MODE          1      // E-paper default: white background, dark text
#define HAS_UI_THEMES       0
#define HAS_UI_COLOR_OPTIONS 0
#else
#define MY_UI_MODE          0      // 0=DARK, 1=LIGHT
#define HAS_UI_THEMES       1
#define HAS_UI_COLOR_OPTIONS 1
#endif

// Chat rendering style (applied at boot; change requires a reboot)
#define CHAT_STYLE_CLASSIC  0      // legacy flat colored text lines
#define CHAT_STYLE_BUBBLES  1      // per-node colored (filled) message bubbles
#define CHAT_STYLE_OUTLINE  2      // per-node colored outlined bubbles (transparent fill)
#define CHAT_STYLE_IRC      3      // lock-screen notice rows: time, name, text
#define CHAT_STYLE_MAX      CHAT_STYLE_IRC

// How a channel reply names the message it answers: a quoted snippet over the
// reply, or on the smallest panels, where a quote would cost a whole line, a
// compact "↪@Name" in the reply's own header.
#if UI_CARDPUTER_COMPACT || defined(DEVICE_HELTEC_V4_EXPANSION) \
    || defined(DEVICE_HELTEC_R8) || defined(DEVICE_M9)
#define CHAT_REPLY_TAG_STYLE 1
#else
#define CHAT_REPLY_TAG_STYLE 0
#endif
#if defined(DEVICE_TDECK_PRO)
#define MY_CHAT_STYLE       CHAT_STYLE_OUTLINE
#define MY_CHAT_COLORS_EN   0
#define HAS_CHAT_STYLE_OPTIONS 1
#define HAS_CHAT_BUBBLE_STYLE_OPTION 0
// IRC draws in black on this board (chatMakeIrcRow()), like its outline bubbles.
#define HAS_CHAT_IRC_STYLE_OPTION 1
#else
#define MY_CHAT_STYLE       CHAT_STYLE_CLASSIC
#define MY_CHAT_COLORS_EN   1      // classic mode: per-node text colors
#define HAS_CHAT_STYLE_OPTIONS 1
#define HAS_CHAT_BUBBLE_STYLE_OPTION 1
#define HAS_CHAT_IRC_STYLE_OPTION 1
#endif

// Sender name style shown in chat (channel-chat prefix + bubble name tag)
#define CHAT_NAME_SHORT     0      // 4-char short name (e.g. "ABCD")
#define CHAT_NAME_LONG      1      // full long name when the node has advertised one
#define CHAT_NAME_MAX       CHAT_NAME_LONG
#define MY_CHAT_NAME_STYLE  CHAT_NAME_LONG
#define MY_USER_MSG_COLOR   0xFF   // own-message color: 0..15 palette index, 0xFE=custom, 0xFF=adaptive default

// ── External BLE keyboard defaults ─────────────────────────────
// Off, deliberately. A resident NimBLE stack costs 30-40 KB of internal DRAM,
// which is the same pool the runtime TLS thresholds guard, so every board must
// be able to decline the feature rather than pay for it at boot.
#define MY_BLE_KBD_ENABLED  0

// ── Network defaults ───────────────────────────────────────────
#define MY_WIFI_ENABLED     1      // master WiFi switch (gates web config + MQTT)
// Auto-stop the web config server after this long with no HTTP request. Web
// config disables Wi-Fi modem power-save (it has to; the synchronous server
// stalls otherwise), so leaving it up is one of the most expensive things the
// device can do. 0 = never time out.
#define MY_WEBCFG_IDLE_S    600    // 10 minutes
#define MY_NTP_SERVER       "meshtastic.pool.ntp.org"
// Default weather proxy (Tools -> Weather). A public instance of
// tools/weather-proxy/, so the screen works out of the box instead of being a
// feature nobody can see until they have stood up a service.
//
// Plain http:// on purpose and not an oversight: this firmware has no TLS
// client, so an https:// address could not be reached at all. The host answers
// plain HTTP without redirecting, which is what makes it usable as a default.
//
// Point it somewhere else, or clear it to turn the screen off, in
// Web Config -> Weather Server. Only the rounded position is ever sent —
// see docs/WEATHER.md.
#define MY_WEATHER_SERVER   "http://weather.camillia.sumat.org"
#define MY_MQTT_ENABLED     0
#define MY_MQTT_SERVER      "mqtt.meshtastic.org"
#define MY_MQTT_USER        "meshdev"
#define MY_MQTT_PASS        "large4cats"
#define MY_MQTT_ROOT        "msh/US"
#define MY_MQTT_ENCRYPT     1
#define MY_MQTT_MAP_RPT     0
// Default to plaintext MQTT. A TLS handshake needs ~40KB of contiguous internal
// heap, which is the scarcest resource on these boards; both mqtt.meshtastic.org
// and mqtt.michmesh.net serve plaintext on 1883 with the same credentials.
// Channel payloads stay end-to-end encrypted with the channel key either way, so
// what TLS would add here is only transport-level metadata privacy on a public
// broker. There is no TLS client in this firmware.
#define MY_MQTT_PORT        1883   // 1883 = plaintext (default), 8883 = TLS

// ── Power defaults ─────────────────────────────────────────────
#define MY_POWER_SAVING     0

// ── Module defaults ────────────────────────────────────────────
#define MY_TEL_DEV_EN       1
#define MY_TEL_DEV_INTV     3600
#define MY_TEL_ENV_EN       0
#define MY_TEL_ENV_INTV     3600
#define MY_NEIGHBORINFO_EN  0
// Listen for Meshtastic MeshBeacon packets (port 37) — advertisements from
// other meshes carrying a channel/preset/region offer. Purely passive: it
// decodes what already arrived and never transmits, and an offer is only ever
// shown, never applied. Off by default because it is an opt-in curiosity, not
// something a device needs in order to work on its own mesh.
#define MY_MESH_BEACON_LISTEN 0
// Broadcast our own MeshBeacon on a target preset's default channel (port 37,
// zero hops). Off by default: it transmits, and on a preset other than home it
// briefly retunes the radio. The offer PSK switch decides whether the beacon
// carries our primary channel's key; off by default because that key is
// otherwise private. Interval is hours, one of {1,2,3,6,12,24}.
#define MY_MESH_BEACON_BROADCAST  0
#define MY_MESH_BEACON_TARGET     PRESET_LONG_FAST
#define MY_MESH_BEACON_OFFER_PSK  0
#define MY_MESH_BEACON_INTERVAL_H 1
// Licensed (amateur) mode: off by default, and only an operator with a call
// sign can turn it on. MY_CALL_SIGN "" means none entered yet.
#ifndef MY_LICENSED_MODE
#define MY_LICENSED_MODE 0
#endif
#ifndef MY_CALL_SIGN
#define MY_CALL_SIGN ""
#endif
#define MY_NEIGHBORINFO_INTV 21600
#define MY_NEIGHBORINFO_LORA 1
#define NEIGHBORINFO_MIN_INTERVAL_S 14400

// Discovery (Live -> Tools -> Discovery) costs ~3 KB of internal DRAM: a
// 24-entry neighbor-report table in NodeDB plus the buffer its results are
// rendered into. Everywhere else that is nothing; on the Cardputer it is the
// difference between booting and not. First-boot onboarding there brings up a
// WiFi AP and the lite web config with under 8 KB of heap free and a largest
// free block near 6.6 KB, and those 3 KB pushed the display flush into a null
// DMA descriptor — a boot loop, with mbedtls failing to allocate alongside it.
// The 240x135 panel is also the worst place to read a topology list. Off there,
// on everywhere else. NeighborInfo TX and the NodeInfo request reply are not
// gated by this: they cost no RAM and are how other nodes see us.
#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define FEATURE_DISCOVERY 0
#else
#define FEATURE_DISCOVERY 1
#endif
// Licensed (amateur) mode: call sign identity, ham-band regions, and the
// licensed/unlicensed relay gate. Off on the Cardputer LoRa hat: its radio
// reaches no amateur band worth having, and its heap is as tight as the
// FEATURE_DISCOVERY note above describes.
#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define FEATURE_LICENSED_MODE 0
#else
#define FEATURE_LICENSED_MODE 1
#endif
// Lock screen: a lit glance surface between the UI and a dark panel. Entered by
// the board's existing screen-off gesture or idle timeout, left by its existing
// wake gesture, and abandoned for a dark panel after cfg.lockScreenOffSecs.
//
// Enabled on every backlit display except Cardputer, whose 240x135 panel and
// tight first-boot heap budget cannot carry this overlay. T-Deck Pro stays on
// its separate e-paper lifecycle: its overlay *is* the sleeping state because
// the panel holds an image at zero power, so there is nothing to time out of.
#if !defined(DEVICE_CARDPUTER_LORA_HAT) && !defined(DEVICE_TDECK_PRO)
#define FEATURE_LOCK_SCREEN 1
#else
#define FEATURE_LOCK_SCREEN 0
#endif

// SD card malware scan: a user-run check for Windows programs, scripts,
// shortcuts and autorun files sitting on the card, with a confirmed delete.
//
// Scoped to the ThinkNode M9 because that is the board Elecrow's September 2026
// advisory names: its bundled cards were contaminated during factory map-data
// flashing with a hidden autorun.inf launching a dropper on Explorer's open and
// explore verbs. Nothing in the check is M9-specific and any card that has been
// in an infected PC can pick this up, so this gate is about where the problem is
// known to be rather than about where the code would work.
#if defined(DEVICE_M9)
#define HAS_SD_MALWARE_SCAN 1
#else
#define HAS_SD_MALWARE_SCAN 0
#endif

// Evicted-node archive (node_db.cpp): a CSV of the nodes a full table had to
// drop. The file only ever grows, so by default it is offered where there is an
// SD slot, and a board with no slot but a real disk (the CardputerZero) turns it
// on in its HAL header. The Mesh Deck turns it on for the LoRa Pager's card only;
// its small LittleFS partition stays without.
#ifndef HAS_NODE_ARCHIVE
#define HAS_NODE_ARCHIVE HAS_SD_CARD
#endif

// Remote administration terminal (issue #89): a client for Meshtastic's
// ADMIN_APP, reached from a node's actions modal and from web config.
//
// On everywhere for now. It exists as a gate because the feature's flash cost
// lands against the Heltec pair's ~154 KB of headroom, which is the tightest in
// the fleet -- if tools/flash_headroom.py disagrees after the UI lands, this is
// the lever that drops a board rather than the feature.
#define HAS_ADMIN_TERMINAL 1

// Boards that build the glance overlay — clock, node name, battery, date and
// the recent-message preview rows — whatever they then do with it. The Pro
// leaves it on a sleeping panel; the lock screen boards light it for a while
// and then put the panel out. One overlay, two lifecycles: the drawing code,
// the message ring that feeds it and the repaint coalescing are identical, and
// only the geometry, the palette and the entry/exit rules differ.
#if defined(DEVICE_TDECK_PRO) || FEATURE_LOCK_SCREEN
#define HAS_SLEEP_OVERLAY 1
#else
#define HAS_SLEEP_OVERLAY 0
#endif

// Home dashboard: a glance screen the device shows while awake, reached by the
// Home button. The top half is the same header the lock screen draws -- node
// name, clock, conditions, date, battery -- and the bottom half is the radio's
// own health: channel utilisation over time, and the SNR/RSSI of what has been
// heard. Chat moves onto its own button beside it.
//
// Every board that builds the glance overlay, which is every board with a
// display except the Cardputer — its 240x135 panel has no room for a header and
// two charts above the shortcut bar, and it is the one build that omits the
// glance code this is made of (see FEATURE_LOCK_SCREEN above). So the gate is
// simply HAS_SLEEP_OVERLAY: a board either has the header or it cannot have
// this.
//
// How Home is reached differs by board and is decided at the call sites — a
// hardware button on the M9, a letter or chord on the keyboard boards, the nav
// bar's Home cell where taps are the only input — but what it opens is the same
// screen everywhere.
#if HAS_SLEEP_OVERLAY
#define HAS_HOME_DASHBOARD 1
#else
#define HAS_HOME_DASHBOARD 0
#endif
// MQTT Monitor (Live -> Tools -> MQTT) is a census of the channels arriving
// under the configured root. It rides the bridge's existing subscription, so it
// costs nothing until it is opened and a bounded ~1 KB of heap while it is — but
// it is meaningless on a build that cannot reach a broker at all, so it follows
// the master WiFi switch. Off on Cardputer for the same reason Discovery is:
// that board has no heap to spare at first boot, and a two-column list on a
// 240x135 panel is not where you would want to read this anyway.
#if MY_WIFI_ENABLED && !defined(DEVICE_CARDPUTER_LORA_HAT)
#define FEATURE_MQTT_MONITOR 1
#else
#define FEATURE_MQTT_MONITOR 0
#endif
// camillia chat server client: 0 off, 1 automatic (boot + every 15 min), 2 manual only.
// Off on fresh installs; a device upgrading from the S&F client keeps its old setting.
#define MY_CHAT_SERVER_MODE 0
// Ask the release server for a newer build once per boot and offer to install
// it. Opt-out: the check is a single plain-HTTP GET and costs nothing when
// there is no update, so it is on by default.
#define MY_OTA_AUTOCHECK    1
// Which release channel the update check follows. Stable takes only published
// releases; Alpha also takes prereleases, which are cut from a working branch
// and are expected to be rougher. Stable by default — an alpha channel is
// something a tester opts into, never somewhere a device lands on its own.
#define MY_OTA_CHANNEL      OTA_CHANNEL_AUTO
// Unattended auto-update: check on a 1/6/12/24 h timer and install with no
// prompt. Off by default and deliberately so — a device that installs firmware
// and reboots without asking is something an operator opts into for a node
// nobody visits, never somewhere a device lands on its own.
#define MY_OTA_AUTOUPDATE   OTA_AUTO_UPDATE_OFF
#define MY_NODE_ARCHIVE_EN  0   // opt-in: archive nodes evicted from the full table to SD
#ifndef MY_WARDRIVE_LOG_EN
#define MY_WARDRIVE_LOG_EN  0   // opt-in: log every radio sighting + own GPS fix to /camillia/wardrive.csv
#endif
#define MY_AUTOFAV_ENABLED  0      // opt-in: auto-favorite nodes within range
// Auto-favorite threshold, in meters. One round unit in whichever system the
// display is set to, so the field reads "1.00" rather than "0.62" or "1.61"
// until someone changes it. See cfgDefaultAutoFavRangeM().
#define MY_AUTOFAV_RANGE_KM_M  1000   // 1 km, metric default
#define MY_AUTOFAV_RANGE_MI_M  1609   // 1 mile, imperial default

// Chat/DM message font size. Medium matches the built-in size; Small/Large step
// one Montserrat size down/up from it, Extra Large two up. Applies to the chat
// and DM screens only.
#define FONT_SIZE_SMALL     0
#define FONT_SIZE_MEDIUM    1
#define FONT_SIZE_LARGE     2
#define FONT_SIZE_XLARGE    3
#define FONT_SIZE_MAX       FONT_SIZE_XLARGE
#define MY_FONT_SIZE        FONT_SIZE_MEDIUM

#define MSG_ALERT_SOUND_DEFAULT 0
#define MSG_ALERT_SOUND_CHIRPY  1
#define MSG_ALERT_SOUND_BASS    2
#define MSG_ALERT_SOUND_OFF     3
#define MSG_ALERT_SOUND_MAX     MSG_ALERT_SOUND_OFF

#if defined(DEVICE_TLORA_PAGER_TFT)
#define MY_MSG_ALERT_SOUND  MSG_ALERT_SOUND_DEFAULT
#else
#define MY_MSG_ALERT_SOUND  MSG_ALERT_SOUND_DEFAULT
#endif
#define MY_SPLASH_MELODY_ENABLED 1

// Notification volume, percent. Scales the tone amplitude on boards that
// synthesize audio (Pager/Wio Tracker L2/T-Deck I2S, Cardputer speaker).
// Boards that alert through a plain piezo buzzer have no amplitude control, so
// the setting is hidden there rather than shown doing nothing. Same 10% steps
// as brightness.
#define VOLUME_PCT_MIN   0
#define VOLUME_PCT_MAX   100
#define VOLUME_PCT_STEP  10
#define MY_VOLUME_PCT    50

// Settings the operating system owns. The CardputerZero's launcher sets the
// backlight level, the screen timeout and the volume, and the OS keeps the
// clock, timezone and battery gauge. Camillia follows those
// (linux/app/czero_system.h) and offers no settings of its own for them:
// two places to set one thing would disagree.
#if defined(DEVICE_CARDPUTER_ZERO)
#define HAS_SYSTEM_SETTINGS 1
#else
#define HAS_SYSTEM_SETTINGS 0
#endif

// Whether the board can make a sound at all. Mirrors the branches that actually
// exist in triggerMessageAlert() and playSplashStartupRiff(): the boards with a
// synthesized-audio path, plus anything with a passive buzzer on a GPIO. The Mesh
// Deck's buzzer is on the LoRa Pager expansion, so it is compiled in here but
// gated at runtime by boardAudioPresent() (hal/mesh_deck_pager.h).
#if defined(DEVICE_TLORA_PAGER_TFT) || defined(DEVICE_TDECK) || defined(DEVICE_WIO_TRACKER_L2) \
    || defined(DEVICE_CARDPUTER_LORA_HAT) || defined(DEVICE_TDISPLAY_P4) \
    || defined(DEVICE_TANMATSU) || defined(DEVICE_CARDPUTER_ZERO) || (BOARD_BUZZER >= 0)
#define HAS_AUDIO_ALERTS 1
#else
#define HAS_AUDIO_ALERTS 0
#endif

// A passive buzzer driven by tone() has no amplitude control — only boards that
// synthesize or route audio can honor a volume setting. Gate the UI on this so
// the option is absent where it would do nothing rather than present and inert.
//
// The HAS_AUDIO_ALERTS term matters: this used to be "no buzzer", which is true
// of a board with a codec *and* of a board with no audio hardware whatsoever,
// so the Mesh Deck was offered a volume slider for silence.
//
// Not where the system owns the volume (HAS_SYSTEM_SETTINGS).
#define HAS_VOLUME_CONTROL (HAS_AUDIO_ALERTS && (BOARD_BUZZER < 0) && !HAS_SYSTEM_SETTINGS)

// Offer a scroll-direction preference for the trackball. Named by board rather
// than derived from HAS_TRACKBALL on purpose: the T-Deck is the only build this
// is wanted on for now, and a capability test would silently hand the option to
// the next board that declares a trackball. The Pager has one and is excluded —
// its wheel already carries direction logic of its own (kPagerWheelChatNav flips
// wheel input against j/k), so a second inversion stacked on that needs testing
// on that hardware first. Add boards here deliberately, one at a time.
// Boards that can raise KEY_BACK_BTN — "back out of this", as opposed to
// Backspace's "delete a character". The M9 has a dedicated button for it; every
// keyboard that exposes Alt as a modifier of its own reaches the same thing
// with Alt+Backspace. Only compose tells the two apart (it discards the draft
// and closes); isBackspaceKey() counts KEY_BACK_BTN, so everywhere else the
// chord behaves exactly like the Backspace it is built from.
//
// The Pager is absent because its modifier layer is Sym/Shift with no Alt, so
// there is no chord to bind. See altNavShortcut() in keyboard.cpp.
#if defined(DEVICE_M9) || defined(DEVICE_MESH_DECK) || defined(DEVICE_TDECK) \
    || defined(DEVICE_TDECK_PRO) || defined(DEVICE_CARDPUTER_LORA_HAT)
#define HAS_BACK_KEY 1
#else
#define HAS_BACK_KEY 0
#endif

#if defined(DEVICE_TDECK)
#define HAS_SCROLL_INVERT 1
#else
#define HAS_SCROLL_INVERT 0
#endif
#define MY_INVERT_SCROLL 0

// ── Bottom icon nav bar (optional) ───────────────────────────────────────────
// Where the nav bar is one of two ways to get around rather than the only one,
// it is a setting. That is every board with a keyboard, panel or no panel: the
// keys reach every destination on it either way, so the bar is a preference
// about what the bottom of the screen looks like. On a touch-only board there is
// nothing to fall back to, so the bar is not negotiable and no toggle is
// offered. UI_TOUCH_NAV_BAR / UI_TOUCH_ONLY_PROFILE live in hal/board.h, which
// config.h has already pulled in by this point.
#if UI_TOUCH_NAV_BAR && !UI_TOUCH_ONLY_PROFILE
#define HAS_NAV_BAR_TOGGLE 1
#else
#define HAS_NAV_BAR_TOGGLE 0
#endif
// Where the nav bar sits: Config -> Nav Alignment and the web config's Display
// section, on every build that has the bar. Center is the row along the bottom;
// Left and Right are the condensed column down that edge (navIsSideColumn() in
// main_lvgl.cpp). See cfgNavAlign() in config_io.h for the default.
//
// The pixel-doubled P4 in landscape is the one shape whose unset default is the
// column rather than the row: it drew the column before the setting covered
// every board, and an upgrading unit keeps looking the way it did.
#if UI_TOUCH_NAV_BAR
#define HAS_NAV_ALIGN_SETTING 1
#else
#define HAS_NAV_ALIGN_SETTING 0
#endif
#if defined(DEVICE_TDISPLAY_P4) && !UI_LARGE_PANEL_PROFILE
#define NAV_ALIGN_DEFAULT_SIDE_IN_LANDSCAPE 1
#else
#define NAV_ALIGN_DEFAULT_SIDE_IN_LANDSCAPE 0
#endif
// The default splits on whether the board has ever drawn the bar.
//
// On where it has (T-Deck, T-Deck Pro, Mesh Deck): the bar shipped on before it
// was optional, and this keeps a device that upgrades looking like the release
// it upgraded from.
//
// Off where it has not (Cardputer, M9, Pager — issue #92). A fresh install on
// those is the key-hint strip they draw today, down to the pixel; the bar
// is something the user goes and switches on. Note that this default only
// reaches a *fresh* config — a device upgrading into this firmware has
// navBarEnabled sitting in its stored blob from back when the field was written
// unconditionally, and cfgMigrateStoredConfig() in core/config_store.cpp is
// what stops that leaking through as a bar switched on by itself.
#if HAS_TOUCH
#define MY_NAV_BAR_ENABLED 1
#else
#define MY_NAV_BAR_ENABLED 0
#endif

// Config opens on a grid of section buttons (Radio & Identity, Connections,
// Display, ...), and a tap or Enter lists that section's rows, on every board.
// Two columns, three where the screen is wide enough (see buildCfgGrid()).
// Keys walk the grid the way they walk the rows, and the close key steps back
// out of a section before it closes Config.
#define UI_CFG_SECTIONS 1

// Boards whose keyboard or pad has all four arrows reaching Config as distinct
// keys: there the grid moves like a grid, Up/Down a row and Left/Right a button.
// The Cardputer ADV's ; . , / arrive as the four arrows outside typing
// (remapCardputerUiKey).
// The M9's pad folds Left/Right onto Up/Down elsewhere but not on the grid
// (m9FourWaySelection), since walking it in reading order sent Down sideways.
// The Mesh Deck's front D-pad arrives as the four arrows (meshDeckPollButtons()).
// Boards with only a wheel walk the grid in reading order (cfgMoveSelection()).
#if defined(DEVICE_TDISPLAY_P4) || defined(DEVICE_TANMATSU) || defined(DEVICE_M9) \
    || defined(DEVICE_CARDPUTER_ZERO) || defined(DEVICE_CARDPUTER_LORA_HAT) \
    || defined(DEVICE_MESH_DECK)
#define CFG_GRID_FOUR_WAY 1
#else
#define CFG_GRID_FOUR_WAY 0
#endif

// Popups drawn as grids (font size, alert sound, message colour, Node/Message
// Actions) and the slider with a checkbox under it are walked as drawn: Up/Down
// a row, Left/Right a column. The M9 and Mesh Deck pads and the Tanmatsu's,
// Cardputer ADV's and CardputerZero's arrows deliver all four directions;
// elsewhere these step through the flat index.
#if defined(DEVICE_M9) || defined(DEVICE_TANMATSU) || defined(DEVICE_CARDPUTER_ZERO) \
    || defined(DEVICE_CARDPUTER_LORA_HAT) || defined(DEVICE_MESH_DECK)
#define UI_ARROW_GRID_NAV 1
#else
#define UI_ARROW_GRID_NAV 0
#endif

// The emoji tray draws its glyphs at 26 px (the 24 px emoji slot) in 38 px
// cells rather than 20 px in 30, so they can be told apart at a glance. Needs
// the 24 px tiny_ttf instance and its glyph cache, a few KB of LVGL pool:
// the PSRAM boards' 512 KB-2 MB pools carry it easily, the Cardputer's 80 KB
// and the 128 KB internal pools keep the smaller tray.
#if defined(BOARD_HAS_PSRAM) && !defined(DEVICE_CARDPUTER_LORA_HAT)
#define EMOJI_PICKER_LARGE 1
#else
#define EMOJI_PICKER_LARGE 0
#endif

// Simplified Chinese text draws through a Noto Sans SC fallback (issue #187,
// src/cjk_font.cpp): a ~1.1 MB font, so only the boards whose app slot has the
// room for it, and never in a build without translations (I18N_ENABLED=0 is
// passed on the command line, so it is visible here without i18n.h). When 0
// the fallback faces still exist but answer nothing, and the font is not
// linked.
#ifndef CJK_FONT_ENABLED
#if (defined(DEVICE_TDECK) || defined(DEVICE_TDECK_PRO) || defined(DEVICE_TLORA_PAGER_TFT) \
     || defined(DEVICE_HELTEC_V4_EXPANSION) || defined(DEVICE_MESH_DECK) || defined(DEVICE_M9) \
     || defined(DEVICE_WIO_TRACKER_L2) || defined(DEVICE_CROWPANEL_35) || defined(DEVICE_CROWPANEL_50)) \
    && (!defined(I18N_ENABLED) || I18N_ENABLED)
#define CJK_FONT_ENABLED 1
#else
#define CJK_FONT_ENABLED 0
#endif
#endif

// A vibration motor new messages can buzz. Only the T-Display P4 has one
// driven (AW86224 LRA driver, src/hal/tdisplay_p4_haptic.cpp). The T-LoRa
// Pager's DRV2605 is wired but not driven yet. Gates the Vibration setting so
// it is absent, not inert, everywhere else.
//
// The Mesh Deck's comes with the LoRa Pager expansion (expander 0x59 P14), so
// there the row is also gated at runtime on boardHapticPresent().
#if defined(DEVICE_TDISPLAY_P4) || defined(DEVICE_MESH_DECK)
#define HAS_HAPTIC 1
#else
#define HAS_HAPTIC 0
#endif

// A notification LED that blinks while messages are unread: the Mesh Deck's
// RGB cathodes on expander 0x59 P10..P12, and the Tanmatsu's "messages" LED
// behind its coprocessor. Both are driven by meshDeckServiceLed(). Gate the
// setting on this so it is absent, not inert, everywhere else.
#if defined(DEVICE_MESH_DECK) || defined(DEVICE_TANMATSU)
#define HAS_NOTIFY_LED 1
#else
#define HAS_NOTIFY_LED 0
#endif

// A front power LED whose brightness the firmware sets: the Tanmatsu, where
// taking its LEDs into manual mode (for the messages and Wi-Fi lights) also
// hands us the power LED the coprocessor used to drive.
#if defined(DEVICE_TANMATSU)
#define HAS_POWER_LED_LEVEL 1
#else
#define HAS_POWER_LED_LEVEL 0
#endif

// Display > Channel Panel: the channel list docked beside the chat (locked,
// the default) or slid in as a drawer (unlocked). The boards whose landscape
// layout has room for both: the Tanmatsu, and the large-panel T-Display P4
// (landscape only; portrait always uses the drawer). With arrow keys, Left on
// the chat screen undocks and Right docks again (pumpKeyboardInput()). The
// Pager stays docked: its drawer code is compiled out (UI_CHANNEL_LIST_DROPDOWN).
#if UI_TANMATSU_LAYOUT || (defined(DEVICE_TDISPLAY_P4) && UI_LARGE_PANEL_PROFILE)
#define HAS_CHANNEL_PANEL_LOCK 1
#else
#define HAS_CHANNEL_PANEL_LOCK 0
#endif
// Percent; see kPowerLedLevels. Dim by default: it sits beside the screen.
#define MY_POWER_LED_PCT 10
// Mesh Deck RGB notification LED defaults.
// 0=Red, 1=Green, 2=Blue, 3=Yellow, 4=Cyan, 5=Magenta, 6=White
#define MY_NOTIFY_LED_COLOR_CHANNEL 2
#define MY_NOTIFY_LED_COLOR_DM      5

// Blinking the keyboard backlight as a message notification. Three boards have a
// backlight to blink, and they drive it very differently: the T-Deck's is
// PWM-owned by the keyboard's own ESP32-C3 and set over I2C; the Pager and
// T-Deck Pro use a plain KB_BL GPIO. The Pager only blinks while asleep; Pro
// pulses away from its Alt+B resting state whether the screen is awake or not.
//
// Deliberately NOT the M9, which looks like it belongs here and does not. Its
// keypad LEDs belong to the companion controller, and KB_REG_BACKLIGHT only sets
// the brightness that controller uses for its OWN keypress auto-light — the host
// has no way to turn the LEDs on. Verified on hardware (early ESP32-S2
// controller, hw=0x03 fw=0x10): writing 255 lights nothing, and the pattern's
// closing write of 0 disables the auto-light until the next power cycle. Wiring
// the M9 up here breaks the keypad light rather than blinking it.
#if defined(DEVICE_TDECK) || defined(DEVICE_TDECK_PRO) || defined(DEVICE_TLORA_PAGER_TFT)
#define HAS_KB_BLINK 1
#else
#define HAS_KB_BLINK 0
#endif

// The other half of that note, and the only keypad-light control the M9 does
// have: KB_REG_BACKLIGHT sets how bright its controller's own keypress
// auto-light is. That is a setting worth offering even though "hold the keypad
// lit" is not -- it is the difference between a keypad that flares in a dark
// room and one that does not, and 0 switches the auto-light off altogether.
//
// M9 only on purpose. The other backlit boards drive a GPIO they own outright
// (KB_BL) and get a plain on/off from kbBacklightEnabled instead; offering them
// a brightness they cannot vary would be a row that does nothing.
// The T-Deck joins it for a different reason: its keyboard backlight is a real
// 0..255 duty owned by the keyboard's own ESP32-C3 and set over I2C
// (tdeckKeyboardSetBacklight), and until now nothing rested it anywhere but
// dark -- it lit only for notification blinks. The level chosen here becomes its
// resting brightness, which the blink pulses away from and returns to.
//
// Not the T-Deck Pro or the Pager: both drive a plain KB_BL GPIO with
// digitalWrite, so all they have is on and off. They keep kbBacklightEnabled,
// which is a bool and says so.
// An emoji button in the compose row, on the keyboard builds where something can
// aim at it: the ones with a touch panel, plus the Pager, whose wheel steps onto
// it. The touch-only builds have carried this button all along and build it in
// their own branch of openComposePrompt().
//
// Not the M9 or the Cardputer: no panel and no pointer, so a button there would
// be something you can see and not reach. Both have a key instead -- Ctrl on the
// M9, and the Cardputer reaches the tray from the chat screen. With the Emoji Key
// setting off no key opens it, so every board gets the button and the direction
// keys reach it (composeEmojiHandleKey()).
#if !UI_TOUCH_ONLY_PROFILE && (HAS_TOUCH || defined(DEVICE_TLORA_PAGER_TFT))
#define HAS_COMPOSE_EMOJI_BTN 1
#else
#define HAS_COMPOSE_EMOJI_BTN 0
#endif

// The screens Tools opens, laid out as a column when the panel is held upright:
// a centred title, the screen's actions as a row of big buttons under it, the
// content, and the nav bar. The two portrait touch panels -- the T-Display P4
// and the Heltec V4 expansion (the R8 builds as one too). Everywhere else, and
// in landscape, they keep their header bar. Either way none of them carries a
// close X: the nav bar, which every one of them now has, is the way out.
#if defined(DEVICE_TDISPLAY_P4) || defined(DEVICE_HELTEC_V4_EXPANSION)
#define HAS_TOOL_STACK_LAYOUT 1
#else
#define HAS_TOOL_STACK_LAYOUT 0
#endif

// The Config rows for settings that were once web-config-only (kCfgGenRows in
// main_lvgl.cpp): region, TX power, MQTT broker, intervals and the rest. Not on
// the Cardputer: its 3 MB app slot is the one with no room to spare, and its web
// config (always the lite page) carries every one of these settings.
#ifndef HAS_CFG_EXTRA_ROWS
#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define HAS_CFG_EXTRA_ROWS 0
#else
#define HAS_CFG_EXTRA_ROWS 1
#endif
#endif

// Spell suggestions in the compose box (English; see src/spell.h). Turned on
// with -DHAS_SPELLCHECK=1 in platformio.ini, on the boards whose app partition
// has room for the ~115 KB word list -- every 6 MB-slot board. Not the
// Cardputer: its 3 MB slot is the one with no room to spare.
#ifndef HAS_SPELLCHECK
#define HAS_SPELLCHECK 0
#endif

// Which boards have a keyboard light with a brightness rather than a state.
//
// M9: KB_REG_BACKLIGHT sets how bright its controller's own keypress
// auto-light is -- see hal/hw_m9.h. T-Deck: a real 0..255 duty owned by the
// keyboard's ESP32-C3 and set over I2C. T-Deck Pro: a plain GPIO, driven with
// LEDC instead of digitalWrite (KB_BL_PWM_CH in hal/hw_tdeck_pro.h), where the
// level is how bright "lit" is and Alt+B still decides lit or dark -- that
// toggle is the gesture you reach for in the dark and should not have to ask
// how bright.
//
// Not the Pager: the same plain GPIO, but no keyboard-light gesture to hang a
// brightness off and a blink that only runs while the device is asleep. It
// keeps kbBacklightEnabled, a bool, and says so.
//
// T-Display P4: the keyboard expansion's SY7200A backlight, on LEDC like the
// Pro's and gated the same way -- F7 decides lit or dark, the level is how
// bright lit is. F11 steps the same levels. Its Settings row only appears with
// the keyboard attached, and points at F11 rather than opening a picker.
//
// Tanmatsu: a 0..255 duty held by its coprocessor (TANMATSU_REG_KEYBOARD_
// BACKLIGHT), lit with the screen and dark while it sleeps.
#if defined(DEVICE_M9) || defined(DEVICE_TDECK) || defined(DEVICE_TDECK_PRO) \
    || defined(DEVICE_TDISPLAY_P4) || defined(DEVICE_TANMATSU)
#define HAS_KB_BACKLIGHT_LEVEL 1
#else
#define HAS_KB_BACKLIGHT_LEVEL 0
#endif
// Defaults differ because the two boards rest in different places, and in both
// cases the default is "what this board already did".
//
// M9: full brightness, which is what its controller uses for the auto-light
// before anything writes the register. Off (0) there would be a firmware update
// darkening a keypad nobody asked it to.
//
// T-Deck: off, because its backlight has always rested dark and only lit for a
// blink. Anything else would be an update switching a light on.
//
// T-Deck Pro: full, because Alt+B already decides whether the keyboard is lit
// at all and it has always come up lit at whatever the pin could give. The
// level is only how bright that is, so full is "unchanged".
//
// Tanmatsu: Medium. Nothing set it before, and a full-duty keyboard under an
// 800x480 panel is glaring in the dark.
#if defined(DEVICE_TDECK)
#define MY_KB_BACKLIGHT_LEVEL 0
#elif defined(DEVICE_TANMATSU)
#define MY_KB_BACKLIGHT_LEVEL 160
#else
#define MY_KB_BACKLIGHT_LEVEL 255
#endif
// Keyboard light timeout (issue #104): the keyboard light goes dark after this
// long with no input, like the screen timeout does for the panel, and comes
// back with the next key or touch. The boards whose keyboard light the host
// drives: the T-Deck's I2C duty, the T-Deck Pro's and P4 expansion's LEDC pin,
// and the Pager's GPIO.
//
// Not the M9: its controller owns the keypad LEDs and already runs its own
// ~10 s keypress auto-light (KB_REG_BACKLIGHT, hal/hw_m9.h). The host cannot
// light them, so it has nothing to time out.
#if defined(DEVICE_TDECK) || defined(DEVICE_TDECK_PRO) \
    || defined(DEVICE_TLORA_PAGER_TFT) || defined(DEVICE_TDISPLAY_P4)
#define HAS_KB_LIGHT_TIMEOUT 1
#else
#define HAS_KB_LIGHT_TIMEOUT 0
#endif
// 0 = never, which is what every build before the setting did: the light
// follows the screen and its own on/off controls, and nothing else.
#define MY_KB_LIGHT_TIMEOUT_S 0
#define MY_KB_BLINK_ENABLED 1
// Flashes per notification cycle. DMs get the longer pattern: with no
// notification LED on either board, length is what distinguishes them.
#define MY_KB_BLINK_CHAN_FLASHES 1
#define MY_KB_BLINK_DM_FLASHES   2

// True on any board with a light to blink. The notification LED and the
// keyboard backlight never coexist — HAS_NOTIFY_LED is the Mesh Deck and
// Tanmatsu, HAS_KB_BLINK is the T-Deck and Pager — so the timeout below is one setting
// covering whichever of the two a board actually has.
#define HAS_LIGHT_NOTIFY (HAS_KB_BLINK || HAS_NOTIFY_LED)
// How long the light keeps reminding after a message arrives, in seconds.
// 0 = never stop, which is what every build before this setting did: blink
// until the message is read. Defaulting to anything else would silently change
// what a device in the field does the moment it takes an update.
#define MY_NOTIFY_LIGHT_TIMEOUT_S 0
#define MY_DEBUG_MONITOR    0
#define MY_DBG_ACKS         MY_DEBUG_MONITOR
#define MY_DBG_MESSAGES     MY_DEBUG_MONITOR
#define MY_DBG_GPS          MY_DEBUG_MONITOR

// ── Boot splash typography tuning ─────────────────────────────
// These scales are applied with LovyanGFX setTextSize() on top of the
// selected splash fonts. Keep near 1.0 for best bitmap-font sharpness.
#define MY_SPLASH_TITLE_SCALE      0.82f
#define MY_SPLASH_SUBTITLE_SCALE   0.72f
#define MY_SPLASH_TITLE_Y_OFFSET      0
#define MY_SPLASH_SUBTITLE_GAP_TRIM   0

// Pager-specific splash title scale (Orbitron_Light_32)
#define MY_SPLASH_PAGER_TITLE_SCALE 1.18f

// ── Display UI zones (font0 = 6×8 px) ───────────────────────
#if DEVICE_UI_VERTICAL
#define LCD_W           DEVICE_LCD_PORTRAIT_W
#define LCD_H           DEVICE_LCD_PORTRAIT_H

#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define STATUS_H         20
#define TAB_H            12
#define MSG_W           104
#define NODE_X          105
#define NODE_W           30
#define DIVIDER_X       104
#define INPUT_H          18
#elif defined(DEVICE_HELTEC_V4_EXPANSION)
#define STATUS_H         28   // top status bar
#define TAB_H            14   // channel tab bar
#define MSG_W           205   // reclaim more width from shortname-only node pane
#define NODE_X          206   // node pane left edge
#define NODE_W           34   // minimal node pane for shortname-only rows
#define DIVIDER_X       205   // 1px vertical divider
#define INPUT_H          42   // touch controls fit better in portrait
#else
#define STATUS_H         28   // top status bar
#define TAB_H            14   // channel tab bar
#define MSG_W           170   // message pane width
#define NODE_X          171   // node pane left edge
#define NODE_W           69   // node pane width
#define DIVIDER_X       170   // 1px vertical divider
#define INPUT_H          42   // touch controls fit better in portrait
#endif
#else
#define LCD_W           DEVICE_LCD_LANDSCAPE_W
#define LCD_H           DEVICE_LCD_LANDSCAPE_H

#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define STATUS_H         18
#define TAB_H            12
#define MSG_W           201
#define NODE_X          202
#define NODE_W           38
#define DIVIDER_X       201
#define INPUT_H          18
#elif defined(DEVICE_TDECK)
#define STATUS_H         32   // top status bar (slightly taller for richer status icons)
#define TAB_H            14   // channel tab bar (taller for labeled pills)
#define MSG_W           283   // reclaim most side whitespace from node pane
#define NODE_X          284   // node pane left edge
#define NODE_W           36   // compact node pane for shortname-only rows
#define DIVIDER_X       283   // 1px vertical divider
#define INPUT_H          37   // input area (typed text + touch nav buttons)
#elif defined(DEVICE_TLORA_PAGER_TFT)
#define STATUS_H         30   // taller header to avoid overlap with tab row
#define TAB_H            15   // 1.25x larger channel list tabs for pager readability
#define MSG_W           443   // reclaim most side whitespace from node pane
#define NODE_X          444   // node pane left edge
#define NODE_W           36   // compact side node pane for shortname-only rows
#define DIVIDER_X       443   // 1px vertical divider
#define INPUT_H          30   // keeps DM composer visible while maximizing chat rows
#elif UI_TOUCH_ONLY_PROFILE
#define STATUS_H         32   // top status bar (slightly taller for richer status icons)
#define TAB_H            14   // channel tab bar (taller for labeled pills)
#define MSG_W           283   // reclaim most side whitespace from node pane
#define NODE_X          284   // node pane left edge
#define NODE_W           36   // compact node pane for shortname-only rows
#define DIVIDER_X       283   // 1px vertical divider
#define INPUT_H          37   // input area (typed text + touch nav buttons)
#else
#define STATUS_H         32   // top status bar (slightly taller for richer status icons)
#define TAB_H            14   // channel tab bar (taller for labeled pills)
#define MSG_W           230   // message pane width
#define NODE_X          231   // node pane left edge
#define NODE_W           89   // node pane width
#define DIVIDER_X       230   // 1px vertical divider
#define INPUT_H          37   // input area (typed text + touch nav buttons)
#endif
#endif

#define CHAT_Y   (STATUS_H + TAB_H) // top of chat/node area
#define CHAT_H         (LCD_H - CHAT_Y - INPUT_H) // height of chat area
#define INPUT_Y        (LCD_H - INPUT_H)          // top of input area

// Base text scaling is pager-only for readability experiments.
#if defined(DEVICE_TLORA_PAGER_TFT)
#define UI_BASE_TEXT_SCALE 1.0f
#define UI_BODY_FONT       (&fonts::Font0)
#define CHAR_W            6
#define CHAR_H            8
#define DM_LINE_H         14
#else
#define UI_BASE_TEXT_SCALE 1.0f
#define UI_BODY_FONT       (&fonts::Font0)
#define CHAR_W            6
#define CHAR_H            8
#define DM_LINE_H         11
#endif
// CHAR_H is the actual font cell height used for cursor/input positioning.
// LINE_H and VISIBLE_LINES are runtime globals set at startup.
// Declared in the active UI entrypoint (main_lvgl.cpp), extern here so all modules can reference them.
extern int LINE_H;          // row stride in channel/node/settings panels
extern int VISIBLE_LINES;   // visible rows at LINE_H spacing
#define DM_VISIBLE      (CHAT_H / DM_LINE_H) // visible rows at DM_LINE_H spacing
// Channel windows now use full-width chat, so wrapping should use display width.
#if defined(DEVICE_TLORA_PAGER_TFT)
#define MSG_CHARS       53   // Pager uses wider chat glyphs; keep wraps within visible row width.
#elif defined(DEVICE_TDECK)
#define MSG_CHARS       48   // T-Deck chat now spans the main pane; allow longer pre-wrapped rows.
#elif defined(DEVICE_CARDPUTER_ZERO)
// The LCD's 320 px in both builds: they share the saved history, and the LCD
// one would cut the desktop one's longer lines short.
#define MSG_CHARS       (320 / CHAR_W)
#else
#define MSG_CHARS       (LCD_W / CHAR_W)
#endif
#define NODE_CHARS      (NODE_W / CHAR_W)   // derived chars in node pane

// ── Message storage ───────────────────────────────────────────
// Configurable LoRa channels. Ten everywhere except the Cardputer, which stays
// at eight: each channel owns a history ring of MAX_MSG_LINES x sizeof(
// DisplayLine), and that board has no PSRAM to put them in — ~3.5 KB of internal
// DRAM per channel, on a device whose first-boot AP already runs with a largest
// free block near 6.6 KB. Everywhere else the rings live in PSRAM and two more
// cost ~54 KB of eight megabytes.
//
// Nothing on the air constrains this. A Meshtastic header carries a channel
// *hash*, never a slot number, so a node with ten channels and a stock node with
// eight interoperate exactly as before; the count is local bookkeeping. See
// issue #44.
#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define MESH_CHANNELS     8
#else
#define MESH_CHANNELS    10
#endif
// The two virtual tabs sit immediately above the real channels, so they move
// with the count rather than being pinned at 8 and 9.
#define CHAN_DM          (MESH_CHANNELS)      // Direct Messages tab (virtual, local-only)
#define CHAN_LIVE        (MESH_CHANNELS + 1)  // Live feed tab (virtual, local-only)
#define CHAN_ANN   CHAN_LIVE  // Deprecated alias (kept for compatibility during refactors)
// Global: the internet-only Camillia chat (src/global_channel.h), a third
// virtual tab above DM and Live. Off on the Cardputer: one more history ring
// and a second MQTT connection do not fit beside its first-boot AP.
#ifndef GLOBAL_CHANNEL_ENABLED
#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define GLOBAL_CHANNEL_ENABLED 0
#else
#define GLOBAL_CHANNEL_ENABLED 1
#endif
#endif
#if GLOBAL_CHANNEL_ENABLED
#define CHAN_GLOBAL      (MESH_CHANNELS + 2)  // Global tab (virtual, MQTT only)
#define MAX_CHANNELS     (MESH_CHANNELS + 3)  // MESH_CHANNELS + DM + LIVE + GLOBAL
#else
// Defined, never a valid index, so shared code can compare against it.
#define CHAN_GLOBAL      (-100)
#define MAX_CHANNELS     (MESH_CHANNELS + 2)  // MESH_CHANNELS + DM + LIVE
#endif
#if defined(DEVICE_CARDPUTER_LORA_HAT)
#define MAX_MSG_LINES    64   // DRAM-sized history for Cardputer (leave headroom for Wi-Fi/tasks)
#else
#define MAX_MSG_LINES   400   // display lines per channel
#endif
#define MESH_TEXT_MAX_LEN 200
#if defined(DEVICE_CARDPUTER_LORA_HAT)
// Also shrinks several MAX_NODES-sized UI index/snapshot arrays in main_lvgl.cpp.
#define MAX_NODES         50
#else
#define MAX_NODES        250
#endif

// ── Maps ──────────────────────────────────────────────────────
// The live Locate canvas, offline z/x/y tile cache, Web Config downloader, and
// migration cleanup for obsolete state/detail map files.
//
// Off on two boards, for the same underlying reason — not enough memory to
// decode a map — reached from opposite directions:
//
//   * Cardputer: no PSRAM at all. One map costs ~490 KB transiently, more than
//     that board's entire LVGL pool. It also serves web config in lite form
//     only, so the download UI could never be reached there in any case.
//   * Heltec V4: 2 MB PSRAM shared with everything else. The live RGB565 canvas
//     plus one decoded 256x256 tile does not leave enough measured headroom.
//     Revisit if an R8 (8 MB) variant appears.
//
// Compiling it out keeps the tile worker, canvas, handlers, and downloader
// JavaScript out of images whose memory budgets are the tightest here.
#if defined(DEVICE_CARDPUTER_LORA_HAT) || defined(DEVICE_HELTEC_V4_EXPANSION)
#define HAS_STATE_MAPS 0
#else
#define HAS_STATE_MAPS 1
#endif
#define MAX_PENDING_ACK   8

// ── Battery ADC ───────────────────────────────────────────────
// BATT_ADC_PIN and BATT_DIV are board-specific above.
#ifndef BATT_ADC_PIN
#define BATT_ADC_PIN    -1
#endif
#define BATT_VMIN       3.0f   // LiPo dead (V)
#define BATT_VMAX       4.2f   // LiPo full (V)
#ifndef BATT_DIV
#define BATT_DIV        2.0f
#endif
#ifndef BATT_SENSE_ENABLE_PIN
#define BATT_SENSE_ENABLE_PIN    -1
#endif
#ifndef BATT_SENSE_ENABLE_LEVEL
#define BATT_SENSE_ENABLE_LEVEL  LOW
#endif

// ── Low-battery protection ────────────────────────────────────
// Thresholds are volts *under load*, because that is what can actually be
// measured on a running device: a cell reads lower while the radio transmits
// and the backlight is up than it does at rest, and every one of these numbers
// is compared against a sample taken in that state.
//
// BATT_VMIN above is NOT a protection threshold and never was — it is the
// bottom of the display curve, which already floors at 3.70 V -> 0%. "0% on
// screen" is therefore nowhere near empty, and BATT_CUTOFF_V is the number that
// actually decides when the device turns itself off.
//
// A board that ships a different pack chemistry overrides these in its
// hal/hw_*.h; they are only defaults.
#ifndef BATT_WARN_V
#define BATT_WARN_V      3.45f   // banner; stop starting expensive work
#endif
#ifndef BATT_CRITICAL_V
#define BATT_CRITICAL_V  3.35f   // shed load to buy receive time
#endif
#ifndef BATT_CUTOFF_V
#define BATT_CUTOFF_V    3.25f   // flush state and turn off
#endif
// Climb back this far above a threshold before leaving its tier, so a device on
// charge does not oscillate and a transmit sag does not toggle the UI.
#ifndef BATT_RECOVER_HYST_V
#define BATT_RECOVER_HYST_V 0.10f
#endif
// The boot gate deliberately trips lower than the runtime cutoff. It runs
// before the config blob is loaded, so the user's per-unit calibration trim is
// not applied yet and the reading can be off by a few percent. Refusing to boot
// a healthy device is much worse than booting a flat one for the couple of
// seconds it takes the (trimmed, debounced) runtime monitor to catch it, so the
// error is deliberately spent in that direction.
#ifndef BATT_BOOT_GATE_V
#define BATT_BOOT_GATE_V (BATT_CUTOFF_V - 0.10f)
#endif

// Whether this build can tell that external power is present. Where it cannot,
// the code says "unknown" rather than guessing — see powerMgrChargerPresent().
#ifndef POWER_HAS_CHARGER_SENSE
#if defined(DEVICE_TLORA_PAGER_TFT) || defined(DEVICE_TDECK_PRO) \
    || defined(DEVICE_CARDPUTER_LORA_HAT) || defined(DEVICE_TDISPLAY_P4) \
    || defined(DEVICE_TANMATSU)
#define POWER_HAS_CHARGER_SENSE 1
#else
#define POWER_HAS_CHARGER_SENSE 0
#endif
#endif

// Whether the cell can be measured at all. Without a reading there is nothing
// to protect against, and a cutoff driven by an invented number would be worse
// than no cutoff — so the whole path compiles out.
#ifndef HAS_BATTERY_SENSE
#if (BATT_ADC_PIN >= 0) || defined(DEVICE_TLORA_PAGER_TFT) || defined(DEVICE_TDECK_PRO) \
    || defined(DEVICE_CARDPUTER_LORA_HAT) || defined(DEVICE_MESH_DECK) \
    || defined(DEVICE_WIO_TRACKER_L2) || defined(DEVICE_TDISPLAY_P4) \
    || defined(DEVICE_TANMATSU)
#define HAS_BATTERY_SENSE 1
#else
#define HAS_BATTERY_SENSE 0
#endif
#endif

// ── Timing ───────────────────────────────────────────────────
#define CURSOR_BLINK_MS   500
// How long a unicast waits for a routing ACK before it is shown as failed.
//
// Sized against what the peer is actually doing rather than picked round. A
// Meshtastic sender retries a reliable packet NUM_RELIABLE_RETX (3) times, and
// recomputes the gap before each attempt as
//   2*airtime + (2^CWsize + 2*CWmax + 2^((CWmax+CWmin)/2))*slotTime + 4500 ms
// where CWsize scales with channel utilization. On LongFast that is roughly 7 s
// per attempt on an idle channel (~22 s to give up) but around 14 s on a
// saturated one (~43 s). The old 30 s sat inside that upper range, so a busy
// mesh could show NAKED while the peer was still legitimately retrying, and a
// later ACK would land against a record already written off.
#define ACK_TIMEOUT_MS  60000   // give up waiting for ACK after 60s
