// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// What the core thread's own modules share (core_host.cpp, chat_store.cpp,
// node_store.cpp, settings_store.cpp, beacon_store.cpp, weather_store.cpp,
// los_store.cpp, mqtt_monitor_store.cpp, live_feed_store.cpp, chart_store.cpp,
// discovery_store.cpp, mecp_store.cpp, community_store.cpp, admin_store.cpp,
// map_store.cpp, home_store.cpp, web_host.cpp).
// Compiled with the firmware sources; the GTK side never includes it.
#include "core_host.h"

struct NodeEntry;

namespace corehost {

// core_host.cpp
void     push(CoreEvent ev);
NodeName nodeName(uint32_t id);
NodeName nodeName(const NodeEntry &e);
// This node's, from the settings: the node list does not hold it.
NodeName selfName();

}  // namespace corehost

// chat_store.cpp: what the LVGL UI does with the texts the core receives, done
// for camillia-gtk, and the conversations put together for its chat view.
namespace chatstore {

void fileText(const core::TextMessage &m);
void fileRouting(const core::RoutingResult &r);
// Once per pass of the core's loop: pushes what changed since the last time.
void service(uint32_t nowMs);
void setView(const corehost::ConversationId &conv, bool visible);
void send(const corehost::SendRequest &req);
// A send from the web config's Chat tab: a node's ID when direct, else a
// channel's index. Its outcome goes only to the log, as nobody waits on it.
void sendFromWeb(bool direct, uint32_t target, const char *text, uint32_t replyId, uint32_t emoji);
void deleteDirect(uint32_t nodeId);
void openDirect(uint32_t nodeId);
void checkChatServer();
// An MECP message read out, as the LVGL apps draw it (issue #158): false, and
// nothing set, when the text is not one.
bool readMecp(const char *text, std::string &decoded, int &severity);

}  // namespace chatstore

// node_store.cpp: the node list for camillia-gtk's Nodes view, and what the
// view does with a node.
namespace nodestore {

// Once per pass of the core's loop, like chatstore::service().
void service(uint32_t nowMs);
void setFavorite(uint32_t nodeId, bool favorite);
void setIgnored(uint32_t nodeId, bool ignored);
void requestNodeInfo(uint32_t nodeId);
void requestPosition(uint32_t nodeId);
void messageInfo(uint32_t from, uint32_t packetId);
// corehost::traceroute(), and what answers it, from the core's listener.
void traceroute(uint32_t nodeId, uint32_t token);
void traceRouting(const core::RoutingResult &r);
void traceReply(const MeshPacket &pkt);
void shareNode(uint32_t nodeId);
void removeNode(uint32_t nodeId);
void loadArchived(uint32_t nodeId);
void restoreNode(uint32_t nodeId);
void acceptKey(uint32_t nodeId, const corehost::PublicKey &key);
void rejectKey(uint32_t nodeId, const corehost::PublicKey &key);
// Where this node is: the GPS fix, else the fixed position. False: neither.
bool selfPosition(int32_t &latI, int32_t &lonI);

}  // namespace nodestore

// settings_store.cpp: the settings for camillia-gtk's Preferences window, and
// what a change to each does.
namespace settingsstore {

// Once per pass of the core's loop, like chatstore::service().
void service(uint32_t nowMs);
// Once the core has started: what a change that restarted Camillia left to be
// said, as a corehost::Notice.
void started();
void set(const corehost::SettingChange &change);
void saveChannel(const corehost::ChannelSetting &channel);
void clearData(const corehost::ClearData &what);
// onWebCfgSaved(): what a save from the web config applies. False when the
// settings could not be written.
bool webSaved();
// First-boot setup (src/ui/23_ota_onboarding.inc): what it offers, and
// corehost::setUp() and corehost::importSetup().
corehost::SetupOffer setupOffer();
void setUp(const corehost::SetupAnswer &answer);
void importSetup(const std::string &path);
// Whether messages that alert are to be desktop notifications: camillia-gtk's
// own setting, kept apart from the config the LVGL apps share.
bool notificationsOn();
// What a change about to restart Camillia leaves to be said once it is back,
// as the Notice started() pushes.
void leaveNotice(const std::string &text, bool warning);
// This node's role, as the Device Role row names it.
std::string roleName();

}  // namespace settingsstore

// beacon_store.cpp: the mesh beacons for camillia-gtk's Beacons window.
namespace beaconstore {

// Once per pass of the core's loop, like chatstore::service().
void service(uint32_t nowMs);
void clear();

}  // namespace beaconstore

// weather_store.cpp: the weather for camillia-gtk's Weather window.
namespace weatherstore {

// corehost::fetchWeather().
void fetch(bool force);
// The Home view's look, once a minute while it is open: a fetch when the
// reading is no longer the answer, as fetch() decides, and there is a network
// and a position. Its end is the Weather window's only if a reading came.
void glance();
// The last reading fetched, if any.
const std::optional<corehost::Weather> &reading();
// Once per pass of the core's loop: the end of a fetch, when one is watched.
void service();

}  // namespace weatherstore

// los_store.cpp: the line of sight to a node, for camillia-gtk's window.
namespace losstore {

// corehost::lineOfSight() and cancelLineOfSight().
void request(uint32_t nodeId, uint32_t token);
void cancel(uint32_t token);
// Once per pass of the core's loop: the end of a fetch, and the next to start.
void service();

}  // namespace losstore

// map_store.cpp: the map tiles, for camillia-gtk's Locate and Node Map.
namespace mapstore {

// corehost::mapTiles() and cancelMapTiles().
void request(uint32_t token, std::vector<corehost::MapTileKey> tiles);
void cancel(uint32_t token);
// Once per pass of the core's loop: a few tiles read from the cache, the end
// of a fetch, and the next to start.
void service();

}  // namespace mapstore

// mqtt_monitor_store.cpp: the MQTT monitor for camillia-gtk's window.
namespace mqttmonitorstore {

// The corehost:: calls of the same names.
void open();
void close();
void reset();
void startScan(uint32_t windowMs, bool save);
void send(int channel, const std::string &text);
// Once per pass of the core's loop, while it is open: the scan's end and its
// file, and what the window is told.
void service(uint32_t nowMs);

}  // namespace mqttmonitorstore

// live_feed_store.cpp: the Live feed for camillia-gtk's window.
namespace livefeedstore {

// The corehost:: calls: openLiveFeed() and the rest.
void open();
void close();
void clear();
// Once per pass of the core's loop, while it is open: what the window is told.
void service(uint32_t nowMs);

}  // namespace livefeedstore

// chart_store.cpp: the Live screen's chart history, for camillia-gtk's chart
// windows and the web config page's sparklines.
namespace chartstore {

// With the core's listener, before the radio starts: it feeds the charts.
void begin();
// corehost::openCharts() and closeCharts().
void open();
void close();
// Once per pass of the core's loop, while a window is open: what it is told.
void service(uint32_t nowMs);

}  // namespace chartstore

// home_store.cpp: the status band and hero of camillia-gtk's Home view.
namespace homestore {

// corehost::openHome() and closeHome().
void open();
void close();
// Once per pass of the core's loop, while it is open: the weather's look, and
// what the view is told.
void service(uint32_t nowMs);

}  // namespace homestore

// theme_store.cpp: the theme, for camillia-gtk's style sheet.
namespace themestore {

// Once per pass of the core's loop: sends a ThemeChanged when the theme the
// settings name has changed.
void service();

}  // namespace themestore

// discovery_store.cpp: Discovery, for camillia-gtk's window.
namespace discoverystore {

// The corehost:: calls: openDiscovery() and the rest.
void open();
void close();
void ask(bool scan);
void sweep(uint32_t windowMs, bool save);
void scan(uint8_t preset, uint32_t windowMs, bool save);
void stopOrClear();
void save();
// Brings the radio home from a preset scan before a settings change saves the
// channels or retunes it, as the LVGL UI's onWebCfgSaved() does: from
// settings_store.cpp and community_store.cpp.
void endScan();
// Once per pass of the core's loop, open or not, as a sweep runs on when the
// window closes: a run's end and its file, and what the window is told.
void service(uint32_t nowMs);

}  // namespace discoverystore

// mecp_store.cpp: the MECP messages and beacon, for camillia-gtk's MECP form.
namespace mecpstore {

// The corehost:: calls: openMecp() and the rest.
void open();
void send(const corehost::MecpMessage &msg);
void start(bool drill, int channel);
void stop();
// Once per pass of the core's loop: the beacon's next send.
void service(uint32_t nowMs);

}  // namespace mecpstore

// community_store.cpp: the community presets, for camillia-gtk's Preferences
// and the web config.
namespace communitystore {

// The corehost:: calls: openCommunityPresets() and applyCommunityPreset().
void open();
void apply(int index);
// A preset the web config's page has said it is applying: why not goes to
// the log and to the window, as a Notice.
void applyFromWeb(int index);

}  // namespace communitystore

// admin_store.cpp: the remote admin session, for camillia-gtk's Remote Admin
// window and the web config's terminal, and the probe of the favorites that
// fills the admin peer list.
namespace adminstore {

// The corehost:: calls: openAdmin() and sendAdmin().
void open(uint32_t nodeId);
void send(const std::string &line);
// From the core's listener, before the rest: the probe's answers, else the
// session's.
void routing(const core::RoutingResult &r);
void reply(const MeshPacket &pkt);
// Once per pass of the core's loop: the session's timeout, the probe's next
// ask, and what the window is told.
void service(uint32_t nowMs);

}  // namespace adminstore

// web_host.cpp: the web config, served from the core thread.
namespace webhost {

// Before the radio starts, which may announce this node: announces hold off
// while a browser waits on the page.
void begin();
// Once the core has started, if it was left on.
void startAtBoot();
// Once per pass of the core's loop, after the core's own.
void service();
// Switches it on or off, and keeps it so: nullptr, or why it could not start.
const char *setEnabled(bool on);
bool enabled();
// nullptr, or what it is doing that its switch does not say.
const char *stateNote();
// Where a browser finds it, while it runs: "" otherwise.
std::string address();

}  // namespace webhost
