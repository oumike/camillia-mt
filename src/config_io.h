#pragma once
// Persistent configuration import/export and runtime config model.
#include <Arduino.h>
#include "config.h"
#include "mesh_proto.h"
#include "mesh_channel_plan.h"
#include "sig_policy.h"     // SigPolicy, for packetSigPolicy
#include "cs_known.h"       // cs_known::List, for chatServerKnown

enum UiThemeFamily : uint8_t {
    UI_THEME_CAMELLIA = 0,
    UI_THEME_EVERGREEN = 1,
    UI_THEME_EARTHEN = 2,
    UI_THEME_SOLARIZED = 3,
    UI_THEME_CRIMSON = 4,
    UI_THEME_SCARLET_POP = 5,
    UI_THEME_INK_WASH = 6,
    UI_THEME_LAVENDAR_FIELDS = 7,
    UI_THEME_WILD_FLOWERS = 8,
    UI_THEME_QUIET_LUXURY = 9,
    UI_THEME_MORNING_DEW = 10,
    UI_THEME_WINTER_CHILL = 11,
    UI_THEME_CAMELLIA_BLACK = 12,
    UI_THEME_COUNT = 13
};

enum UiThemeMode : uint8_t {
    UI_MODE_DARK = 0,
    UI_MODE_LIGHT = 1
};

static inline bool uiThemeForcesDark(uint8_t theme) {
    return theme == UI_THEME_CAMELLIA_BLACK;
}

static inline bool cfgChatStyleAllowed(int style) {
    if (style < CHAT_STYLE_CLASSIC || style > CHAT_STYLE_MAX) return false;
#if !HAS_CHAT_BUBBLE_STYLE_OPTION
    if (style == CHAT_STYLE_BUBBLES) return false;
#endif
#if !HAS_CHAT_IRC_STYLE_OPTION
    if (style == CHAT_STYLE_IRC) return false;
#endif
    return true;
}

static inline uint8_t cfgCoerceChatStyle(int style) {
    return cfgChatStyleAllowed(style) ? (uint8_t)style : (uint8_t)MY_CHAT_STYLE;
}

// ── User-built themes ────────────────────────────────────────────────────────
// A theme is four authored colors plus a light/dark mode; everything else in
// the running palette is derived from them (see applyUiThemePalette). That is
// what makes a builder practical at all: the user picks four, the firmware
// computes the other thirty-one.
//
// Mode is not cosmetic here. It selects the text, dim-text and on-accent
// constants — the caret, body copy and label colors — so the same four colors
// read completely differently under it. It is the one field a user must get
// right for their theme to be legible.
#define UI_CUSTOM_THEME_SLOTS    4
#define UI_CUSTOM_THEME_NAME_MAX 16   // 15 chars + NUL

// Custom themes live in their own id range rather than extending
// UiThemeFamily, so built-ins can still be added up to 31 without renumbering
// what users have already saved. cfg.uiTheme holds one of these directly.
#define UI_THEME_CUSTOM_BASE     32

struct UiCustomTheme {
    char     name[UI_CUSTOM_THEME_NAME_MAX];
    uint16_t bgMain;     // rgb565, same four the presets carry
    uint16_t panelBg;
    uint16_t panelAlt;
    uint16_t accent;
    uint8_t  mode;       // UI_MODE_DARK / UI_MODE_LIGHT
    uint8_t  used;       // 0 = empty slot
};

static inline bool uiThemeIsCustom(uint8_t theme) {
    return theme >= UI_THEME_CUSTOM_BASE
        && theme < (UI_THEME_CUSTOM_BASE + UI_CUSTOM_THEME_SLOTS);
}

static inline int uiThemeCustomSlot(uint8_t theme) {
    return uiThemeIsCustom(theme) ? (int)(theme - UI_THEME_CUSTOM_BASE) : -1;
}

static inline uint8_t uiThemeFromCustomSlot(int slot) {
    return (uint8_t)(UI_THEME_CUSTOM_BASE + slot);
}

// True for any theme id this build can actually resolve to a palette — a
// built-in, or a custom slot that currently holds a theme. Everything that
// used to clamp uiTheme into 0..UI_THEME_COUNT-1 asks this instead, because
// that clamp silently rewrites a custom selection to Camillia Dark.
bool uiThemeIdValid(uint8_t theme);

// ── Custom theme store ───────────────────────────────────────────────────────
// Kept in its own NVS blob rather than appended to RhinoConfig. The settings
// struct is append-only with a documented history of fields landing in old
// trailing padding, and a fixed theme array in it could never be resized; here
// the slot count is just a constant, and a stored blob shorter than the current
// array leaves the extra slots empty.
void uiCustomThemesLoad();

// nullptr when the slot is out of range or empty.
const UiCustomTheme *uiCustomThemeGet(int slot);

// Number of slots currently holding a theme (not an index bound — slots can be
// freed out of order, so iterate all UI_CUSTOM_THEME_SLOTS and test each).
int uiCustomThemeCount();

// -1 when every slot is taken.
int uiCustomThemeFirstFree();

// slot < 0 stores into the first free slot. Returns the slot written, or -1 if
// there was no room. Persists immediately: a theme the user just named is not
// something to lose to a battery pull.
int uiCustomThemeSave(int slot, const UiCustomTheme &theme);

// Clearing the slot a theme is *selected* from is the caller's problem to
// notice — uiThemeIdValid() goes false for it, and the palette falls back.
bool uiCustomThemeDelete(int slot);

// ── Share codes ──────────────────────────────────────────────────────────────
// A theme as one hex string, for pasting between devices. Layout, all bytes
// hex-encoded uppercase with no separators:
//
//   0      version (0x01)
//   1      mode
//   2..13  bgMain, panelBg, panelAlt, accent as RGB888 triples
//   14     name length (0..15)
//   15..   name, ASCII
//   last   XOR of every preceding byte
//
// RGB888 rather than the stored RGB565 so a code round-trips through a browser
// color picker without drifting; the low bits are dropped on the way into the
// slot either way.
#define UI_CUSTOM_THEME_CODE_MAX 80   // 2 * (17 + 15) + NUL, rounded up

bool uiCustomThemeEncode(const UiCustomTheme &theme, char *out, size_t outLen);
bool uiCustomThemeDecode(const char *code, UiCustomTheme &out);

// Runtime config (loaded from SD or defaulted from compile-time #defines)
// Parse a node id written as "!aabbccdd", "0xaabbccdd" or bare hex. Returns 0
// for anything that names no node (empty, "none", "0"), which is how every
// optional node-id setting spells "unset". Shared so the YAML importer and the
// web form cannot disagree about what a user typed.
uint32_t parseNodeIdText(const char *val);

struct RhinoConfig {
    char     nodeLong[40];
    char     nodeShort[5];
    uint32_t nodeIdOverride;  // 0 = derive from MAC; non-zero = use this as myNodeId
    // Derive the node ID from the public key the way Meshtastic 2.8 does
    // (crc32 of the 32-byte Curve25519 public key) instead of from the WiFi MAC.
    // Off by default and never flipped by an upgrade: the ID is our identity on
    // the mesh, so changing it makes every peer see a brand-new node.
    // nodeIdOverride still wins over this — an explicit number is an explicit
    // number.
    bool     nodeIdFromPubKey;
    bool    gpsEnabled;           // use hardware GPS when available
    int32_t latI, lonI, alt;      // manual / last-known position (fallback)
    float   loraFreq, loraBw;
    uint8_t loraSf, loraCr, loraPower, loraHopLimit;
    uint8_t modemPreset;   // ModemPreset enum; drives loraBw/loraSf/loraCr on boot
    uint8_t  deviceRole;          // 0=CLIENT … 10=TAK_TRACKER
    uint8_t  rebroadcastMode;     // 0=ALL, 1=ALL_SKIP_DECODING, 2=LOCAL_ONLY, 3=KNOWN_ONLY
    bool     okToMqtt;            // set Data.bitfield OK_TO_MQTT bit on outgoing packets
    bool     ignoreMqtt;          // drop received packets with via_mqtt flag set
    uint32_t nodeInfoIntervalS;   // NodeInfo broadcast period (s), default 900
    uint32_t posIntervalS;        // Position broadcast period (s), default 1800
    uint32_t gpsPollIntervalS;    // GPS polling period (s), 0 = every loop
    char     region[12];          // Meshtastic region string, e.g. "US"

    // Device (additional)
    char     tzDef[48];

    // WiFi (web config)
    bool     wifiEnabled;        // master switch; gates web config + MQTT bridge
    char     wifiSsid[64];
    char     wifiPass[64];
    bool     webCfgAuthEnabled;  // require login for web config; off by default
    char     webCfgPass[64];

    // Display
    uint8_t  brightness;         // backlight percent, 10..100 in 10% steps
    uint32_t screenOnSecs;
    uint8_t  displayUnits;       // 0=METRIC, 1=IMPERIAL
    // Retired: compass north-up and flip-screen were stored and exported but
    // never read by anything. Kept as bytes so every later offset, and so the
    // stored blob of every existing device, stays where it is.
    uint8_t  _retiredCompassNorthTop;
    uint8_t  _retiredFlipScreen;
    bool     splashMelodyEnabled;
    uint8_t  msgAlertSound;      // 0=DEFAULT, 1=CHIRPY, 2=BASS, 3=OFF
    uint8_t  uiTheme;            // UiThemeFamily
    uint8_t  uiMode;             // UiThemeMode
    uint8_t  chatStyle;          // 0=CLASSIC, 1=BUBBLES, 2=OUTLINE, 3=IRC (applies live)
    uint8_t  chatNameStyle;      // 0=SHORT (4-char), 1=LONG (full node name) in chat
    bool     chatColorsEnabled;  // classic mode: use per-node text colors
    uint8_t  userMsgColor;       // own-message color: 0..15 = basic palette index,
                                 // 0xFE = custom (userMsgCustomRgb),
                                 // 0xFF = adaptive default (theme yellow/amber)
                                 // -- see src/user_msg_colors.h

    // Retired: the phone-pairing Bluetooth settings (enabled / pairing mode /
    // fixed PIN). This firmware has no BLE peripheral role, so nothing ever
    // read them. Same types as before, so the blob layout is unchanged.
    uint8_t  _retiredBtEnabled;
    uint8_t  _retiredBtMode;
    uint32_t _retiredBtFixedPin;

    // Network
    char     ntpServer[48];
    bool     mqttEnabled;
    char     mqttServer[64];
    char     mqttUser[32];
    char     mqttPass[48];
    char     mqttRoot[48];
    bool     mqttEncryption;
    bool     mqttMapReport;
    uint16_t mqttPort;           // broker TCP port (8883 TLS, 1883 plaintext)
    // Retired: MQTT over TLS. This firmware has no TLS client, so the flag
    // could only ever claim something untrue. Kept as a byte for the layout.
    uint8_t  _retiredMqttTls;

    // Power
    bool     isPowerSaving;
    // Retired: light-sleep-after and minimum-wake seconds, reserved for a
    // deeper sleep tier that never shipped. isPowerSaving above is live.
    uint32_t _retiredLsSecs;
    uint32_t _retiredMinWakeSecs;

    // Module: Telemetry
    bool     telDeviceEnabled;
    uint32_t telDeviceIntervalS;
    bool     telEnvEnabled;
    uint32_t telEnvIntervalS;

    // Module: Neighbor Info
    bool     neighborInfoEnabled;
    uint32_t neighborInfoIntervalS;
    bool     neighborInfoOverLora;

    // Retired: the canned-messages module was never implemented. Kept as
    // bytes for the blob layout, like the retired fields above.
    uint8_t  _retiredCannedEnabled;
    char     _retiredCannedMessages[200];

    // Module: camillia chat server client (CHAT_SERVER_MODE_*). Was the bool
    // snfClientEnabled (Meshtastic Store & Forward client, removed): same byte,
    // and an old `true` (1) reads as CHAT_SERVER_MODE_AUTO, so devices that had
    // the client on keep a client on.
    uint8_t  chatServerMode;

    // Firmware updates
    bool     otaAutoCheckEnabled; // check for a newer release once per boot

    // Node management
    bool     nodeArchiveEnabled;  // preserve nodes evicted from the full table to SD
    bool     autoFavoriteEnabled; // auto-favorite nodes within autoFavoriteRangeM
    uint32_t autoFavoriteRangeM;  // auto-favorite distance threshold, meters

    // Chat display
    // Retired: chat line spacing. Row heights come from fontSize; nothing
    // laid out from this. Kept as a byte for the layout.
    uint8_t  _retiredChatSpacing;
    uint8_t  fontSize;      // 0=Small, 1=Medium (default), 2=Large, 3=Extra Large (chat + DM)

    // Serial debug categories
    bool     debugAcks;
    bool     debugMessages;
    bool     debugGps;

    // APPEND-ONLY BELOW. Settings are stored as one NVS blob of this struct
    // (see kCfgBlobVersion in core/config_store.cpp): a shorter stored blob is
    // copied into the front of the struct and anything newer keeps its default
    // here. Inserting or reordering a field silently misreads every existing
    // device's settings — add at the end, or bump the blob version.
    //
    // "At the end" is stricter than it looks: a new field must start at an
    // offset >= the PREVIOUS sizeof(RhinoConfig), not merely after the previous
    // last member. The stored blob is sizeof() bytes long, so it includes the
    // old struct's *trailing padding*, and the load memcpy's all of it over the
    // front of the struct. A field placed in those pad bytes is overwritten
    // with the old padding value instead of keeping its compiled default.
    //
    // That is not hypothetical: loraRxBoostedGain was first added at offset 879
    // against an old sizeof of 880, so it came back false on every device with
    // saved settings and quietly disabled RX boosted gain. Hence the explicit
    // pad below — keep new fields underneath it.
    uint8_t  volumePct;     // notification volume, 0..100 in 10% steps
    uint8_t  timeSource;    // TIME_SOURCE_AUTO / TIME_SOURCE_MANUAL
    uint8_t  _reservedPad0; // was trailing padding when sizeof was 880
    // SX1262 RX boosted gain. Worth ~2 dB of sensitivity for roughly 2 mA of
    // extra receive current — and the radio is in RX essentially all the time,
    // so this is a continuous cost. On by default to preserve existing range.
    bool     loraRxBoostedGain;
    // Stop the web config server after this many seconds with no HTTP request.
    // A connected station with modem power-save disabled (which web config
    // requires) is one of the largest continuous draws on the device, and it
    // otherwise runs until the user remembers to turn it off. 0 disables the
    // timeout.
    uint32_t webCfgIdleTimeoutS;
    // Park the GPS in standby between position samples (period = gpsPollIntervalS).
    // Off by default: the standby command dialect cannot be probed at runtime,
    // so this stays opt-in until verified on a given unit. See gpsSetDutyCycle().
    bool     gpsDutyCycleEnabled;
    // Pad past what was trailing padding when the struct ended at
    // gpsDutyCycleEnabled, so the custom-modem block below starts at an offset
    // no smaller than the old sizeof and keeps its defaults on an upgrade.
    // Same trap as _reservedPad0 above.
    uint8_t  _reservedPad1[3];
    // Custom (non-preset) modem settings. When loraUsePreset is false the four
    // fields below drive loraBw/loraSf/loraCr/loraFreq instead of modemPreset;
    // modemPreset is still kept so switching back restores the last preset.
    bool     loraUsePreset;    // true = derive from modemPreset (the default)
    uint8_t  loraCustomSf;     // LORA_SF_MIN..LORA_SF_MAX
    uint8_t  loraCustomCr;     // LORA_CR_MIN..LORA_CR_MAX (denominator of 4/n)
    uint8_t  loraCustomSlot;   // 1-based frequency slot; 0 = hash channel name
    uint16_t loraCustomBwKhz;  // Meshtastic bandwidth code (31 = 31.25, 62 = 62.5)
    // Same trap as _reservedPad0/_reservedPad1: the struct's alignment is 4, so
    // it ended with up to 3 bytes of trailing padding that the stored blob
    // includes. Four bytes clears that whatever the exact old sizeof was, so the
    // field below starts past it and keeps its default on an upgrade.
    uint8_t  _reservedPad2[4];
    // User battery-voltage trim, in parts per thousand away from the measured
    // value: 0 = uncalibrated, +25 reads 2.5% high. Set on-device by comparing
    // the reading against a meter (Battery Calibration in Settings). This is the
    // per-unit companion to the board-level BATT_CAL: divider tolerance and ADC
    // offset differ from unit to unit, and a voltage read a tenth of a volt off
    // moves the displayed percentage by tens of points on the flat part of the
    // Li-ion curve.
    int16_t  battCalTrim;
    // Covers the trailing padding that followed battCalTrim, same trap as the
    // pads above.
    uint8_t  _reservedPad3[2];
    // Shuffles which palette entry each node id hashes to for its chat color.
    // The palette has ten entries and node ids are arbitrary, so two nodes you
    // talk to can land on the same color; changing this re-rolls every
    // assignment at once. 0 is the original mapping, so devices that never ask
    // for a reshuffle keep the colors they have always had.
    uint32_t chatColorSalt;
    // Retired: the notification LED master switch. Each LED color has its own
    // Off now (notifyLedColorChannel / notifyLedColorDm), which is what every
    // reader uses. Kept as a byte for the blob layout.
    uint8_t  _retiredNotifyLedEnabled;
    // Flip the trackball's scroll direction (HAS_SCROLL_INVERT boards). Applied
    // where the trackball is read, so it moves lists, the chat and every slider
    // together and leaves j/k alone — those are letters with a fixed meaning,
    // not a pointing device.
    bool     invertScroll;
    // Covers the trailing padding that followed invertScroll in older blobs.
    // Keep this pad ahead of new fields so appended settings start after the
    // previous struct size and retain their compiled defaults on upgrade.
    uint8_t  _reservedPad4[4];
    // Mesh Deck RGB notification LED colors.
    // 0=Red, 1=Green, 2=Blue, 3=Yellow, 4=Cyan, 5=Magenta, 6=White
    uint8_t  notifyLedColorChannel;
    uint8_t  notifyLedColorDm;
    // Whether this node puts its coordinates on the mesh at all. Off suppresses
    // every POSITION_APP transmission — the scheduled broadcast and the manual
    // announce alike — regardless of where the fix would have come from (live
    // GPS, the last-known self position, or the configured fixed coordinates).
    // Distinct from gpsEnabled, which only chooses whether the GPS hardware is
    // one of those sources. Defaults on, matching every build before it existed.
    bool     shareLocation;
    // Blink the keyboard backlight while a message or DM is unread. Only
    // meaningful where HAS_KB_BLINK; the field is unconditional so the blob
    // layout does not differ between boards.
    bool     kbBlinkEnabled;
    // Covers the trailing padding that followed kbBlinkEnabled. The struct
    // aligns to 4 and kbBlinkEnabled is one byte at some offset X, so the old
    // sizeof was at most X+4 — three pad bytes put the fields below at X+4 or
    // later either way, which is what keeps their defaults on an upgrade. Same
    // trap as the pads above.
    uint8_t  _reservedPad5[3];
    // How many times the keyboard backlight flashes per notification cycle,
    // 1..3 (KB_FLASHES_MIN..MAX). Split by kind because the count is the only
    // thing telling the two apart on a board with no notification LED: the
    // defaults, 1 and 2, are the counts that were hardcoded before these were
    // settings.
    uint8_t  kbBlinkChanFlashes;
    uint8_t  kbBlinkDmFlashes;
    // Covers the trailing padding that followed kbBlinkDmFlashes — same trap as
    // the pads above. Two uint8_t at the end of a 4-aligned struct leave up to
    // three bytes the old blob still carries, and positionPrecision landing in
    // them would load as 0 on every existing device. Zero is not a harmless
    // value here: it would read as "keep no bits of the coordinate".
    uint8_t  _reservedPad6[3];
    // Bits of latitude/longitude actually transmitted, Meshtastic's
    // position_precision. 32 = exact; lower values round the coordinate to a
    // coarser grid before it leaves the device. See kPositionPrecisions.
    uint8_t  positionPrecision;
    // Same trailing-padding trap as every pad above: positionPrecision is one
    // byte at the end of a 4-aligned struct, so the stored blob carries up to
    // three bytes past it that the load memcpy's straight over anything placed
    // there. Three pad bytes put the field below at or past the old sizeof.
    uint8_t  _reservedPad7[3];
    // How long the notification LED / keyboard backlight keeps reminding after
    // a message arrives, in seconds. 0 = never stop. See kNotifyLightTimeouts.
    uint16_t notifyLightTimeoutS;
    // Two pad bytes for the same trailing-padding reason as every pad above:
    // notifyLightTimeoutS is a uint16_t at the end of a 4-aligned struct, so the
    // stored blob can carry two bytes past it. This puts the flag below at or
    // past the old sizeof either way.
    uint8_t  _reservedPad8[2];
    // Decode and display MeshBeacon (port 37) advertisements from other meshes.
    // Receive-only; see MY_MESH_BEACON_LISTEN.
    bool     meshBeaconListen;
    // The camillia chat server's node id (0 = none). This slot was the pinned
    // Store-and-Forward router (snfRouterNodeId) before that client was removed;
    // an S&F router there is not a chat server, so it is cleared once on
    // upgrade -- see chatServerFlags.
    //
    // No _reservedPad here on purpose, unlike every field above: those are
    // bools and uint8_ts that would have landed inside the old blob's trailing
    // padding. This is a uint32_t, and its natural 4-alignment already places
    // it at offset 940 — exactly the previous sizeof(RhinoConfig), with
    // meshBeaconListen at 938. Verified by compiling both layouts on the host.
    uint32_t chatServerNodeId;
    // Battery indicator format: BATT_DISPLAY_PERCENT / BATT_DISPLAY_VOLTAGE.
    // Lands at the previous sizeof(RhinoConfig) because snfRouterNodeId above
    // is a uint32_t that ends flush with it — verified on the host, same check
    // the pads above document. Default 0 (PERCENT) also happens to be what an
    // upgraded device reads out of the old blob's absent bytes, so existing
    // units keep today's behavior either way.
    uint8_t  battDisplayMode;
    // For whoever appends next: battDisplayMode is one byte at the end of a
    // 4-aligned struct, so the stored blob carries three bytes past it that the
    // load memcpy's straight over anything placed there.
    uint8_t  _reservedPad9[3];
    // Base URL of the elevation endpoint used by the terrain line-of-sight
    // feature (Node Actions -> LOS). Must be plain http:// — this firmware has
    // no TLS client, so an https:// address cannot be reached at all. Empty is
    // the default and means "not configured": the LOS modal says so instead of
    // failing with a network error that looks like a bug.
    //
    // Safe at the end: _reservedPad9 above consumes the old struct's trailing
    // padding, so this array starts exactly at the previous sizeof(RhinoConfig)
    // and keeps its compiled default on an upgraded device. 96 is a multiple of
    // 4, so the struct stays 4-aligned and the next appender needs no new pad.
    char     losElevServer[96];
    // ── External BLE (HID over GATT) keyboard ───────────────────────────────
    // The device as the HID *host*, connecting out to a keyboard. Nothing to do
    // with the retired phone-pairing fields above, which described the
    // opposite role -- the device as a peripheral a phone pairs to.
    //
    // Safe at the end for the usual reason: losElevServer is a char[96], a
    // multiple of 4, so the struct has no trailing padding for these to land in
    // and an upgraded device reads its compiled defaults for all of them. The
    // block below is itself 56 bytes, so the struct stays 4-aligned and the
    // next appender needs no new pad.
    char     bleKbdAddr[20];     // "aa:bb:cc:dd:ee:ff", empty = nothing paired
    char     bleKbdName[32];     // advertised name, for the settings row
    bool     bleKbdEnabled;      // off by default: the stack costs internal DRAM
    uint8_t  bleKbdAddrType;     // BLE_ADDR_*; random static is the common case
    uint8_t  _reservedPad10[2];
    // Bottom icon nav bar on boards that have both a keyboard and a touch panel
    // (HAS_NAV_BAR_TOGGLE — the T-Deck today). Off restores the key-hint strip
    // that bar replaced. Ignored where the bar is not optional: a touch-only
    // board has no keys to fall back to, so it always draws the bar.
    //
    // Safe at the end: the BLE block above ends on a 4-byte boundary, so the
    // struct had no trailing padding for this to land in and an upgraded device
    // reads its compiled default. Defaults on, which is what every T-Deck that
    // took the firmware introducing the bar already sees.
    bool     navBarEnabled;
    // Release channel the OTA check follows: OTA_CHANNEL_STABLE or _ALPHA.
    //
    // Placed in what used to be _reservedPad11, which the note below warned is
    // copied over by an older blob's trailing padding rather than keeping its
    // compiled default. That is safe for exactly this field and no other: the
    // config struct lives in static storage, so those padding bytes are zero,
    // and zero is OTA_CHANNEL_STABLE — the value an upgrading device should
    // have. A field whose correct upgrade default is non-zero cannot go here.
    uint8_t  otaChannel;
    // Show SD-archived (evicted) nodes on the Nodes screen, below the live ones.
    // Separate from nodeArchiveEnabled because the two are different questions:
    // whether to keep the history at all, and whether the node list is a
    // live-mesh view or a record of everything ever heard. Ignored where the
    // board has no SD slot, or no card is in it.
    //
    // Off by default, on a fresh device and an upgraded one alike.
    //
    // Placed in what used to be _reservedPad12 under the same rule otaChannel
    // above documents: an upgrading device reads zero here, not the compiled
    // default. Zero is "off", which is the wanted default, so the two agree —
    // a field whose default were On could not go here.
    bool     nodeArchiveShow;
    // Unattended auto-update period: OTA_AUTO_UPDATE_OFF, or one of the 1/6/12/
    // 24 hour settings. One byte rather than a bool plus an interval, so the
    // disabled state and the stored default are the same value.
    //
    // Takes the last byte of that same padding, under the rule otaChannel and
    // nodeArchiveShow above document: an upgrading device reads zero here, not
    // the compiled default. Zero is OTA_AUTO_UPDATE_OFF, which is exactly what
    // every existing device must come up with -- a device that has never been
    // told to update itself unattended must not start doing so because it took
    // a firmware update. A field whose wanted default were non-zero could not
    // go here.
    //
    // For whoever appends next: that padding is now fully consumed. There is no
    // spare byte left before the old struct size, so the next field must be
    // appended past the members below and follows the plain append-only rule.
    uint8_t  otaAutoUpdatePeriod;

    // ── Lock screen ──────────────────────────────────────────────────────────
    // Appended past _reservedPad12 deliberately, not placed in it. These are the
    // case the note above rules out: both want a non-zero default, and a field
    // inside that padding reads zero on an upgraded device however it is
    // declared. Beyond the old struct size the append-only rule applies instead
    // — a shorter stored blob simply stops, and these keep their compiled
    // defaults on a device upgrading into this firmware.
    //
    // Every backlit display except Cardputer acts on them (FEATURE_LOCK_SCREEN).
    // The T-Deck Pro's sleep clock is a different thing that happens to look
    // similar: there the overlay *is* the sleeping state, because e-paper holds
    // an image at zero power. On a backlit LCD the lock screen is a lit state
    // that has to be paid for and therefore has to end.

    // How long the lock screen stays lit before the panel is put out for real.
    // 300..3600 (5..60 min); 0 means never — stay on the lock screen until the
    // wake button is pressed. Ignored entirely when lockScreenEnabled is false.
    uint32_t lockScreenOffSecs;

    // False restores the pre-lock-screen behaviour exactly: the wake-button hold
    // and the idle timeout both put the panel straight out, and no overlay is
    // ever built.
    bool     lockScreenEnabled;

    // Whether the wall clock reads 12-hour with AM/PM or 24-hour, everywhere a
    // time is shown to a person: the chat header, message timestamps, the
    // sleep/lock clock, Device Info and the archived-node detail. Machine-facing
    // output is deliberately excluded -- export filenames, the messages CSV and
    // the discovery JSON stay ISO-ish 24-hour, because those are read by tools.
    //
    // Placed in what was lockScreenEnabled's trailing padding, under the same
    // rule otaChannel and nodeArchiveShow above document: an upgrading device
    // reads zero here, not the compiled default. Zero is CLOCK_FORMAT_24H, the
    // format every build before this setting used, so the two agree -- a field
    // whose wanted default were 12-hour could not go here.
    uint8_t  clockFormat;
    // Backlight percent while the lock screen is up, as opposed to `brightness`
    // above, which is the level the UI itself runs at. A glance surface is read
    // from across a room for two seconds at a time; it does not need the level
    // you chose for reading messages, and on a lit LCD that difference is most
    // of what the lock screen costs in battery.
    //
    // Placed in the padding under the same rule the fields above document -- an
    // upgrading device reads zero here, not the compiled default -- and this is
    // the one field where zero needs no special pleading at all.
    // cfgCoerceBrightness() clamps anything below BRIGHTNESS_PCT_MIN up to it,
    // so a zero read out of an old blob resolves to 10%, which is exactly the
    // wanted default. Always read this through cfgCoerceBrightness().
    uint8_t  lockScreenBrightness;
    // Panel orientation: 0 = landscape, 1 = portrait, 2 = portrait rotated
    // 180 degrees. Used by the Heltec, Wio Tracker L2 and T-Display P4 runtime
    // orientation builds; other boards read their shape from the build.
    //
    // Spends the reserved byte the note above describes, and is the rare field
    // that wants exactly what that note warns about: an upgrading device reads
    // zero here, and zero is landscape, which is what every build before this
    // setting ran unless it was the separate vertical firmware. Those units are
    // carried across by the standalone `uiOrient` NVS key instead -- this field
    // is the mirror of that key, not its home, because the settings blob is
    // unpacked long after the panel has already been rotated. Written by
    // persistConfigToPrefs() and re-read in applyLoadedConfigInvariants().
    uint8_t  uiOrientation;
    // Base URL of the weather proxy (Tools -> Weather). Plain http:// only,
    // for the same reason losElevServer above is: no TLS client. Defaults to
    // MY_WEATHER_SERVER; empty means "off" and the screen says so rather than
    // failing with a network error that looks like a bug. See docs/WEATHER.md.
    //
    // This starts at offset 1112, which is exactly what sizeof(RhinoConfig) was
    // before it existed — measured, not assumed: uiOrientation sits at 1111 and
    // is one byte, and the struct had no trailing padding to spare. So it does
    // NOT land in an old blob's padding, and the usual caveat about reading
    // zeros there does not apply: an upgrading device leaves these bytes alone
    // and keeps the compiled default, which is what lets the default above be a
    // real address rather than only reaching fresh installs.
    char     weatherServer[96];

    // ── Keyboard backlight ───────────────────────────────────────────────────
    // Whether the lit keyboard is on, for the boards that have one and let the
    // user turn it off (the T-Deck Pro's Alt+B today). It was a plain runtime
    // bool that reset to on at every boot, so a device deliberately set dark
    // came back lit after a reboot or a flash -- which on a board people carry
    // in a pocket is the setting they most wanted kept.
    //
    // Safe at the end: weatherServer is a char[96], a multiple of 4, so the
    // struct has no trailing padding for this to land in and an upgraded device
    // keeps the compiled default. On rather than off, which is what every build
    // before this setting came up as.
    bool     kbBacklightEnabled;
    // For whoever appends next: kbBacklightEnabled is one byte at the end of a
    // 4-aligned struct, so the stored blob carries three bytes past it that the
    // load memcpy's straight over anything placed there.
    uint8_t  _reservedPad13[3];

    // ── Stored-config epoch ──────────────────────────────────────────────────
    // Which set of one-shot migrations the stored settings have already been
    // through. Not the blob *format* version — that is kCfgBlobVersion in
    // core/config_store.cpp, and bumping it throws every setting away. This is
    // for the narrower case where the layout is fine but the meaning of a field
    // has changed and an existing device needs fixing up once.
    //
    // How it tells old from new is the append-only rule working in reverse. A
    // blob written before this field existed simply stops short of it, so
    // loadConfigFromPrefs() plants CFG_EPOCH_UNSET here before the memcpy and
    // anything that does not overwrite it is by definition a pre-epoch blob.
    // A blob written since carries its own value and comes back as it went in.
    // cfgInitDefaults() sets CFG_EPOCH_CURRENT, because a fresh config has
    // nothing to migrate and every migration's outcome is already its default.
    //
    // Safe at the end: _reservedPad13 above consumes the old struct's trailing
    // padding, so this starts at exactly the previous sizeof(RhinoConfig).
    uint8_t  cfgEpoch;
    // For whoever appends next: cfgEpoch is one byte at the end of a 4-aligned
    // struct, so the stored blob carries three bytes past it that the load
    // memcpy's straight over anything placed there. Same trap as every pad
    // above.
    uint8_t  _reservedPad14[3];

    // ── M9 keypad auto-light brightness ────────────────────────────────────
    // How bright the M9's companion controller lights the keypad after a
    // keypress, 0..255, written to KB_REG_BACKLIGHT. Not an on/off control and
    // deliberately not named like one: the LEDs belong to that controller, which
    // lights them for ~10 s per keypress and cannot be told to hold them on. See
    // the note on KB_REG_BACKLIGHT in hal/hw_m9.h.
    //
    // 0 is a real setting rather than "unset": it disables the auto-light
    // altogether, and does so until the next power cycle, which is why the UI
    // says as much when it is chosen.
    //
    // Unconditional rather than #if defined(DEVICE_M9), like the notify LED colors and
    // kbBlinkEnabled above, so the blob layout does not differ between boards.
    //
    // Safe at the end: _reservedPad14 above consumes the struct's trailing
    // padding, so this starts at exactly the previous sizeof(RhinoConfig) and an
    // upgrading device keeps the compiled default rather than reading a zero --
    // which matters here more than usual, since zero is the one value that turns
    // the keypad light off until the device is power-cycled.
    uint8_t  kbBacklightLevel;

    // ── UI language (issue #99) ──────────────────────────────────────────────
    // Index into UiLang (src/i18n.h): 0 English, 1 Spanish, ... Applied at boot
    // with i18nSetLang(); TR() does the rest.
    //
    // The first of the three pad bytes that used to follow kbBacklightLevel,
    // and deliberately so -- this is the one field that wants what the pad
    // warning describes. A blob written before this field carries zeros here,
    // and zero is English, which is what every build before it showed. The
    // struct size and every offset are unchanged.
    uint8_t  uiLanguage;
    // ── T-Display P4 antenna ─────────────────────────────────────────────────
    // Which antenna the board's SKY13453 selector routes the LoRa radio to.
    // Only kP4AntennaExternal means the external socket; every other value --
    // including whatever an older build left in this pad byte -- is the
    // on-board antenna. Keying the PA into an empty socket can damage the radio,
    // so an unknown value must never read as "external". Ignored off the P4.
    //
    // Deliberately not in the YAML export: it describes this unit's hardware,
    // and restoring a backup onto a unit with nothing in the socket must not
    // be able to select it without the confirmation the UI asks for.
    uint8_t  p4Antenna;
    // For whoever appends next: one pad byte remains, and the stored blob
    // carries whatever older builds wrote into it. Past it is the old
    // sizeof(RhinoConfig), where a new field is safe.
    uint8_t  _reservedPad15[1];

    // ── Compose spell suggestions ────────────────────────────────────────────
    // The row of corrections over the compose box (src/spell.h). On by default,
    // English UI only, and ignored on builds without HAS_SPELLCHECK --
    // unconditional like the board-specific fields above, so the blob layout
    // does not differ between boards.
    //
    // Safe at the end: _reservedPad15 above consumes the old struct's trailing
    // padding, so this starts at exactly the previous sizeof(RhinoConfig), and
    // an upgrading device keeps the compiled default (on) rather than reading
    // a zero. It could not have gone into _reservedPad15 itself for exactly
    // that reason.
    bool     spellCheckEnabled;

    // ── Web config Files tab ─────────────────────────────────────────────────
    // Browse, upload, download, copy and delete on device storage from the full
    // web config. Off by default: the tab can read the saved config, channel
    // keys and WiFi password, so turning it on is a deliberate act on the
    // device (Config -> Web Files).
    //
    // Takes the first of what was _reservedPad16[3]. Older blobs carry whatever
    // sat in that pad byte, so only kWebFilesOn means on -- the same guard
    // p4Antenna uses -- and any other value, a stray zero included, reads off.
    // Deliberately not in the YAML export, for the same reason it is off by
    // default: restoring a backup must not open the device's files.
    uint8_t  webFilesEnabled;
    // Chat server flags: CHAT_SERVER_FLAGS_MAGIC in the high nibble, bit0 =
    // the server was set manually (replaced only by Automatic Find), bit1 =
    // Automatic Find (CHAT_SERVER_FLAG_AUTO_FIND). Takes the
    // first of what was _reservedPad16[2]; older blobs carry whatever sat in
    // that pad byte, so a missing magic means "not migrated": the node id is
    // cleared and the flags reset (applyLoadedConfigInvariants).
    uint8_t  chatServerFlags;
    // For whoever appends next: one pad byte remains, carrying whatever older
    // builds wrote into it. Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad16[1];

    // ── Wardrive log ─────────────────────────────────────────────────────────
    // Append every radio sighting, with our GPS fix, to /camillia/wardrive.csv
    // (src/wardrive_log.h). Off by default, like the node archive.
    //
    // Safe at the end: _reservedPad16 above keeps the old struct's trailing
    // padding, so this starts at exactly the previous sizeof(RhinoConfig) and an
    // upgrading device keeps the compiled default.
    bool     wardriveLogEnabled;
    // ── Nav bar alignment ────────────────────────────────────────────────────
    // Where the nav bar sits: kNavAlignCenter is the row along the bottom,
    // kNavAlignLeft / kNavAlignRight the condensed column down that edge. Any
    // other value -- 0, or whatever an older build left in this byte -- is
    // unset and resolves to the board's default (cfgNavAlign()).
    //
    // This was navSide, which only the pixel-doubled P4 read in landscape, as
    // 'R' for right and anything else for left. 'R' is kept as kNavAlignRight,
    // so a unit set to Right stays there; one left on its default Left reads
    // unset, which on that board in landscape is still the left column.
    uint8_t  navAlign;
    // For whoever appends next: two pad bytes remain, carrying whatever older
    // builds wrote into them. Past them is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad17[2];

    // ── Keyboard light timeout (issue #104) ──────────────────────────────────
    // Seconds with no input before the keyboard light goes dark; 0 = never.
    // See kKbLightTimeouts. Ignored on builds without HAS_KB_LIGHT_TIMEOUT.
    //
    // Safe at the end: _reservedPad17 above keeps the old struct's trailing
    // padding, so this starts at exactly the previous sizeof(RhinoConfig) and
    // an upgrading device keeps the compiled default (never).
    uint16_t kbLightTimeoutS;
    // Was chatBlinkSecs, the Message Blink setting. New messages no longer
    // blink (they carry a dot until read), so nothing reads it; kept so the
    // fields after it stay where stored blobs have them. May hold an old value.
    uint8_t  _retiredChatBlinkSecs;
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad18[1];

    // ── Packet signature policy ──────────────────────────────────────────────
    // Which received packets to accept given their XEdDSA signature: a SigPolicy
    // (src/sig_policy.h), the same values as Meshtastic 2.8.1's
    // SecurityConfig.packet_signature_policy. Compatible (0) is the default
    // there and here.
    //
    // Safe at the end: _reservedPad18 above keeps the old struct's trailing
    // padding, so this starts at exactly the previous sizeof(RhinoConfig) and
    // an upgrading device keeps the compiled default.
    uint8_t  packetSigPolicy;
    // ── Vibration (HAS_HAPTIC boards: the T-Display P4) ──────────────────────
    // The style new messages buzz with, HapticStyle (src/hal/tdisplay_p4_haptic.h)
    // with HAPTIC_CFG_MAGIC in the high nibble; read it through cfgHapticStyle().
    // Takes the first of what was _reservedPad19[3]. Older blobs carry whatever
    // sat in that pad byte, so a missing magic reads as unset: the default
    // style, Pulse. Unconditional, like the other board-specific fields, so the
    // blob layout does not differ between boards.
    uint8_t  hapticStyle;
    // For whoever appends next: two pad bytes remain, carrying whatever older
    // builds wrote into them. Past them is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad19[2];

    // ── Status light brightness (HAS_POWER_LED_LEVEL boards: the Tanmatsu) ──
    // Shown as "Status Lights": scales the power and Wi-Fi LEDs together.
    // Percent, one of kPowerLedLevels; 0 = off. Read it through
    // cfgCoercePowerLedPct(). Unconditional like the other board fields.
    //
    // Safe at the end: _reservedPad19 above fills the old struct out to a 4-byte
    // boundary, so this starts at exactly the previous sizeof(RhinoConfig) and
    // an upgrading device keeps the compiled default.
    uint8_t  powerLedPct;
    // ── Channel panel lock (HAS_CHANNEL_PANEL_LOCK boards: Tanmatsu, P4 landscape) ──
    // Locked docks the channel list beside the chat; unlocked makes it the
    // sliding drawer. The arrow keys on the chat screen also change it. Read it through cfgChannelPanelLocked(). Locked is the
    // default, so only kChannelPanelUnlocked means unlocked -- the pad byte
    // this took from older builds, whatever it holds, reads as locked.
    uint8_t  channelPanelLock;
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad20[2];

    // ── Custom own-message colour ────────────────────────────────────────────
    // 0xRRGGBB, used when userMsgColor == USER_MSG_COLOR_CUSTOM. Kept while
    // another colour is chosen, so switching back to Custom restores it.
    //
    // Safe at the end: _reservedPad20 above fills the old struct out to a 4-byte
    // boundary, so this starts at exactly the previous sizeof(RhinoConfig) and
    // an upgrading device keeps the compiled default.
    uint32_t userMsgCustomRgb;

    // ── Mesh beacon broadcast (all boards) ───────────────────────────────────
    // Sends our own MeshBeacon (port 37) on meshBeaconTargetPreset's default
    // channel every meshBeaconIntervalH hours. Read through
    // cfgCoerceMeshBeacon(): target is a PRESET_* index (>= PRESET_COUNT reads
    // as PRESET_LONG_FAST), interval one of {1,2,3,6,12,24}, message at most
    // 60 bytes on a UTF-8 boundary. Offer PSK puts our primary key in the
    // beacon; off unless chosen.
    //
    // Safe at the end: userMsgCustomRgb above is a uint32_t, so the old struct
    // had no trailing padding and this starts at exactly the previous
    // sizeof(RhinoConfig). An older blob stops short of it, so an upgrading
    // device keeps the compiled defaults — and an all-zero tail reads as the
    // defaults too: off, PRESET_LONG_FAST (== 0), no PSK, interval 0 -> 1 h.
    bool     meshBeaconBroadcast;
    uint8_t  meshBeaconTargetPreset;
    bool     meshBeaconOfferPsk;
    uint8_t  meshBeaconIntervalH;
    char     meshBeaconMessage[61];
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad21[3];

    // ── Licensed (amateur) mode ──────────────────────────────────────────────
    // Read through cfgCoerceLicensed(): callSign is normalised (A-Z, 0-9, '/',
    // 1..15 chars) or cleared, and licensedMode cannot stay on without one or on
    // a build without FEATURE_LICENSED_MODE. While on, rebroadcastMode is forced
    // to LOCAL_ONLY. licTxHold is set when a ham region had to be dropped (mode
    // turned off, or the radio cannot reach the band), so the UI can say why the
    // region changed; it is not exported to YAML.
    //
    // Safe at the end: _reservedPad21 fills the old struct out, so this starts
    // at exactly the previous sizeof(RhinoConfig). An older blob stops short,
    // and an upgrading device keeps the compiled defaults; an all-zero tail
    // reads as off, no call sign, no hold.
    bool     licensedMode;
    char     callSign[16];
    bool     licTxHold;
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad22[2];

    // ── On-screen buttons (all boards; live on UI_TOUCH_ONLY_PROFILE) ───────
    // 1 = Keyboard only: the touch layout's action-button rows are hidden while
    // a keyboard is present. Anything else reads as Show. Read it through
    // cfgKeyboardOnlyButtons().
    //
    // Safe at the end: _reservedPad22 fills the old struct out, so this starts
    // at exactly the previous sizeof(RhinoConfig). An older blob stops short,
    // and an upgrading device keeps the compiled default; zero reads as Show.
    uint8_t  onScreenButtons;
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad23[3];

    // ── Global channel (src/global_channel.h) ────────────────────────────────
    // The internet-only Camillia chat on its own fixed broker. On by default;
    // the chat's Actions -> Disable turns it off, device settings and the web
    // config turn it back on. Unconditional, so the blob layout does not
    // differ between boards; ignored where GLOBAL_CHANNEL_ENABLED is 0.
    //
    // Safe at the end: _reservedPad23 fills the old struct out, so this starts
    // at exactly the previous sizeof(RhinoConfig). An older blob stops short,
    // and an upgrading device keeps the compiled default (on).
    bool     globalEnabled;
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad24[3];

    // Global's Channel Actions toggles, the counterparts of ChannelKey::muted
    // and ::shareLocation (Global has no CHANNEL_KEYS slot). Both default off
    // -- Location as on every non-primary mesh channel. Start at the previous
    // sizeof(RhinoConfig), so an older blob keeps those defaults.
    bool     globalMuted;
    bool     globalShareLocation;
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad25[2];

    // Global's Join messages toggle (Channel Actions): "<name> has joined the
    // chat." lines, local only. Default on; starts at the previous
    // sizeof(RhinoConfig), so an older blob keeps that default.
    bool     globalJoinMsgs;
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad26[3];

    // ── Mesh Deck LoRa Pager module (DEVICE_MESH_DECK with a Pager fitted) ──
    // Which Pager is fitted: kPagerModuleStd (E22-900M22S) or kPagerModule1W
    // (E22-900M30S, external PA). The radio cannot tell them apart, so the
    // user says; it decides the gain added to every shown TX power
    // (radioPaGainDb()). loraPower stays chip dBm either way. Read through
    // cfgPagerModule(). Unconditional, like the other board fields.
    //
    // Safe at the end: _reservedPad26 fills the old struct out, so this starts
    // at exactly the previous sizeof(RhinoConfig). An older blob stops short
    // and keeps the default; zero reads as the standard Pager.
    uint8_t  pagerModule;
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad27[3];

    // LoRa Pager 1W high power: 0 (default) lets the PA run to full output;
    // non-zero caps the output at the standard Pager's MESH_POWER dBm
    // (radioChipDbmMax()). Ignored unless a Pager 1W is fitted. Read through
    // cfgPagerHighPower(). Starts at the previous sizeof(RhinoConfig), so an
    // older blob stops short and keeps high power on.
    uint8_t  pagerPowerLimit;
    uint8_t  _reservedPad28[3];

    // Chat servers this node has used, newest first (Config → Chat Server Node
    // → Use previous servers). Starts at the previous sizeof(RhinoConfig), so
    // an older blob stops short and keeps the empty default.
    cs_known::List chatServerKnown;

    // Quick-settings panel tiles, one qtog::Id per slot. May hold 0xFF or an id
    // this board lacks: read through qtog::sanitizeSlots(). Starts at the
    // previous sizeof(RhinoConfig), so an older blob stops short and keeps the
    // default tiles.
    uint8_t  quickToggles[5];
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad29[3];

    // Whether a key may open the emoji tray (Config → Device & Firmware → Emoji
    // Key). Off: no key does, and the message box always has its emoji button,
    // reachable by the direction keys. Starts at the previous
    // sizeof(RhinoConfig), so an older blob stops short and keeps the default, on.
    bool     emojiKeyEnabled;
    // For whoever appends next: the struct's trailing padding, spelled out.
    // Past it is the old sizeof(RhinoConfig).
    uint8_t  _reservedPad30[3];
};

// Brings the mesh beacon broadcast fields back into range: run after a blob
// load and after a YAML import. Never substitutes a usable preset for one this
// radio cannot run — that is the scheduler's call, not the loader's.
void cfgCoerceMeshBeacon(RhinoConfig &cfg);

// Licensed-mode backstop: run wherever cfgCoerceMeshBeacon() runs, before
// applyPresetParams(). Clears an invalid call sign, drops licensed mode without
// one (or without FEATURE_LICENSED_MODE), moves a region this config may not
// use back to MY_REGION (setting licTxHold if it was a ham region), and forces
// rebroadcastMode to LOCAL_ONLY while licensed. wasLicensed: the config was
// licensed before this change (an import); if it no longer is, loraPower is
// clamped to the region's limit, as exitLicensedMode() does.
void cfgCoerceLicensed(RhinoConfig &cfg, bool wasLicensed = false);

static constexpr uint8_t kChannelPanelUnlocked = 0xA5;
inline bool cfgChannelPanelLocked(const RhinoConfig &c) {
    return c.channelPanelLock != kChannelPanelUnlocked;
}
inline void cfgSetChannelPanelLocked(RhinoConfig &c, bool locked) {
    c.channelPanelLock = locked ? 0 : kChannelPanelUnlocked;
}

inline bool cfgKeyboardOnlyButtons(const RhinoConfig &c) {
    return c.onScreenButtons == 1;
}
inline void cfgSetKeyboardOnlyButtons(RhinoConfig &c, bool on) {
    c.onScreenButtons = on ? 1 : 0;
}

static constexpr uint8_t kPagerModuleStd = 0;   // LoRa Pager, E22-900M22S
static constexpr uint8_t kPagerModule1W  = 1;   // LoRa Pager 1W, E22-900M30S
inline uint8_t cfgPagerModule(const RhinoConfig &c) {
    return c.pagerModule == kPagerModule1W ? kPagerModule1W : kPagerModuleStd;
}
inline bool cfgPagerHighPower(const RhinoConfig &c) { return c.pagerPowerLimit == 0; }
inline void cfgSetPagerHighPower(RhinoConfig &c, bool on) { c.pagerPowerLimit = on ? 0 : 1; }

// Vibration style codes, as cfgHapticStyle() returns them. Same values as
// HapticStyle in src/hal/tdisplay_p4_haptic.h, which only the P4 compiles.
static constexpr uint8_t HAPTIC_CFG_MAGIC   = 0xB0;
static constexpr uint8_t HAPTIC_CFG_OFF     = 0;
static constexpr uint8_t HAPTIC_CFG_PULSE   = 1;
static constexpr uint8_t HAPTIC_CFG_COUNT   = 5;   // Off, Pulse, Gentle, Long, Heartbeat
inline uint8_t cfgHapticStyle(const RhinoConfig &c) {
    if ((c.hapticStyle & 0xF0) != HAPTIC_CFG_MAGIC) return HAPTIC_CFG_PULSE;
    const uint8_t s = c.hapticStyle & 0x0F;
    return s < HAPTIC_CFG_COUNT ? s : HAPTIC_CFG_PULSE;
}
inline void cfgSetHapticStyle(RhinoConfig &c, uint8_t style) {
    c.hapticStyle = (uint8_t)(HAPTIC_CFG_MAGIC |
                              (style < HAPTIC_CFG_COUNT ? style : HAPTIC_CFG_PULSE));
}
// YAML and the web form: "off", "pulse", "gentle", "long", "heartbeat".
const char *hapticStyleKey(uint8_t style);
// Any case; anything unrecognised is Pulse.
uint8_t hapticStyleParse(const char *v);

#define CHAT_SERVER_MODE_OFF     0
#define CHAT_SERVER_MODE_AUTO    1
#define CHAT_SERVER_MODE_MANUAL  2
#define CHAT_SERVER_FLAGS_MAGIC  0xA0
#define CHAT_SERVER_FLAG_MANUAL  0x01
#define CHAT_SERVER_FLAG_AUTO_FIND 0x02   // Automatic Find Chat Server

static constexpr uint8_t kP4AntennaExternal = 0x5A;
inline bool cfgP4AntennaExternal(const RhinoConfig &c) {
    return c.p4Antenna == kP4AntennaExternal;
}

// RhinoConfig::uiOrientation and the "uiOrient" key; see s_uiOrient in
// src/ui/04_power_header.inc.
enum : uint8_t {
    UI_ORIENT_LANDSCAPE    = 0,
    UI_ORIENT_PORTRAIT     = 1,
    UI_ORIENT_PORTRAIT_180 = 2,
    UI_ORIENT_COUNT        = 3,
};

// Letters rather than 0..2: an old pad byte must read as unset, not as a choice.
static constexpr uint8_t kNavAlignUnset  = 0;
static constexpr uint8_t kNavAlignLeft   = 0x4C;   // 'L'
static constexpr uint8_t kNavAlignCenter = 0x43;   // 'C'
static constexpr uint8_t kNavAlignRight  = 0x52;   // 'R', navSide's old "right"

enum NavAlign : uint8_t { NAV_ALIGN_LEFT, NAV_ALIGN_CENTER, NAV_ALIGN_RIGHT };

// The alignment in force. Unset is Center everywhere but the pixel-doubled P4
// held landscape, which drew the left column before this was a setting
// (NAV_ALIGN_DEFAULT_SIDE_IN_LANDSCAPE). uiOrientation is the mirror of the
// boot orientation, so the web config resolves it the same way the screen does.
inline NavAlign cfgNavAlign(const RhinoConfig &c) {
    if (c.navAlign == kNavAlignLeft)   return NAV_ALIGN_LEFT;
    if (c.navAlign == kNavAlignCenter) return NAV_ALIGN_CENTER;
    if (c.navAlign == kNavAlignRight)  return NAV_ALIGN_RIGHT;
#if NAV_ALIGN_DEFAULT_SIDE_IN_LANDSCAPE
    if (c.uiOrientation == 0) return NAV_ALIGN_LEFT;
#endif
    return NAV_ALIGN_CENTER;
}

inline uint8_t navAlignCode(NavAlign a) {
    return a == NAV_ALIGN_LEFT ? kNavAlignLeft
         : a == NAV_ALIGN_RIGHT ? kNavAlignRight : kNavAlignCenter;
}

inline const char *navAlignKey(NavAlign a) {   // YAML and the web form
    return a == NAV_ALIGN_LEFT ? "left" : a == NAV_ALIGN_RIGHT ? "right" : "center";
}

// "left" / "center" / "right", any case; anything else is unset.
inline uint8_t navAlignParse(const char *v) {
    if (!v) return kNavAlignUnset;
    if (!strcasecmp(v, "left"))   return kNavAlignLeft;
    if (!strcasecmp(v, "center") || !strcasecmp(v, "centre")) return kNavAlignCenter;
    if (!strcasecmp(v, "right"))  return kNavAlignRight;
    return kNavAlignUnset;
}

// Not 1: a pad byte left at 1 by some older write must not open the Files tab.
static constexpr uint8_t kWebFilesOn = 0xA5;
inline bool cfgWebFilesEnabled(const RhinoConfig &c) {
    return c.webFilesEnabled == kWebFilesOn;
}

// ── Keypad auto-light levels ──────────────────────────────────────────
// Four stops rather than a free 0..255: the value sets the brightness of a light
// that comes on by itself for a few seconds, and nobody needs to tell those
// apart at single-step resolution.
struct KbBacklightOption {
    uint8_t     level;
    const char *label;
};
extern const KbBacklightOption kKbBacklightLevels[];
extern const int kKbBacklightLevelCount;

// Label for a stored value, listed or not, so a hand-edited YAML renders.
const char *kbBacklightLevelName(uint8_t level);
// Nearest listed stop, for anything arriving from outside.
uint8_t cfgCoerceKbBacklightLevel(int level);

// ── Stored-config epochs ─────────────────────────────────────────────────────
// 0 is reserved and never assigned: it is what a blob that predates cfgEpoch
// reads as, which is exactly the signal the migrations need.
#define CFG_EPOCH_UNSET   0
// 1 — the nav bar became a setting on the boards with no touch panel (issue
// #92). Their stored navBarEnabled was written as true by every build before
// this one, and must not come back as a bar switching itself on.
#define CFG_EPOCH_NAV_BAR 1
// Bump this, and add a case to cfgMigrateStoredConfig(), whenever a stored
// field needs fixing up once on an upgrade.
#define CFG_EPOCH_CURRENT CFG_EPOCH_NAV_BAR

// ── Position precision (imprecise location) ──────────────────────────────────
// Meshtastic's imprecise-location scheme, and deliberately bit-compatible with
// it: keeping N of the 32 bits of a degrees*1e7 coordinate snaps it to a grid
// of 2^(32-N) units, and the transmitted point is re-centred in that cell so
// the error is symmetric rather than always north-east of the truth. The
// receiving node is told how many bits are real via Position.precision_bits, so
// other firmware can draw the uncertainty instead of trusting a false fix.
//
// Distances are the cell size at the equator for latitude (1 degree ~ 111 km);
// longitude cells narrow toward the poles, so the real error is never worse
// than the label says.
//
// One difference from Meshtastic worth knowing: theirs is per channel
// (ChannelSettings.module_settings.position_precision), so a node can be exact
// on a private channel and coarse on a public one. Ours is one device-wide
// setting applied to every position we send.
struct PositionPrecisionOption {
    uint8_t     bits;
    const char *label;
};
extern const PositionPrecisionOption kPositionPrecisions[];
extern const int kPositionPrecisionCount;

// Label for a stored precision value; falls back to the exact-location label so
// an unknown value never renders as blank.
const char *positionPrecisionLabel(uint8_t bits);

// Nearest supported value, for anything that arrives from outside (YAML, the
// web form, an older blob). Never returns 0: "share nothing" is shareLocation's
// job, and having two settings mean it invites them to disagree.
uint8_t positionPrecisionCoerce(uint8_t bits);

// Keyboard-blink flash counts. Three is the practical ceiling: at 60 ms lit and
// 90 ms dark a fourth flash runs the pattern past 500 ms, and the whole cycle
// repeats every second.
#define KB_FLASHES_MIN 1
#define KB_FLASHES_MAX 3

static inline uint8_t cfgCoerceKbFlashes(int n) {
    if (n < KB_FLASHES_MIN) return KB_FLASHES_MIN;
    if (n > KB_FLASHES_MAX) return KB_FLASHES_MAX;
    return (uint8_t)n;
}

// ── Light-notification timeout ───────────────────────────────────────────────
// How long the notification LED or keyboard backlight keeps reminding after a
// message lands. Never (0) is the default and is what the firmware has always
// done: repeat until the message is read.
//
// The clock restarts on every arrival, so a busy channel keeps the light going
// and silence lets it lapse.
struct NotifyLightTimeoutOption {
    uint16_t    secs;
    const char *label;
};
extern const NotifyLightTimeoutOption kNotifyLightTimeouts[];
extern const int kNotifyLightTimeoutCount;

// Label for a stored value; falls back to the Never label so an unrecognised
// value never renders blank.
const char *notifyLightTimeoutName(uint16_t secs);

// Snaps to the nearest listed value. A hand-edited YAML saying 120 comes back
// as 60, which is the price of a row that can always reproduce what it shows:
// an arbitrary value would display as something the user could not cycle back
// to. Never (0) is only chosen by an exact 0, so no small number rounds a
// timeout away into "never stop".
uint16_t cfgCoerceNotifyLightTimeout(long secs);

// ── Keyboard light timeout (issue #104) ──────────────────────────────────────
// How long the keyboard light stays lit with no input. Never (0) is the default:
// the light follows the screen and its own controls, as it always has.
struct KbLightTimeoutOption {
    uint16_t    secs;
    const char *label;
};
extern const KbLightTimeoutOption kKbLightTimeouts[];
extern const int kKbLightTimeoutCount;

// Label for a stored value; Never for anything unrecognised.
const char *kbLightTimeoutName(uint16_t secs);

// Snaps to the nearest listed value, the same way cfgCoerceNotifyLightTimeout()
// does and for the same reasons: only an exact 0 means never.
uint16_t cfgCoerceKbLightTimeout(long secs);

// ── Power LED brightness ─────────────────────────────────────────────────────
// Stepped percent levels for the power and Wi-Fi LEDs, Off last like the other
// stepped lists. Values, not indices, are stored.
struct PowerLedOption {
    uint8_t     pct;
    const char *label;
};
extern const PowerLedOption kPowerLedLevels[];
extern const int kPowerLedLevelCount;

// Label for a stored value; Custom for anything off the list.
const char *powerLedLevelName(uint8_t pct);

// Snaps to the nearest listed level. Only an exact 0 (or nonsense) means off,
// so no small value rounds the light away.
uint8_t cfgCoercePowerLedPct(int pct);

// How the local battery reads where it is shown as a single number: the chat
// header indicator and the web status chip. Percentage comes off a Li-ion SOC
// curve, and on the flat part of that curve a tenth of a volt swings it by tens
// of points — voltage mode shows the number the curve was derived from instead.
//
// An enum rather than a bool so a later "percent + voltage" mode does not need
// a second field. Does not affect transmitted telemetry, the Device Info panel
// or the calibration modal, all of which show both numbers by design.
enum BattDisplayMode : uint8_t {
    BATT_DISPLAY_PERCENT = 0,
    BATT_DISPLAY_VOLTAGE = 1,
};
#define BATT_DISPLAY_MAX 1

// How a wall-clock time is written where a person reads it. 24-hour is 0 so an
// upgraded device, which reads zero out of the old blob's trailing padding for
// clockFormat, keeps the format every earlier build used.
//
// An enum rather than a bool for the same reason BattDisplayMode is one: a later
// "24-hour with seconds" would otherwise need a second field.
enum ClockFormat : uint8_t {
    CLOCK_FORMAT_24H = 0,
    CLOCK_FORMAT_12H = 1,
};
#define CLOCK_FORMAT_MAX 1

static inline uint8_t cfgCoerceClockFormat(int v) {
    return (v == CLOCK_FORMAT_12H) ? CLOCK_FORMAT_12H : CLOCK_FORMAT_24H;
}

// Where the wall clock comes from. AUTO is NTP when there's a network path and
// GPS otherwise; MANUAL means the user set it and nothing may overwrite it.
enum : uint8_t {
    TIME_SOURCE_AUTO   = 0,
    TIME_SOURCE_MANUAL = 1,
};

static inline uint8_t cfgCoerceTimeSource(int v) {
    return (v == TIME_SOURCE_MANUAL) ? TIME_SOURCE_MANUAL : TIME_SOURCE_AUTO;
}

// How long web config may sit idle before it shuts itself down, in seconds.
// 0 means never, which the server already understands (gIdleTimeoutMs is
// documented "0 = never expire" and the expiry check is gated on it).
//
// Anything else is clamped into a sane band rather than taken at face value:
// this arrives from an HTTP form and from YAML import, and a one-second timeout
// would close the page faster than it could be read — a setting that can be
// used to make the UI unusable should not be settable to that by a typo.
static inline uint32_t cfgCoerceWebCfgIdle(long secs) {
    if (secs <= 0) return 0;                 // never
    if (secs < 60) return 60;                // a minute is the shortest useful
    if (secs > 86400UL) return 86400UL;      // a day; past this it IS "never"
    return (uint32_t)secs;
}

// Exhaustive states for a binary three-channel RGB indicator: seven non-empty
// R/G/B combinations plus Off. Mesh Deck drives these channels as GPIO, not
// constant-current outputs, so brightness controls or additional hues such as
// orange would promise hardware states this path cannot produce.
enum : uint8_t {
    NOTIFY_LED_COLOR_RED = 0,
    NOTIFY_LED_COLOR_GREEN = 1,
    NOTIFY_LED_COLOR_BLUE = 2,
    NOTIFY_LED_COLOR_YELLOW = 3,
    NOTIFY_LED_COLOR_CYAN = 4,
    NOTIFY_LED_COLOR_MAGENTA = 5,
    NOTIFY_LED_COLOR_WHITE = 6,
    NOTIFY_LED_COLOR_OFF = 7,
};

static inline uint8_t cfgCoerceNotifyLedColor(int v) {
    if (v < NOTIFY_LED_COLOR_RED) return NOTIFY_LED_COLOR_BLUE;
    if (v > NOTIFY_LED_COLOR_OFF) return NOTIFY_LED_COLOR_BLUE;
    return (uint8_t)v;
}

// Clamps a notification volume to range and snaps it to the nearest 10% step,
// mirroring cfgCoerceBrightness. Shared by the on-device slider, the web form
// and YAML import so an out-of-range value from any source lands somewhere sane.
static inline uint8_t cfgCoerceVolume(int pct) {
    if (pct < VOLUME_PCT_MIN) return VOLUME_PCT_MIN;
    if (pct > VOLUME_PCT_MAX) return VOLUME_PCT_MAX;
    return (uint8_t)(((pct + VOLUME_PCT_STEP / 2) / VOLUME_PCT_STEP) * VOLUME_PCT_STEP);
}

// Clamps a backlight percentage to the supported range and snaps it to the
// nearest 10% step. Shared by the on-device slider, the web form and YAML
// import so an out-of-range value from any source lands somewhere sane.
static inline uint8_t cfgCoerceBrightness(int pct) {
    if (pct < BRIGHTNESS_PCT_MIN) return BRIGHTNESS_PCT_MIN;
    if (pct > BRIGHTNESS_PCT_MAX) return BRIGHTNESS_PCT_MAX;
    return (uint8_t)(((pct + BRIGHTNESS_PCT_STEP / 2) / BRIGHTNESS_PCT_STEP)
                     * BRIGHTNESS_PCT_STEP);
}

// ── Lock screen dwell ────────────────────────────────────────────────────────
// How long the lock screen may stay lit, in seconds. Zero is a value, not an
// out-of-range input: it means "never put the panel out", and has to survive
// every path that touches this field. Everything else is clamped to 5..60
// minutes and snapped to a five-minute step, so the on-device slider, the web
// form and a hand-edited YAML file cannot disagree about what is storable.
#define LOCK_SCREEN_OFF_SECS_MIN  30U      // 30 sec
#define LOCK_SCREEN_OFF_SECS_MAX  3600U    // 60 min
#define LOCK_SCREEN_OFF_NEVER     0U

static inline uint32_t cfgCoerceLockScreenOffSecs(uint32_t secs) {
    if (secs == LOCK_SCREEN_OFF_NEVER) return LOCK_SCREEN_OFF_NEVER;
    if (secs < LOCK_SCREEN_OFF_SECS_MIN) return LOCK_SCREEN_OFF_SECS_MIN;
    if (secs > LOCK_SCREEN_OFF_SECS_MAX) return LOCK_SCREEN_OFF_SECS_MAX;
    // Below five minutes the ladder is three hand-picked steps rather than a
    // regular interval, so snapping has to choose the nearest of them. Rounding
    // to the five-minute grid the way the rest of the range does would push
    // every one of them straight back up to 5 min, which is the setting they
    // exist to get away from.
    if (secs < 300U) {
        if (secs <= 45U)  return 30U;
        if (secs <= 90U)  return 60U;
        if (secs <= 210U) return 120U;
        return 300U;
    }
    return ((secs + 150U) / 300U) * 300U;
}

// The auto-favorite radius is stored in meters but always entered and shown in
// the display's own units, so its default is whichever round value reads as
// "1.00" there: 1 km metric, 1 mile imperial.
static inline uint32_t cfgDefaultAutoFavRangeM(uint8_t displayUnits) {
    return (displayUnits != 0) ? MY_AUTOFAV_RANGE_MI_M : MY_AUTOFAV_RANGE_KM_M;
}

// True while the radius is still one of the two defaults — i.e. nobody has
// typed a value of their own. Only then may a units change re-round it; a
// deliberate 2.5 mi has to survive becoming 4.02 km.
static inline bool cfgAutoFavRangeIsDefault(uint32_t rangeM) {
    return rangeM == MY_AUTOFAV_RANGE_KM_M || rangeM == MY_AUTOFAV_RANGE_MI_M;
}

// Next value for RhinoConfig::chatColorSalt. The increment is the golden-ratio
// constant: odd, so repeated presses walk 2^32 distinct salts rather than
// cycling back, and large enough that consecutive salts scatter node ids
// differently instead of shifting them by one palette slot.
static inline uint32_t cfgNextChatColorSalt(uint32_t current) {
    return current + 0x9E3779B9u;
}

// Battery-voltage trim, in parts per thousand. The range is wide enough for a
// bad divider (a 1% resistor pair plus ADC offset lands within a few percent;
// 20% covers a wrong-value resistor) and narrow enough that a fat-fingered
// setting cannot turn a 3.7 V cell into a plausible-looking 2 V one.
#define BATT_CAL_TRIM_MIN   (-200)
#define BATT_CAL_TRIM_MAX   (200)
#define BATT_CAL_TRIM_STEP  (5)     // 0.5% per key press

static inline int16_t cfgCoerceBattCalTrim(int permille) {
    if (permille < BATT_CAL_TRIM_MIN) return BATT_CAL_TRIM_MIN;
    if (permille > BATT_CAL_TRIM_MAX) return BATT_CAL_TRIM_MAX;
    return (int16_t)permille;
}

// Trim -> the multiplier applied to a measured battery voltage.
static inline float cfgBattCalScale(int16_t trim) {
    return 1.0f + (float)cfgCoerceBattCalTrim(trim) / 1000.0f;
}

// Backlight percent -> LGFX setBrightness() duty (0-255).
static inline uint8_t cfgBrightnessDuty(uint8_t pct) {
    return (uint8_t)((cfgCoerceBrightness(pct) * 255 + 50) / 100);
}

// The device roles this firmware offers. Values are the canonical Meshtastic
// enum positions (Config.DeviceConfig.Role) so they stay wire-compatible.
//   0 = CLIENT, 1 = CLIENT_MUTE, 5 = TRACKER, 8 = CLIENT_HIDDEN,
//   12 = CLIENT_BASE
// Any other role is coerced to CLIENT.
//
// The infrastructure roles stay out on purpose. ROUTER and ROUTER_LATE change
// how the whole mesh routes around a node, and REPEATER — deprecated upstream in
// 2.7.11 for punching holes in the rebroadcast chain — originates nothing at
// all. A node that claims one changes other people's routing, not just its own
// behaviour.
//
// CLIENT_BASE is the exception because its reach is the owner's own: it relays
// like ROUTER_LATE only for packets from or to the nodes it has favorited, and
// like CLIENT for everyone else (relay_policy.h). It is for a powered node in
// the attic or window boosting its owner's handhelds, which is why only some
// boards suggest it (UI_OFFER_CLIENT_BASE).
static inline uint8_t cfgCoerceDeviceRole(uint8_t role) {
    return (role == 1 || role == 5 || role == 8 || role == 12) ? role : 0;
}

// Derives loraFreq/loraBw/loraSf/loraCr from cfg.region and cfg.modemPreset.
// Call after any config load to ensure radio params are consistent.
void applyPresetParams(RhinoConfig &cfg);

// Initialise from compile-time defaults. Call once before sdBegin().
void cfgInitDefaults(RhinoConfig &cfg);

// Serialise cfg (and CHANNEL_KEYS[], plus the identity keypair) to YAML,
// appending into out. The output carries the node's private key — an exported
// config is a secret, not just a settings file.
// ── Remembered WiFi networks (export/import bridge) ──────────────────────────
// How many networks are remembered *besides* the configured one. Shared so the
// picker's array and the YAML importer's scratch agree on the ceiling.
#define CFG_SAVED_WIFI_MAX 5

// The list of networks besides the configured one lives with the WiFi picker in
// the UI layer, which owns its NVS blob. These let the YAML round-trip reach it
// without config_io needing to know how it is stored. Defined in main_lvgl.cpp.
//
// The *active* network is not in this list — it is cfg.wifiSsid/wifiPass, and
// the export marks it so on the way out.
int  cfgSavedWifiCount();
bool cfgSavedWifiAt(int idx, char *ssidOut, size_t ssidCap, char *passOut, size_t passCap);
void cfgSavedWifiClear();
void cfgSavedWifiAdd(const char *ssid, const char *pass);
void cfgSavedWifiCommit();   // persist after a batch of Clear/Add

// Management, for the web config's saved-networks list. Each persists on its
// own and returns true only when something actually changed, so a handler can
// tell the user whether the click did anything.
bool cfgSavedWifiRemember(const char *ssid, const char *pass);  // add or update
bool cfgSavedWifiRemove(const char *ssid);                      // forget one
bool cfgSavedWifiActivate(const char *ssid);                    // make it configured

// ── OTA release channels ────────────────────────────────────────────────────
// Stable follows published releases only. Alpha additionally accepts GitHub
// prereleases (tags carrying a SemVer suffix, e.g. v4.7.8-alpha.1), which is
// what release.sh --alpha publishes.
//
// AUTO is zero, and that is deliberate on two counts. It is what an upgrading
// device reads out of the old blob padding this field occupies, and it is what
// a freshly flashed device has never overwritten -- so in both cases the
// channel is derived from the build that is actually running rather than
// assumed. Flash an alpha image and the device says Alpha, because it is; pick
// a channel by hand and that choice is stored explicitly and never re-derived.
enum : uint8_t {
    OTA_CHANNEL_AUTO   = 0,
    OTA_CHANNEL_STABLE = 1,
    OTA_CHANNEL_ALPHA  = 2,
};
#define OTA_CHANNEL_MAX OTA_CHANNEL_ALPHA

// Human-readable channel name for UI rows and the YAML dump.
const char *cfgOtaChannelName(uint8_t channel);

// ── Unattended auto-update ───────────────────────────────────────────────────
// How often a device left alone checks for and INSTALLS a new release, with no
// prompt and no keypress. Distinct from otaAutoCheckEnabled, which only ever
// offers: this one reboots into the new firmware on its own.
//
// A period rather than a bool plus an interval, so "off" and "the value an
// upgrading device reads out of the old blob padding" are the same byte. OFF is
// therefore zero, and that is load-bearing -- see otaAutoUpdatePeriod above.
enum : uint8_t {
    OTA_AUTO_UPDATE_OFF = 0,
    OTA_AUTO_UPDATE_1H  = 1,
    OTA_AUTO_UPDATE_6H  = 2,
    OTA_AUTO_UPDATE_12H = 3,
    OTA_AUTO_UPDATE_24H = 4,
};
#define OTA_AUTO_UPDATE_MAX OTA_AUTO_UPDATE_24H

// Anything out of range is Off, never a period. A byte that cannot be read is
// not a schedule, and the failure mode of a malformed value must never be a
// device that flashes itself hourly.
static inline uint8_t cfgCoerceOtaAutoUpdate(uint8_t period) {
    return (period <= OTA_AUTO_UPDATE_MAX) ? period : OTA_AUTO_UPDATE_OFF;
}

// Name for the YAML dump and UI rows. Compact tokens, not sentences: this
// round-trips through config.yaml, where a value with spaces in it is one more
// thing the importer has to get right.
const char *cfgOtaAutoUpdateName(uint8_t period);

// The period in milliseconds; 0 for OFF and for anything unrecognised.
uint32_t cfgOtaAutoUpdatePeriodMs(uint8_t period);

void cfgToYaml(const RhinoConfig &cfg, String &out);

// Parse YAML from an in-memory buffer. Updates CHANNEL_KEYS[] and fills cfg.
// Returns true on success. Returns false, applying nothing, for a buffer with no
// content or for a file that carries the export-format marker but lacks the
// end marker cfgToYaml() writes last (a truncated export).
bool cfgImportFromBuf(const char *buf, size_t len, RhinoConfig &cfg);

// True when the last import restored a complete identity keypair into
// myPubKey/myPrivKey. The parser only touches RAM, so the caller must write
// them to NVS for the identity to survive the reboot that follows an import.
bool cfgImportRestoredKeys();

// Non-fatal problem found by the last cfgImportFromBuf(), e.g. an identity
// keypair that failed validation and was not applied (the existing identity is
// kept). nullptr when there was none. Valid until the next import.
const char *cfgImportWarning();

// Longest broadcast/announce interval an import may set, in seconds. Anything
// at or above 2^31 ms wraps the announce scheduler's signed due test, so keep
// intervalS * 1000 below INT32_MAX (just under 24.86 days).
#define CFG_BROADCAST_INTERVAL_MAX_S 2147483UL

// Mount the configured storage backend. SPI-SD boards initialize their bus in
// this path; SD_MMC, software-SPI and internal-flash boards use storageBegin().
// force=true skips the failed-probe cooldown below and resets it, for actions
// the user just triggered ("I inserted a card, now export"). Everything else
// should leave it false so an absent card is not re-probed on every call.
bool sdBegin(bool force = false);

// Clears the failed-probe cooldown so the next sdBegin() really touches the bus.
void sdForceRescan();

// Cached file-storage mount state, including internal-flash fallback. Unlike sdBegin()
// this never probes the bus, so UI/web paths can ask cheaply and repeatedly.
bool sdCardMounted();

// Forgets that the card is mounted, so the next sdBegin() does the real thing
// rather than returning early on sdReady. This module owns that flag and the
// board-specific mount behind it; storageUnmount() owns the other half. Only
// the SD format calls this, after rewriting the filesystem out from under both.
void sdMarkUnmounted();

// What the last mount attempt found, for the Device Info screen. Everything
// here is state the probe already keeps; reading it touches neither the bus nor
// the cooldown, so a screen can ask whenever it repaints.
//
// The useful distinction it draws is between "no card in the slot" and "a card
// that will not answer": a failure after the whole speed ladder has been walked
// says the slot is empty or the card is dead, while one at a single rate is the
// damped retry and says nothing yet.
struct SdProbeStatus {
    bool     hasSlot;         // this board has a card slot at all
    bool     mounted;        // card mounted; excludes flash fallback on boards with a slot
    uint32_t mountedHz;       // SPI clock the card answered at; 0 if not applicable
    uint8_t  failStreak;      // consecutive failed probes, 0 once one succeeds
    uint32_t retryInMs;       // until the cooldown lets another probe run; 0 if none
    bool     triedAllSpeeds;  // last probe walked the full ladder rather than one rung
};
void sdGetProbeStatus(SdProbeStatus &out);

// Write /camillia/config.yaml via a temp file renamed over the old one, so a
// failed write leaves the previous backup intact. Returns true only when every
// byte was written and the file is in place.
bool cfgExport(const RhinoConfig &cfg);

// Read /camillia/config.yaml.
// Updates CHANNEL_KEYS[] and fills cfg. Returns true on success; false for a
// missing, empty, oversized or truncated file (nothing is applied then).
bool cfgImport(RhinoConfig &cfg);

// ── Config backups ──────────────────────────────────────────────────────────
// Besides config.yaml, an export may be written under a timestamped name,
// config-YYYYMMDD-HHMMSS.yaml, so several backups can sit side by side in
// /camillia and one of them be chosen to import. Names are bare file names in
// /camillia, never paths.
#define CFG_BACKUP_NAME_MAX 40   // bytes, terminator included
#define CFG_BACKUP_LIST_MAX 20

// config.yaml, or config-<anything>.yaml with no path separator.
bool cfgBackupNameValid(const char *name);

// cfgExport() / cfgImport() under another backup name. cfgExport() is
// cfgExportAs("config.yaml") and cfgImport() is cfgImportFrom("config.yaml").
bool cfgExportAs(const RhinoConfig &cfg, const char *name);
bool cfgImportFrom(RhinoConfig &cfg, const char *name);

// The backups in /camillia: config.yaml first when present, then the
// timestamped ones newest first (their names sort by time). Returns how many
// were written to names, at most max.
int cfgListBackups(char (*names)[CFG_BACKUP_NAME_MAX], int max);

// Returns true if /camillia/config.yaml is present on the configured storage.
// Mounts it if needed; returns false if storage is unavailable.
bool cfgSdConfigExists();

// Clears the settings a factory reset removes from NVS; the caller reboots.
// On Camillia's own flash layout that is the whole NVS partition, as before.
// Under bmorcelli's Launcher the partition also holds Launcher's settings and
// every other installed app's, so only Camillia's namespaces are cleared (#160).
void cfgFactoryEraseNvs();
