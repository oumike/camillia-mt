#pragma once
// Embedded web configuration server lifecycle and state/query APIs.
#include "config_io.h"
#include "storage.h"
#include "web_theme.h"

// The active on-device theme's colours, for the page to wear. Defined in
// main_lvgl.cpp from the palette applyUiThemePalette() derived; returns false
// (page falls back to Camillia Dark) where no palette exists.
bool webCfgThemeColors(WebThemeColors *out);

// Licensed (amateur) mode transactions, defined in main_lvgl.cpp beside the
// config and channel persistence they drive; declared here so web config can
// reach them as the device UI does. "Am I licensed" is lic::active()
// (licensed_mode.h), fixed at boot.
//   enterLicensedMode: normalises the call sign, sets the long name, strips
//     every channel key, disables "admin", forces LOCAL_ONLY, sets TX power
//     (1..Radio.maxOutputDbm()), saves and reboots. Returns false with a reason in err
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

// The Files tab: browse, upload, download, copy and delete on device storage.
// Every board has storage today; the guard is for one that someday does not.
// A tab on the full page; a section of the lite page on the Cardputer, which
// never serves anything else. Never in AP mode on any board.
// Whether it is switched on is cfgWebFilesEnabled(), set on the device.
#if HAS_FILE_STORAGE
#  define HAS_WEB_FILES 1
#else
#  define HAS_WEB_FILES 0
#endif

// Called by the web server after it writes new values into *cfg. Returns false
// when the settings could not be written to flash (NVS full), so a handler that
// is about to reboot can report it instead of losing the settings.
typedef bool (*WebCfgSaveCb)();
// Called by the web server to capture the current device screen as PNG.
// outPath points to a writable file path that should be replaced with fresh PNG data.
// Returns true on success.
typedef bool (*WebCfgScreenshotPngCb)(const char *outPath);

// Connect to the configured WiFi network and start the HTTP config server.
// cfg    — live config struct; the server reads and writes nodeLong/nodeShort.
// onSave — called on the main thread after a successful /save POST.
// Returns true on success; false if the network is unreachable (timeout ~10 s).
bool webCfgBegin(RhinoConfig *cfg, WebCfgSaveCb onSave,
				 WebCfgScreenshotPngCb onScreenshotPng = nullptr);

// Stop HTTP server and bring down WiFi.
void webCfgEnd();

// Must be called from loop() while the server is running.
void webCfgLoop();

// Applies a new idle timeout (seconds, 0 = never) to the session that is
// running now, not only the next one -- so lengthening it from the device cannot
// be cut short by the old value. Safe to call whether or not the server is up.
void webCfgSetIdleTimeoutS(uint32_t secs);

// True while the server is active.
bool webCfgRunning();
// True when the last webCfgBegin() failed only because the station was not up
// and the MQTT bridge, which needs it, ruled out the AP fallback. Web config
// is still wanted: start it again once WiFi connects.
bool webCfgStartDeferred();

// Milliseconds since the last HTTP request, or UINT32_MAX when the server is
// not running. The clock starts when the server comes up rather than at the
// first request, because someone who has just switched web config on is about
// to open the page — that window is exactly as busy as one full of requests.
//
// Callers use it to keep multi-second work off the main loop while a browser is
// waiting on it: webCfgLoop() only runs once per loop pass, so anything that
// blocks in that pass is a request nobody answers. See the announce holds in
// main_lvgl.cpp.
uint32_t webCfgMsSinceRequest();

// True once the server has gone webCfgIdleTimeoutS seconds with no HTTP
// request. The main loop polls this and performs the teardown itself, so the
// shutdown takes the same path as the manual toggle (radio down, station
// re-associated, buffers restored). Always false while onboarding.
bool webCfgIdleExpired();

// DHCP-assigned IP address string — valid only while running, empty otherwise.
const char *webCfgIP();

// Returns true (and clears the flag) if the web UI requested a NODEINFO broadcast.
bool webCfgAnnounceRequested();

// Queue a NODEINFO+position re-announce to be processed in the main loop.
// Also forces immediate telemetry broadcast when telemetry is enabled.
void webCfgQueueAnnounce();

// Returns true (and clears the flag) if the web UI requested telemetry TX.
bool webCfgTelemetryRequested();

// Queue immediate telemetry TX to be processed in the main loop.
// Sends device telemetry and environment telemetry when available.
void webCfgQueueTelemetry();

// ── Chat tab send bridge ──────────────────────────────────────────
// The Chat tab's POST handler queues a single pending send here; the main loop
// drains it (it owns the node id and the LoRa TX path). isDm selects the DM vs
// channel path; targetId is a node id (DM) or channel index (channel). emoji
// non-zero marks a tapback reaction.
void webCfgQueueChatSend(bool isDm, uint32_t targetId, const char *text,
                         uint32_t replyId, uint32_t emoji);
// ── camillia chat server ─────────────────────────────────────────
// The client lives in the main loop (it owns LoRa and the client state), so the
// web UI queues "use this server" / "clear" / "check now" here and the loop
// drains them, posting the check outcome back for the next page render.
void webCfgQueueChatServerSet(uint32_t nodeId);          // 0 = clear
bool webCfgTakeChatServerSet(uint32_t &nodeId);
void webCfgQueueChatServerCheck();
bool webCfgTakeChatServerCheck();
void webCfgSetChatServerResult(const char *msg);
const char *webCfgChatServerResult();                    // "" until a check has been tried

// If a chat send is pending, copy it out (clearing the slot) and return true.
bool webCfgTakeChatSend(bool &isDm, uint32_t &targetId,
                        char *text, size_t textLen,
                        uint32_t &replyId, uint32_t &emoji);

#if HAS_ADMIN_TERMINAL
// The remote admin session lives in main_lvgl.cpp beside the transport it
// drives; these are how the web terminal reaches it. There is one session, not
// one per UI -- the browser continues whatever the device already had open
// rather than racing it for the remote's session key.
bool        webCfgAdminSessionOpen();
uint32_t    webCfgAdminNodeId();
uint32_t    webCfgAdminRevision();
bool        webCfgAdminBusy();
bool        webCfgAdminAwaitingConfirm();
int         webCfgAdminLineCount();
const char *webCfgAdminLine(int i, uint8_t &kind);
// Opens on a node, or returns false when it is not a confirmed peer. Safe to
// call on the node already open: it is then a no-op rather than a reset.
bool        webCfgAdminOpen(uint32_t nodeId);
void        webCfgAdminSubmit(const char *line);
bool        webCfgAdminVerify(uint32_t nodeId);

// Restarts the favourites sweep on demand -- the same walk the boot probe does,
// so a node that was off or out of range at boot can be picked up without a
// reboot. Rate limited; `waitSecs` is filled with the remainder when it is.
//
// Returns the number of favourites it will ask, or one of these:
//
// Deliberately not gated on a terminal being open. A session outlives the
// window it was opened in by design, so "a session exists" says nothing about
// whether anyone is looking at one; the sweep stands aside for a command
// actually in flight instead.
enum {
    ADMIN_RESCAN_COOLING = -1,  // too soon; waitSecs says how soon
    ADMIN_RESCAN_NOTHING = -2,  // no favourite carries a public key
};
int         webCfgAdminRescanFavorites(uint32_t &waitSecs);
#endif

// Pending "set the clock to this" request from the config form, drained on the
// main loop where the system clock is owned. Fields are local wall-clock time in
// 24-hour form. Returns false when nothing is queued.
bool webCfgTakeManualTime(int &year, int &mon, int &day, int &hour, int &minute);

// Pending community preset from the LoRa Radio section (a kCommunityPresets
// index), handed over once the browser has had its redirect. The main loop
// applies it through the cfg CLI, which reboots. False when none is due.
bool webCfgTakeCommunityPreset(int &idx);

#if HAS_VNC_HOST
// Remote-tab checkbox request, queued by the HTTP handler and applied by the
// main loop that owns VNC allocation and persistence.
bool webCfgTakeVncToggle(bool &enabled);
#endif

// True if the server is running in first-boot WiFi onboarding mode.
bool webCfgIsOnboarding();

// True while the server is running as "web config lite" — the SoftAP variant,
// serving the Config tab only. False for the full config served over STA.
bool webCfgIsLite();

// Called roughly every 100 ms while webCfgBegin() blocks waiting for the
// station to associate — up to ten seconds, and the longest single step of a
// boot. Lets a caller that owns the display keep a progress indicator moving
// through it. Optional; pass null to disable.
void webCfgSetWaitCb(void (*cb)());

// The station credentials webCfgBegin() should associate with. The device may
// be joined to a network picked in the on-device WiFi list rather than the one
// stored in RhinoConfig, and that choice lives in the UI layer — so it has to be
// pushed here before starting, alongside webCfgSetForceAp(). Passing null or an
// empty ssid clears the override and falls back to the stored credentials.
//
// Without this, turning web config on while joined to a picked network dials the
// *stored* SSID instead, times out, and drops to AP fallback — taking the device
// off the network it was just reachable on.
void webCfgSetStaCreds(const char *ssid, const char *pass);

// Force the next webCfgBegin() to bring up the SoftAP even when WiFi
// credentials are saved. Backs the "AP" entry in the on-device WiFi picker,
// which lets a user reach web config without joining their network.
void webCfgSetForceAp(bool force);

// True while the server is up AND this board had to free its chat/DM buffers to
// fit the WiFi stack (no-PSRAM boards). Messages are dropped, not queued, for
// the duration — callers should say so rather than let it look like a fault.
bool webCfgChatPaused();

// Current WiFi credentials (updated by web UI save, used by NVS save callback)
const char *webCfgWifiSsid();
const char *webCfgWifiPass();

// Forgets the cached credentials above. persistConfigToPrefs() folds them back
// into the settings blob whenever they are non-empty, so anything that deletes
// the configured network has to clear them here too or the next save restores
// what was just removed.
void webCfgClearWifiCreds();

// ── Live chart history snapshot API ───────────────────────────────
// Allows the web UI to render the same channel-utilization and SNR/RSSI
// sparklines as the on-device live feed (keyboard shortcuts u/s).
// values[] is filled oldest -> newest; only the first `count` entries are valid.
struct WebChartSnapshot {
    static constexpr int CAP = 60;
    float values[CAP];
    int count;
    bool hasLast;
    float lastVal;
};
void webChartSnapshotChUtil(WebChartSnapshot &out);
void webChartSnapshotAirUtil(WebChartSnapshot &out);
void webChartSnapshotSnr(WebChartSnapshot &out);
void webChartSnapshotRssi(WebChartSnapshot &out);
