// SPDX-License-Identifier: GPL-3.0-or-later
// Part of main_lvgl.cpp: the quick-settings panel -- five toggle tiles that drop
// from the top of the screen, their "Replace with..." picker, and the swipe.
// Included in order from main_lvgl.cpp as one translation unit; not built on its own.

#include "quick_toggles.h"

LV_FONT_DECLARE(lv_font_quick_icons_24);
#if defined(DEVICE_TDECK_PRO)
LV_FONT_DECLARE(lv_font_quick_icons_eink_24);
#define QUICK_ICON_FONT (&lv_font_quick_icons_eink_24)
#else
#define QUICK_ICON_FONT (&lv_font_quick_icons_24)
#endif

// How far down from the top edge a press may start and still count as the
// start of the swipe that opens the panel. Same width as the drawer's edge.
static constexpr int32_t kQuickPanelEdgePx = 18;

// ── What each tile is ────────────────────────────────────────────────────────
// Every tile is a Config row by another name: tapping one runs the row's own
// action (activateCfgAction), so the disabled message, the confirm and the
// perform path are the ones Config uses. The table only adds a glyph, a name
// for the picker and a way to read the row's state as on/off.
struct QuickToggleUi {
    uint8_t     id;          // qtog::Id; checked against the index below
    const char *glyph;       // UTF-8 Font Awesome codepoint (lv_font_quick_icons_24)
    const char *name;        // TR_NOOP, shown only in the picker
    int         action;      // CfgActionId; -1 = not on this build
    bool      (*isOn)();
};

#if HAS_CFG_EXTRA_ROWS
// A generated Config row read as a switch. Rows that are not toggles are
// dropped as unsupported (quickToggleSupported), so this reads false for them.
template <int G>
static bool qsGenOn() {
    const CfgGenRow *r = cfgGenRow(G);
    return r && r->kind == CFG_GEN_TOGGLE && r->getBool && r->getBool();
}
#define QS_GEN(g) (CFG_ACTION_GEN_FIRST + (g)), qsGenOn<(g)>
#else
#define QS_GEN(g) -1, nullptr
#endif
#define QS_NONE -1, nullptr

static constexpr QuickToggleUi kQuickToggles[qtog::COUNT] = {
    {qtog::WIFI, "\xEF\x87\xAB", TR_NOOP("WiFi"),
     CFG_ACTION_WIFI_TOGGLE, [] { return (bool)s_cfg.wifiEnabled; }},
#if HAS_BLE_KEYBOARD
    {qtog::BT_KBD, "\xEF\x8A\x94", TR_NOOP("BT Keyboard"),
     CFG_ACTION_BLE_KBD_TOGGLE, [] { return (bool)s_cfg.bleKbdEnabled; }},
#else
    {qtog::BT_KBD, "\xEF\x8A\x94", TR_NOOP("BT Keyboard"), QS_NONE},
#endif
    {qtog::GPS, "\xEF\x84\xA4", TR_NOOP("GPS"),
     CFG_ACTION_GPS_TOGGLE, [] { return (bool)s_cfg.gpsEnabled; }},
    {qtog::WEB_CONFIG, "\xEF\x82\xAC", TR_NOOP("Web Config"),
     CFG_ACTION_WEBCFG, [] { return s_cfg.wifiEnabled && s_webCfgEnabled; }},
    {qtog::MQTT, "\xEF\x83\x82", TR_NOOP("MQTT Bridge"),
     CFG_ACTION_MQTT_TOGGLE, [] { return s_cfg.wifiEnabled && s_cfg.mqttEnabled; }},
    // An action, not a switch: Tools -> Chat Server's check (quickToggleTap).
    // Never lit; dim while the chat server is off or licensed mode is on.
    {qtog::CHAT_SERVER, "\xEF\x82\x86", TR_NOOP("Chat Server"),
     CFG_ACTION_CS_MODE, [] { return false; }},
    {qtog::SHARE_LOCATION, "\xEF\x8F\x85", TR_NOOP("Share Location"),
     CFG_ACTION_SHARE_LOCATION, [] { return (bool)s_cfg.shareLocation; }},
#if FEATURE_LOCK_SCREEN
    {qtog::LOCK_SCREEN, "\xEF\x80\xA3", TR_NOOP("Lock Screen"),
     CFG_ACTION_LOCK_SCREEN, [] { return (bool)s_cfg.lockScreenEnabled; }},
#else
    {qtog::LOCK_SCREEN, "\xEF\x80\xA3", TR_NOOP("Lock Screen"), QS_NONE},
#endif
#if HAS_NAV_BAR_TOGGLE
    {qtog::NAV_BAR, "\xEF\x83\x89", TR_NOOP("Nav Bar"),
     CFG_ACTION_NAV_BAR, [] { return (bool)s_cfg.navBarEnabled; }},
#else
    {qtog::NAV_BAR, "\xEF\x83\x89", TR_NOOP("Nav Bar"), QS_NONE},
#endif
#if HAS_KB_BLINK
    {qtog::KB_BLINK, "\xEF\x83\xAB", TR_NOOP("Keyboard Blink"),
     CFG_ACTION_KB_BLINK, [] { return (bool)s_cfg.kbBlinkEnabled; }},
#else
    {qtog::KB_BLINK, "\xEF\x83\xAB", TR_NOOP("Keyboard Blink"), QS_NONE},
#endif
#if HAS_SPELLCHECK
    {qtog::SPELL_CHECK, "\xEF\x95\xA0", TR_NOOP("Spell Check"),
     CFG_ACTION_SPELL_CHECK, [] { return (bool)s_cfg.spellCheckEnabled; }},
#else
    {qtog::SPELL_CHECK, "\xEF\x95\xA0", TR_NOOP("Spell Check"), QS_NONE},
#endif
#if HAS_FILE_STORAGE
    {qtog::WARDRIVE, "\xEF\x86\xB9", TR_NOOP("Wardrive Log"),
     CFG_ACTION_WARDRIVE, [] { return (bool)s_cfg.wardriveLogEnabled; }},
#else
    {qtog::WARDRIVE, "\xEF\x86\xB9", TR_NOOP("Wardrive Log"), QS_NONE},
#endif
    {qtog::NEIGHBOR_INFO, "\xEF\x83\x80", TR_NOOP("Neighborhood Info"),
     CFG_ACTION_NEIGHBOR_INFO, [] { return (bool)s_cfg.neighborInfoEnabled; }},
    {qtog::NEIGHBOR_LORA, "\xEF\x80\x92", TR_NOOP("Neighborhood Info over LoRa"),
     QS_GEN(CFG_GEN_NEIGHBOR_LORA)},
    {qtog::ARCHIVE_NODES, "\xEF\x86\x87", TR_NOOP("Archive Nodes"),
     CFG_ACTION_ARCHIVE_NODES, [] { return (bool)s_cfg.nodeArchiveEnabled; }},
    {qtog::SHOW_ARCHIVED, "\xEF\x81\xAE", TR_NOOP("Show Archived"),
     CFG_ACTION_SHOW_ARCHIVED, [] { return (bool)s_cfg.nodeArchiveShow; }},
    {qtog::SPLASH_MELODY, "\xEF\x80\x81", TR_NOOP("Splash Melody"),
     CFG_ACTION_SPLASH_MELODY, [] { return (bool)s_cfg.splashMelodyEnabled; }},
#if HAS_SCROLL_INVERT
    {qtog::INVERT_SCROLL, "\xEF\x8C\xB8", TR_NOOP("Invert Scroll"),
     CFG_ACTION_INVERT_SCROLL, [] { return (bool)s_cfg.invertScroll; }},
#else
    {qtog::INVERT_SCROLL, "\xEF\x8C\xB8", TR_NOOP("Invert Scroll"), QS_NONE},
#endif
    {qtog::CHAT_COLORS, "\xEF\x94\xBF", TR_NOOP("Chat Colors"),
     CFG_ACTION_CHAT_COLORS, [] { return (bool)s_cfg.chatColorsEnabled; }},
#if GLOBAL_CHANNEL_ENABLED
    {qtog::GLOBAL_CHAT, "\xEF\x95\xBD", TR_NOOP("Global Channel"),
     QS_GEN(CFG_GEN_GLOBAL_ENABLED)},
#else
    {qtog::GLOBAL_CHAT, "\xEF\x95\xBD", TR_NOOP("Global Channel"), QS_NONE},
#endif
    {qtog::POWER_SAVING, "\xEF\x81\xAC", TR_NOOP("Power Saving"),
     QS_GEN(CFG_GEN_POWER_SAVING)},
    {qtog::TEL_DEVICE, "\xEF\x8B\x9B", TR_NOOP("Device Telemetry"),
     QS_GEN(CFG_GEN_TEL_DEVICE)},
    {qtog::TEL_ENV, "\xEF\x8B\x89", TR_NOOP("Environment Telemetry"),
     QS_GEN(CFG_GEN_TEL_ENV)},
    {qtog::AUTO_FAVORITE, "\xEF\x80\x85", TR_NOOP("Auto-Favorite Nearby"),
     QS_GEN(CFG_GEN_AUTOFAV)},
    {qtog::OTA_BOOT_CHECK, "\xEF\x80\xA1", TR_NOOP("Update Check at Boot"),
     QS_GEN(CFG_GEN_OTA_BOOT_CHECK)},
    // A choice row (Off/Notify/Install), not a toggle: dropped at runtime by
    // quickToggleSupported until it becomes one.
    {qtog::OTA_AUTO_UPDATE, "\xEF\x8E\x81", TR_NOOP("Auto-Install Updates"),
     QS_GEN(CFG_GEN_OTA_AUTO_UPDATE)},
    {qtog::MQTT_ENCRYPT, "\xEF\x82\x84", TR_NOOP("MQTT Encryption"),
     QS_GEN(CFG_GEN_MQTT_ENCRYPT)},
    {qtog::MQTT_MAP_REPORT, "\xEF\x89\xB9", TR_NOOP("MQTT Map Report"),
     QS_GEN(CFG_GEN_MQTT_MAP_REPORT)},
    {qtog::OK_TO_MQTT, "\xEF\x85\x8D", TR_NOOP("OK to MQTT"),
     QS_GEN(CFG_GEN_OK_TO_MQTT)},
    {qtog::IGNORE_MQTT, "\xEF\x81\x9E", TR_NOOP("Ignore MQTT Packets"),
     QS_GEN(CFG_GEN_IGNORE_MQTT)},
    {qtog::WEB_AUTH, "\xEF\x94\x85", TR_NOOP("Web Config Login"),
     QS_GEN(CFG_GEN_WEB_AUTH)},
    {qtog::RX_BOOST, "\xEF\x94\x99", TR_NOOP("RX Boosted Gain"),
     QS_GEN(CFG_GEN_RX_BOOST)},
    {qtog::GPS_DUTY, "\xEF\x80\x97", TR_NOOP("GPS Standby Between Polls"),
     QS_GEN(CFG_GEN_GPS_DUTY)},
#if HAS_VNC_HOST
    {qtog::VNC, "\xEF\x84\x88", TR_NOOP("VNC"),
     CFG_ACTION_VNC_HOST, [] { return (bool)s_vncEnabled; }},
#else
    {qtog::VNC, "\xEF\x84\x88", TR_NOOP("VNC"), QS_NONE},
#endif
};

#undef QS_GEN
#undef QS_NONE

static constexpr bool quickTogglesInOrder() {
    for (int i = 0; i < qtog::COUNT; i++) {
        if (kQuickToggles[i].id != i) return false;
    }
    return true;
}
static_assert(quickTogglesInOrder(), "kQuickToggles must list every qtog::Id, in order");

// ── Which tiles this board has ───────────────────────────────────────────────
// Worked out when the panel opens and kept until the next open: support never
// changes while it is up, and sanitizeSlots()/pickerCandidates() want a plain
// function pointer rather than something that rebuilds the Config list per id.
static bool s_qsSupported[qtog::COUNT] = {};

static bool quickToggleSupported(uint8_t id) {
    return id < qtog::COUNT && s_qsSupported[id];
}

// Fills s_qsSupported from the list Config builds for this board, so a tile
// exists exactly where its row does (nodeArchiveSlotExists(), the speaker, the
// HAS_* gates). initCfgActions() narrows that list by Config's filter and open
// section, so both are cleared for the scan and the list is rebuilt after it.
static void quickToggleComputeSupport() {
    const bool savedFilterOpen = s_cfgFilterOpen;
    s_cfgFilterOpen = false;
#if UI_CFG_SECTIONS
    const int savedSection = s_cfgSection;
    s_cfgSection = -1;
#endif
    initCfgActions();
    bool onBoard[CFG_ACTION__COUNT] = {};
    for (int i = 0; i < s_cfgActionCount; i++) {
        const int a = s_cfgActions[i];
        if (a >= 0 && a < CFG_ACTION__COUNT) onBoard[a] = true;
    }
    s_cfgFilterOpen = savedFilterOpen;
#if UI_CFG_SECTIONS
    s_cfgSection = savedSection;
#endif
    initCfgActions();

    static bool warned = false;
    for (int id = 0; id < qtog::COUNT; id++) {
        const QuickToggleUi &t = kQuickToggles[id];
        bool ok = t.isOn && t.action >= 0 && t.action < CFG_ACTION__COUNT
                  && onBoard[t.action];
#if HAS_CFG_EXTRA_ROWS
        if (ok && cfgGenIsAction(t.action)) {
            const CfgGenRow *r = cfgGenRow(t.action - CFG_ACTION_GEN_FIRST);
            if (!r || r->kind != CFG_GEN_TOGGLE) {
                if (!warned) {
                    Serial.printf("[quick] %s is not a toggle row; left out\n", qtog::key((uint8_t)id));
                }
                ok = false;
            }
        }
#endif
        s_qsSupported[id] = ok;
    }
    warned = true;
}

// ── Panel state ──────────────────────────────────────────────────────────────
static lv_obj_t *s_qsBackdrop = nullptr;   // full screen, on lv_layer_top()
static lv_obj_t *s_qsPanel = nullptr;
static lv_obj_t *s_qsTiles[qtog::kSlots] = {};
static lv_obj_t *s_qsTileIcons[qtog::kSlots] = {};
static lv_obj_t *s_qsStatus = nullptr;
// Above the tiles: this node's name, the clock and the date.
static lv_obj_t *s_qsName = nullptr;
static lv_obj_t *s_qsTime = nullptr;
static lv_obj_t *s_qsDate = nullptr;
static int32_t s_qsClockKey = -1;   // the minute shown, so a refresh redraws only on change
// What each tile was last drawn as (on / disabled / focused), so the periodic
// refresh restyles only the tiles that moved -- a repaint per poll would be a
// visible flash on the e-paper board.
static uint8_t s_qsTileDrawn[qtog::kSlots] = {};
static int s_qsFocus = 0;
// Holding Enter on a tile opens its picker on the boards with no touchscreen to
// long-press it on. The M9 is not one of these: its controller times the hold
// itself and sends a key of its own for it (quickSettingsLongEnter).
#if !HAS_TOUCH && !defined(DEVICE_M9)
#define QUICK_ENTER_HOLD 1
#else
#define QUICK_ENTER_HOLD 0
#endif
#if QUICK_ENTER_HOLD
static constexpr uint32_t kQuickEnterHoldMs = 500;
static bool s_qsEnterPending = false;   // Enter is down on s_qsFocus: tap or hold?
#endif
// What the panel shows: s_cfg.quickToggles with anything this board cannot run
// right now swapped out. A copy, so a choice whose support depends on hardware
// present at runtime is not overwritten by an unrelated save while it is away.
static uint8_t s_qsSlots[qtog::kSlots] = {};

// The picker ("Replace with..."), above the panel.
static lv_obj_t *s_qsPickerBackdrop = nullptr;
static lv_obj_t *s_qsPickerList = nullptr;
static lv_obj_t *s_qsPickerRows[qtog::COUNT] = {};
static uint8_t s_qsPickerIds[qtog::COUNT] = {};
static int s_qsPickerCount = 0;
static int s_qsPickerSel = 0;
static int s_qsPickerSlot = -1;

static constexpr uint8_t kQsDrawnOn = 1u << 0;
static constexpr uint8_t kQsDrawnDisabled = 1u << 1;
static constexpr uint8_t kQsDrawnFocus = 1u << 2;
static constexpr uint8_t kQsDrawnStale = 0xFF;

static bool isQuickSettingsOpen() {
    return lvObjValid(s_qsBackdrop);
}

static bool quickPickerOpen() {
    return lvObjValid(s_qsPickerBackdrop);
}

static bool quickToggleDisabled(uint8_t id, const QuickToggleUi &t) {
    if (id == qtog::CHAT_SERVER) {
        return lic::active() || s_cfg.chatServerMode == CHAT_SERVER_MODE_OFF;
    }
    return cfgActionDisabled(t.action);
}

static void quickStyleTile(int slot, bool force) {
    lv_obj_t *tile = s_qsTiles[slot];
    if (!lvObjValid(tile)) return;
    const uint8_t id = s_qsSlots[slot];
    const QuickToggleUi *t = (id < qtog::COUNT) ? &kQuickToggles[id] : nullptr;
    const bool usable = t && quickToggleSupported(id);
    const bool on = usable && t->isOn && t->isOn();
    const bool disabled = !usable || quickToggleDisabled(id, *t);
    const bool focus = (slot == s_qsFocus);
    const uint8_t drawn = (on ? kQsDrawnOn : 0) | (disabled ? kQsDrawnDisabled : 0)
                          | (focus ? kQsDrawnFocus : 0);
    if (!force && s_qsTileDrawn[slot] == drawn) return;
    s_qsTileDrawn[slot] = drawn;

    const lv_color_t accent = lvColorFrom565(s_ui.accent);
    lv_obj_set_style_bg_color(tile, on ? accent : lvColorFrom565(s_ui.panelBg), 0);
    lv_obj_set_style_bg_opa(tile, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(tile, accent, 0);
#if defined(DEVICE_TDECK_PRO)
    // 1 bpp: any fade thresholds to white and the tile vanishes. Disabled is a
    // thin border and a struck-through icon instead, drawn at full ink.
    lv_obj_set_style_border_width(tile, disabled ? 1 : 2, 0);
    lv_obj_set_style_opa(tile, LV_OPA_COVER, 0);
    if (lvObjValid(s_qsTileIcons[slot])) {
        lv_obj_set_style_text_decor(s_qsTileIcons[slot],
                                    disabled ? LV_TEXT_DECOR_STRIKETHROUGH : LV_TEXT_DECOR_NONE, 0);
    }
#else
    lv_obj_set_style_border_width(tile, 2, 0);
    lv_obj_set_style_opa(tile, disabled ? LV_OPA_40 : LV_OPA_COVER, 0);
#endif
    // Outside the tile, so it still reads on a tile filled with the accent.
    lv_obj_set_style_outline_color(tile, lvColorFrom565(s_ui.selectAccent), 0);
    lv_obj_set_style_outline_width(tile, focus ? 2 : 0, 0);
    lv_obj_set_style_outline_pad(tile, 2, 0);
    if (lvObjValid(s_qsTileIcons[slot])) {
        lv_label_set_text(s_qsTileIcons[slot], t ? t->glyph : "");
        lv_obj_set_style_text_color(s_qsTileIcons[slot],
                                    lvColorFrom565(on ? s_ui.textOnAccent : s_ui.textMain), 0);
    }
}

// The Config dialogs a tile raised (moved up to lv_layer_top, above the
// panel) are the panel's: it yields keys to them, and closes them when it closes.
static bool quickDialogIsOurs(lv_obj_t *backdrop) {
    return lvObjValid(backdrop) && lv_obj_get_parent(backdrop) == lv_layer_top();
}

// Set when a tile raised a confirm: its Yes runs performCfgAction un-quietly,
// whose result popup is then built on the root screen under the panel.
static bool s_qsConfirmRaised = false;

// Sets the clock and date, only when the minute has moved: the panel is
// refreshed several times a second, and on e-paper every redraw is a refresh.
static void quickUpdateClock(bool force) {
    if (!lvObjValid(s_qsTime) || !lvObjValid(s_qsDate)) return;
    const time_t now = time(nullptr);
    const int32_t key = (now >= kClockSetEpoch) ? (int32_t)(now / 60) : 0;
    if (!force && key == s_qsClockKey) return;
    s_qsClockKey = key;

    char timeText[LIVE_CLOCK_BUF] = "--:--";
    char dateText[48];
    snprintf(dateText, sizeof(dateText), "%s", TR("Date unavailable"));
    if (key != 0) {
        struct tm lt;
        localtime_r(&now, &lt);
        liveFormatClock(lt, timeText, sizeof(timeText));
        glanceFormatDate(lt, dateText, sizeof(dateText));
    }
    lv_label_set_text(s_qsTime, timeText);
    lv_label_set_text(s_qsDate, dateText);
}

static void refreshQuickSettings() {
    if (!isQuickSettingsOpen()) return;
    quickUpdateClock(false);
    if (s_qsConfirmRaised && !lvObjValid(s_cfgConfirmBackdrop)) {
        s_qsConfirmRaised = false;
        if (lvObjValid(s_cfgActionMsgBackdrop) && lv_obj_get_parent(s_cfgActionMsgBackdrop) == s_rootScreen) {
            lv_obj_set_parent(s_cfgActionMsgBackdrop, lv_layer_top());
        }
    }
    for (int i = 0; i < qtog::kSlots; i++) quickStyleTile(i, false);
}

static void quickSetStatus(const char *text) {
    if (lvObjValid(s_qsStatus)) lv_label_set_text(s_qsStatus, text ? text : "");
}

static void closeQuickPicker() {
    if (lvObjValid(s_qsPickerBackdrop)) lv_obj_del(s_qsPickerBackdrop);
    s_qsPickerBackdrop = nullptr;
    s_qsPickerList = nullptr;
    s_qsPickerCount = 0;
    s_qsPickerSlot = -1;
}

static void closeQuickSettings() {
    closeQuickPicker();
#if QUICK_ENTER_HOLD
    s_qsEnterPending = false;
#endif
    // Dialogs a tile raised sit on the top layer, above the lock screen and the
    // sleep clock; they go with the panel rather than outlive it there.
    if (quickDialogIsOurs(s_cfgConfirmBackdrop)) closeCfgConfirmModal();
    if (quickDialogIsOurs(s_cfgActionMsgBackdrop)) closeCfgActionMessageModal();
    s_qsConfirmRaised = false;
    if (lvObjValid(s_qsBackdrop)) lv_obj_del(s_qsBackdrop);   // takes its animation with it
    s_qsBackdrop = nullptr;
    s_qsPanel = nullptr;
    s_qsStatus = nullptr;
    s_qsName = nullptr;
    s_qsTime = nullptr;
    s_qsDate = nullptr;
    s_qsClockKey = -1;
    for (int i = 0; i < qtog::kSlots; i++) {
        s_qsTiles[i] = nullptr;
        s_qsTileIcons[i] = nullptr;
    }
}

// The tile's Yes: the Tools check, then a refresh, so the "Checking..." popup
// it raises on the root screen is lifted above the panel straight away.
static void quickChatCheckCommit(int v) {
    liveToolsChatCheckCommit(v);
    refreshQuickSettings();
}

// Runs one tile. Everything but the chat server goes through the Config row's
// own path, quietly: the panel's status line stands in for the popup that path
// would otherwise raise. The chat server runs Tools -> Chat Server's check.
static void quickToggleTap(int slot) {
    if (slot < 0 || slot >= qtog::kSlots) return;
    const uint8_t id = s_qsSlots[slot];
    if (!quickToggleSupported(id)) return;
    const QuickToggleUi &t = kQuickToggles[id];

    const uint32_t rootChildrenBefore = s_rootScreen ? lv_obj_get_child_count(s_rootScreen) : 0;
    s_cfgStatus[0] = '\0';
    s_qsConfirmRaised = false;
    if (id == qtog::CHAT_SERVER) {
        liveToolsChatCheckNow(quickChatCheckCommit);
    } else {
        s_cfgActionQuiet = true;
        activateCfgAction(t.action);
        s_cfgActionQuiet = false;
    }
    if (!isQuickSettingsOpen()) return;   // the action rebuilt or locked the UI

    // The row's dialogs are built on the root screen, under the panel. The two
    // that belong to the tile -- the disabled message and the confirm -- move up
    // to the top layer, so they are answered with the panel still behind them.
    bool dialog = false;
    if (lvObjValid(s_cfgActionMsgBackdrop) && lv_obj_get_parent(s_cfgActionMsgBackdrop) == s_rootScreen) {
        lv_obj_set_parent(s_cfgActionMsgBackdrop, lv_layer_top());
        dialog = true;
    }
    if (lvObjValid(s_cfgConfirmBackdrop) && lv_obj_get_parent(s_cfgConfirmBackdrop) == s_rootScreen) {
        lv_obj_set_parent(s_cfgConfirmBackdrop, lv_layer_top());
        s_qsConfirmRaised = true;
        dialog = true;
    }
    // Anything else it opened (the WiFi picker, a precision picker...) is a
    // screen of its own: the panel steps aside for it.
    if (s_rootScreen && lv_obj_get_child_count(s_rootScreen) > rootChildrenBefore) {
        // Its dialogs, if any, stay with that screen rather than go with the panel.
        if (quickDialogIsOurs(s_cfgActionMsgBackdrop)) lv_obj_set_parent(s_cfgActionMsgBackdrop, s_rootScreen);
        if (quickDialogIsOurs(s_cfgConfirmBackdrop)) lv_obj_set_parent(s_cfgConfirmBackdrop, s_rootScreen);
        closeQuickSettings();
        return;
    }

    if (s_cfgStatus[0] && !dialog) {
        quickSetStatus(s_cfgStatus);
    } else if (!dialog) {
        char line[96];
        snprintf(line, sizeof(line), "%s: %s", TR(t.name), t.isOn() ? TR("On") : TR("Off"));
        quickSetStatus(line);
    } else {
        quickSetStatus("");
    }
    refreshQuickSettings();
}

// ── Picker ───────────────────────────────────────────────────────────────────
static void quickPickerPaint() {
    for (int i = 0; i < s_qsPickerCount; i++) {
        lv_obj_t *row = s_qsPickerRows[i];
        if (!lvObjValid(row)) continue;
        const bool sel = (i == s_qsPickerSel);
        lv_obj_set_style_bg_color(row, lvColorFrom565(sel ? s_ui.selectBg : s_ui.panelAlt), 0);
        lv_obj_set_style_border_width(row, sel ? 2 : 0, 0);
        lv_obj_set_style_border_color(row, lvColorFrom565(s_ui.selectAccent), 0);
    }
    if (s_qsPickerSel >= 0 && s_qsPickerSel < s_qsPickerCount && lvObjValid(s_qsPickerRows[s_qsPickerSel])) {
        lv_obj_scroll_to_view(s_qsPickerRows[s_qsPickerSel], LV_ANIM_OFF);
    }
}

static void quickPickerChoose(int idx) {
    if (idx < 0 || idx >= s_qsPickerCount || s_qsPickerSlot < 0 || s_qsPickerSlot >= qtog::kSlots) {
        closeQuickPicker();
        return;
    }
    const int slot = s_qsPickerSlot;
    // The whole shown set is saved, substitutes included: the user has now
    // arranged the panel as it stands.
    s_qsSlots[slot] = s_qsPickerIds[idx];
    memcpy(s_cfg.quickToggles, s_qsSlots, sizeof(s_cfg.quickToggles));
    persistConfigToPrefs();
    closeQuickPicker();
    quickSetStatus("");
    s_qsFocus = slot;
    for (int i = 0; i < qtog::kSlots; i++) quickStyleTile(i, true);
}

static void onQuickPickerRowClicked(lv_event_t *e) {
    quickPickerChoose((int)(intptr_t)lv_event_get_user_data(e));
}

static void onQuickPickerBackdropClicked(lv_event_t *e) {
    if (lv_event_get_target(e) != s_qsPickerBackdrop) return;   // a row, bubbling
    closeQuickPicker();
}

static void openQuickPicker(int slot) {
    if (!isQuickSettingsOpen() || slot < 0 || slot >= qtog::kSlots) return;
    closeQuickPicker();
    s_qsPickerCount = qtog::pickerCandidates(s_qsSlots, quickToggleSupported,
                                            s_qsPickerIds, qtog::COUNT);
    if (s_qsPickerCount <= 0) {
        quickSetStatus(TR("Nothing else to add"));
        return;
    }
    // Alphabetical by the shown (translated) name, not by stored id.
    for (int i = 1; i < s_qsPickerCount; i++) {
        const uint8_t id = s_qsPickerIds[i];
        int j = i - 1;
        while (j >= 0 && strcasecmp(TR(kQuickToggles[s_qsPickerIds[j]].name),
                                    TR(kQuickToggles[id].name)) > 0) {
            s_qsPickerIds[j + 1] = s_qsPickerIds[j];
            j--;
        }
        s_qsPickerIds[j + 1] = id;
    }
    s_qsPickerSlot = slot;
    s_qsPickerSel = 0;

    const int screenW = lv_disp_get_hor_res(NULL);
    const int screenH = lv_disp_get_ver_res(NULL);
    int modalW = screenW - 28;
    if (modalW > 320) modalW = 320;
    if (modalW < 160) modalW = screenW - 8;
#if defined(DEVICE_TLORA_PAGER_TFT) || defined(DEVICE_TDECK)
    const lv_font_t *nameFont = &lv_font_montserrat_14;
#else
    const lv_font_t *nameFont = &lv_font_montserrat_12;
#endif

    s_qsPickerBackdrop = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_qsPickerBackdrop);
    lv_obj_set_size(s_qsPickerBackdrop, screenW, screenH);
    lv_obj_add_flag(s_qsPickerBackdrop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_qsPickerBackdrop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_qsPickerBackdrop, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_qsPickerBackdrop, LV_OPA_40, 0);
    lv_obj_add_event_cb(s_qsPickerBackdrop, onQuickPickerBackdropClicked, LV_EVENT_CLICKED, nullptr);

    lv_obj_t *modal = lv_obj_create(s_qsPickerBackdrop);
    lv_obj_set_width(modal, modalW);
    lv_obj_set_height(modal, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(modal, screenH - 16, 0);
    lv_obj_align(modal, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(modal, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(modal, lvColorFrom565(s_ui.panelBg), 0);
    lv_obj_set_style_bg_opa(modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(modal, 1, 0);
    lv_obj_set_style_border_color(modal, lvColorFrom565(s_ui.dividerHi), 0);
    lv_obj_set_style_pad_all(modal, 6, 0);
    lv_obj_set_style_pad_row(modal, 4, 0);
    lv_obj_set_flex_flow(modal, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *title = lv_label_create(modal);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(title, lvColorFrom565(s_ui.textMain), 0);
    lv_label_set_text(title, TR("Replace with..."));

    s_qsPickerList = lv_obj_create(modal);
    lv_obj_remove_style_all(s_qsPickerList);
    lv_obj_set_width(s_qsPickerList, lv_pct(100));
    // No flex_grow: the modal is content-sized, so a growing list has no free
    // height to grow into and collapses to nothing.
    lv_obj_set_height(s_qsPickerList, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(s_qsPickerList, screenH - 50, 0);
    lv_obj_set_flex_flow(s_qsPickerList, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_qsPickerList, 2, 0);
    lv_obj_set_scroll_dir(s_qsPickerList, LV_DIR_VER);

    for (int i = 0; i < s_qsPickerCount; i++) {
        const QuickToggleUi &t = kQuickToggles[s_qsPickerIds[i]];
        lv_obj_t *row = lv_obj_create(s_qsPickerList);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_pad_all(row, 4, 0);
        lv_obj_set_style_pad_column(row, 8, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(row, onQuickPickerRowClicked, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *icon = lv_label_create(row);
        lv_obj_set_style_text_font(icon, QUICK_ICON_FONT, 0);
        lv_obj_set_style_text_color(icon, lvColorFrom565(s_ui.textMain), 0);
        lv_obj_set_width(icon, 30);
        lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(icon, t.glyph);

        lv_obj_t *name = lv_label_create(row);
        lv_obj_set_flex_grow(name, 1);
        lv_obj_set_style_text_font(name, nameFont, 0);
        lv_obj_set_style_text_color(name, lvColorFrom565(s_ui.textMain), 0);
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        lv_label_set_text(name, TR(t.name));
        s_qsPickerRows[i] = row;
    }
    quickPickerPaint();
}

// ── Panel ────────────────────────────────────────────────────────────────────
static void onQuickTileEvent(lv_event_t *e) {
    const int slot = (int)(intptr_t)lv_event_get_user_data(e);
    const lv_event_code_t code = lv_event_get_code(e);
    if (slot < 0 || slot >= qtog::kSlots) return;
    if (s_qsFocus != slot) {
        const int prev = s_qsFocus;
        s_qsFocus = slot;
        quickStyleTile(prev, false);
        quickStyleTile(slot, false);
    }
    if (code == LV_EVENT_LONG_PRESSED) {
        openQuickPicker(slot);
    } else if (code == LV_EVENT_SHORT_CLICKED) {
        quickToggleTap(slot);
    }
}

static void onQuickBackdropClicked(lv_event_t *e) {
    if (lv_event_get_target(e) != s_qsBackdrop) return;   // the panel, bubbling
    closeQuickSettings();
}

static void quickPanelSlideExec(void *obj, int32_t v) {
    lv_obj_set_y((lv_obj_t *)obj, v);
}

static void openQuickSettings() {
#if FEATURE_LOCK_SCREEN
    if (s_lockScreenActive) return;
#endif
    // A dark screen would hide the panel while it took the keys.
    if (s_screenAsleep) return;
    // Onboarding owns the whole screen until identity and region are set.
    if (s_onboardingModal) return;
    if (isQuickSettingsOpen()) return;
    // A Config dialog already up keeps the keys it is waiting on: opening over
    // it would let the panel's Esc/Enter answer a dialog the user cannot see.
    if (s_cfgConfirmModal || s_cfgActionMsgModal) return;

    quickToggleComputeSupport();
    // Fixed up in the panel's own copy; s_cfg is written (and saved) only when
    // the user picks a replacement, so opening the panel changes nothing kept.
    memcpy(s_qsSlots, s_cfg.quickToggles, sizeof(s_qsSlots));
    qtog::sanitizeSlots(s_qsSlots, quickToggleSupported);

    const int32_t screenW = lv_disp_get_hor_res(NULL);
    const int32_t screenH = lv_disp_get_ver_res(NULL);
    constexpr int32_t kPad = 6;
    constexpr int32_t kGap = 6;
    constexpr int32_t kStatusH = 16;

    // Top to bottom: node name, clock, date, then the tiles near the bottom
    // with the status line under them. Faces scale with the screen's height.
    const lv_font_t *nameFont = &lv_font_montserrat_14;
    const lv_font_t *timeFont = &lv_font_montserrat_20;
    const lv_font_t *dateFont = &lv_font_montserrat_12;
    if (screenH >= 400) {
        nameFont = &lv_font_montserrat_20;
        timeFont = &lv_font_montserrat_40;
        dateFont = &lv_font_montserrat_16;
    } else if (screenH >= 200) {
        nameFont = &lv_font_montserrat_16;
        timeFont = &lv_font_montserrat_28;
        dateFont = &lv_font_montserrat_14;
    }
    const int32_t nameH = lv_font_get_line_height(nameFont);
    const int32_t timeH = lv_font_get_line_height(timeFont);
    const int32_t dateH = lv_font_get_line_height(dateFont);
    const int32_t nameY = kPad;
    const int32_t timeY = nameY + nameH + 2;
    const int32_t dateY = timeY + timeH;
    const int32_t tilesY = dateY + dateH + 2 * kPad;

    int32_t tile = (screenW - 2 * kPad - (qtog::kSlots - 1) * kGap) / qtog::kSlots;
    int32_t byHeight = screenH / 3 - 3 * kPad - kStatusH;
    // Never taller than what is left under the header, so the shade fits.
    const int32_t byRoom = screenH - tilesY - kPad - kStatusH - kPad - 4;
    if (byHeight > byRoom) byHeight = byRoom;
    if (byHeight < 32) byHeight = 32;   // the glyph is 24 px; never smaller than that plus a border
    if (tile > byHeight) tile = byHeight;
    const int32_t statusY = tilesY + tile + kPad;
    const int32_t panelH = statusY + kStatusH + kPad;

    s_qsBackdrop = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_qsBackdrop);
    lv_obj_set_size(s_qsBackdrop, screenW, screenH);
    lv_obj_add_flag(s_qsBackdrop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_qsBackdrop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_qsBackdrop, onQuickBackdropClicked, LV_EVENT_CLICKED, nullptr);

    s_qsPanel = lv_obj_create(s_qsBackdrop);
    lv_obj_remove_style_all(s_qsPanel);
    lv_obj_set_size(s_qsPanel, screenW, panelH);
    lv_obj_set_pos(s_qsPanel, 0, 0);
    lv_obj_add_flag(s_qsPanel, LV_OBJ_FLAG_CLICKABLE);   // a tap between tiles is not a backdrop tap
    lv_obj_clear_flag(s_qsPanel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_qsPanel, lvColorFrom565(s_ui.panelBg), 0);
    lv_obj_set_style_bg_opa(s_qsPanel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(s_qsPanel, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(s_qsPanel, 1, 0);
    lv_obj_set_style_border_color(s_qsPanel, lvColorFrom565(s_ui.dividerHi), 0);

    auto headerLabel = [&](const lv_font_t *font, int32_t y, uint16_t color) {
        lv_obj_t *l = lv_label_create(s_qsPanel);
        lv_obj_set_width(l, screenW - 2 * kPad);
        lv_obj_set_pos(l, kPad, y);
        lv_obj_set_style_text_font(l, font, 0);
        lv_obj_set_style_text_color(l, lvColorFrom565(color), 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_label_set_text(l, "");
        return l;
    };
    s_qsName = headerLabel(nameFont, nameY, s_ui.textMain);
    lv_label_set_text(s_qsName, s_cfg.nodeLong[0] ? s_cfg.nodeLong : TR("Unknown"));
    s_qsTime = headerLabel(timeFont, timeY, s_ui.textMain);
    s_qsDate = headerLabel(dateFont, dateY, s_ui.textDim);
    quickUpdateClock(true);
    const int32_t rowW = qtog::kSlots * tile + (qtog::kSlots - 1) * kGap;
    const int32_t x0 = (screenW - rowW) / 2;
    for (int i = 0; i < qtog::kSlots; i++) {
        lv_obj_t *t = lv_obj_create(s_qsPanel);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, tile, tile);
        lv_obj_set_pos(t, x0 + i * (tile + kGap), tilesY);
        lv_obj_set_style_radius(t, 6, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(t, onQuickTileEvent, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(t, onQuickTileEvent, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);

        lv_obj_t *icon = lv_label_create(t);
        lv_obj_set_style_text_font(icon, QUICK_ICON_FONT, 0);
        lv_obj_center(icon);
        s_qsTiles[i] = t;
        s_qsTileIcons[i] = icon;
        s_qsTileDrawn[i] = kQsDrawnStale;
    }

    s_qsStatus = lv_label_create(s_qsPanel);
    lv_obj_set_width(s_qsStatus, screenW - 2 * kPad);
    lv_obj_set_pos(s_qsStatus, kPad, statusY);
    lv_obj_set_style_text_font(s_qsStatus, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_qsStatus, lvColorFrom565(s_ui.textDim), 0);
    lv_obj_set_style_text_align(s_qsStatus, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_qsStatus, LV_LABEL_LONG_DOT);
    lv_label_set_text(s_qsStatus, "");

    if (s_qsFocus < 0 || s_qsFocus >= qtog::kSlots) s_qsFocus = 0;
    for (int i = 0; i < qtog::kSlots; i++) quickStyleTile(i, true);

#if !defined(DEVICE_TDECK_PRO)
    // Slides down. Not on the e-paper board, where every frame of it would be
    // a refresh: there it is simply there.
    lv_obj_set_y(s_qsPanel, -panelH);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_qsPanel);
    lv_anim_set_values(&a, -panelH, 0);
    lv_anim_set_duration(&a, 150);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, quickPanelSlideExec);
    lv_anim_start(&a);
#endif
}

// ── Keys ─────────────────────────────────────────────────────────────────────
// Called from the key pump ahead of every screen's own handling. Steps aside
// only for a Config message or confirm dialog a tile raised above the panel;
// otherwise swallows every key, so nothing underneath reacts.
static bool quickSettingsOwnsKeys() {
    return isQuickSettingsOpen()
           && !(s_cfgActionMsgModal && quickDialogIsOurs(s_cfgActionMsgBackdrop))
           && !(s_cfgConfirmModal && quickDialogIsOurs(s_cfgConfirmBackdrop));
}

#if QUICK_ENTER_HOLD
// Settles an Enter pressed on a tile: released is a tap, still down after
// kQuickEnterHoldMs is a long press. Runs from loop(), after the key pump has
// read any release.
static void serviceQuickEnterHold() {
    if (!s_qsEnterPending) return;
    const bool held = keyboardHeldKey() == KEY_ENTER;
    if (held && keyboardHeldMs() < kQuickEnterHoldMs) return;
    s_qsEnterPending = false;
    if (!quickSettingsOwnsKeys() || quickPickerOpen()) return;
    if (held) openQuickPicker(s_qsFocus);
    else quickToggleTap(s_qsFocus);
}
#endif

#if defined(DEVICE_M9)
// The d-pad centre (or Enter) held. True when it was spent on a tile; false
// leaves it to put the screen to sleep.
static bool quickSettingsLongEnter() {
    if (!quickSettingsOwnsKeys() || quickPickerOpen()) return false;
    openQuickPicker(s_qsFocus);
    return true;
}
#endif

static bool quickSettingsHandleKey(char k, char rawKey) {
    if (!quickSettingsOwnsKeys()) return false;
#if QUICK_ENTER_HOLD
    if (s_qsEnterPending) {
        // Another key before the release: the Enter was a tap, and comes first.
        s_qsEnterPending = false;
        quickToggleTap(s_qsFocus);
        if (!quickSettingsOwnsKeys()) return false;
    }
#endif
    const bool close = isModalCloseKey(k) || k == KEY_BACK_BTN || k == KEY_BACKSPACE_HOLD
                       || k == KEY_OPEN_QUICK;

    if (quickPickerOpen()) {
        if (close) {
            closeQuickPicker();
        } else if (k == KEY_SCROLL_UP || k == KEY_PREV_CHAN || k == KEY_PAGE_UP) {
            if (s_qsPickerSel > 0) { s_qsPickerSel--; quickPickerPaint(); }
        } else if (k == KEY_SCROLL_DN || k == KEY_NEXT_CHAN || k == KEY_PAGE_DN) {
            if (s_qsPickerSel < s_qsPickerCount - 1) { s_qsPickerSel++; quickPickerPaint(); }
        } else if (k == KEY_ENTER || k == KEY_ROLLER) {
            quickPickerChoose(s_qsPickerSel);
        }
        return true;
    }

    if (close) {
        closeQuickSettings();
        return true;
    }
    const int prev = s_qsFocus;
    if (k == KEY_PREV_CHAN || k == KEY_SCROLL_UP) {
        if (s_qsFocus > 0) s_qsFocus--;
    } else if (k == KEY_NEXT_CHAN || k == KEY_SCROLL_DN) {
        if (s_qsFocus < qtog::kSlots - 1) s_qsFocus++;
    } else if (k == KEY_ENTER || k == KEY_ROLLER) {
#if QUICK_ENTER_HOLD
        // Already released, or from a keyboard that cannot say (Bluetooth,
        // VNC): a tap.
        if (k == KEY_ENTER && keyboardHeldKey() == KEY_ENTER) {
            s_qsEnterPending = true;
            return true;
        }
#endif
        quickToggleTap(s_qsFocus);
        return true;
    } else if (rawKey == 'r' || rawKey == 'R') {
        openQuickPicker(s_qsFocus);
        return true;
    }
    if (prev != s_qsFocus) {
        quickStyleTile(prev, false);
        quickStyleTile(s_qsFocus, false);
    }
    return true;
}

// ── Swipe ────────────────────────────────────────────────────────────────────
// The same indev-level pattern as the channel drawer (channelDrawerIndevCb):
// down from the top edge opens, up from anywhere closes.
#if HAS_TOUCH
static bool s_qsEdgePress = false;

static void quickSettingsIndevCb(lv_event_t *e) {
    lv_indev_t *indev = (lv_indev_t *)lv_event_get_current_target(e);
    if (!indev) return;
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        s_qsEdgePress = (p.y <= kQuickPanelEdgePx);
        return;
    }
    if (code != LV_EVENT_GESTURE) return;
    const lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    const bool fromEdge = s_qsEdgePress;
    s_qsEdgePress = false;
    if (dir == LV_DIR_BOTTOM && fromEdge && !isQuickSettingsOpen()) {
        openQuickSettings();
    } else if (dir == LV_DIR_TOP && isQuickSettingsOpen() && !quickPickerOpen()
               && !quickDialogIsOurs(s_cfgConfirmBackdrop)) {
        closeQuickSettings();
    }
}
#endif

static void quickSettingsAttachTouch(lv_indev_t *indev) {
#if HAS_TOUCH
    if (!indev) return;
    lv_indev_add_event_cb(indev, quickSettingsIndevCb, LV_EVENT_PRESSED, nullptr);
    lv_indev_add_event_cb(indev, quickSettingsIndevCb, LV_EVENT_GESTURE, nullptr);
#else
    LV_UNUSED(indev);
#endif
}
