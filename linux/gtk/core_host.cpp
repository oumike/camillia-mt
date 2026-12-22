// SPDX-License-Identifier: GPL-3.0-or-later
// The core thread behind core_host.h: main_lvgl.cpp's setup() without the
// LVGL UI's own steps, then core::service() in a loop. Compiled with the
// firmware sources, against the Arduino shims.
#include <Arduino.h>
#include <WiFi.h>

#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#include "app/czero_app.h"
#include "battery_util.h"
#include "config_io.h"
#include "core/announce.h"
#include "core/config_store.h"
#include "core/core.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "debug_flags.h"
#include "global_channel.h"
#include "live_util.h"
#include "mesh_proto.h"
#include "node_db.h"

namespace {

std::mutex                        s_mu;
std::condition_variable           s_cv;
std::vector<corehost::CoreEvent>  s_events;
std::deque<std::function<void()>> s_posted;
std::function<void()>             s_wake;
// Set from the first event after a takeEvents() until the next one, so a burst
// of events wakes the GTK main loop once.
std::atomic<bool>                 s_wakePending{false};

template <size_t N>
std::string fixedString(const char (&s)[N]) {
    return std::string(s, strnlen(s, N));
}

}  // namespace

void corehost::push(CoreEvent ev) {
    {
        std::lock_guard<std::mutex> lock(s_mu);
        s_events.push_back(std::move(ev));
    }
    if (!s_wakePending.exchange(true)) s_wake();
}

// Only the names a node has given: until it does, the node list holds ones made
// from its number (node_db.cpp, upsert()).
corehost::NodeName corehost::nodeName(const NodeEntry &e) {
    NodeName n;
    n.id = e.nodeId;
    if (e.hasName) {
        n.longName = fixedString(e.longName);
        if (liveShortNameUsable(e.shortName)) n.shortName = fixedString(e.shortName);
    }
    return n;
}

corehost::NodeName corehost::nodeName(uint32_t id) {
    if (const NodeEntry *e = Nodes.find(id)) return nodeName(*e);
    NodeName n;
    n.id = id;
    return n;
}

corehost::NodeName corehost::selfName() {
    NodeName n;
    n.id = s_myNodeId;
    n.longName = fixedString(s_cfg.nodeLong);
    n.shortName = fixedString(s_cfg.nodeShort);
    return n;
}

namespace {

using corehost::nodeName;
using corehost::push;

// The slot's name, as the chat store lists it (chat_store.cpp, channelList()).
std::string channelName(int chanIdx) {
#if GLOBAL_CHANNEL_ENABLED
    if (chanIdx == CHAN_GLOBAL) return gch::kChannelName;
#endif
    if (chanIdx < 0 || chanIdx >= MESH_CHANNELS) return {};
    const ChannelKey &ck = CHANNEL_KEYS[chanIdx];
    const char *nm = ck.name_buf[0] ? ck.name_buf : ck.name;
    return nm ? std::string(nm, strnlen(nm, sizeof(ck.name_buf))) : std::string();
}

// channelIsMuted() (src/ui/27_rx_relay.inc).
bool channelMuted(int chanIdx) {
    return chanIdx >= 0 && chanIdx < MESH_CHANNELS && CHANNEL_KEYS[chanIdx].muted;
}

// Copies everything out: an event's pointers are only valid during the call.
// What alerts is what LvglMeshListener (src/ui/27_rx_relay.inc) alerts for.
class HostListener : public core::Listener {
public:
    void onTextMessage(const core::TextMessage &m) override {
        chatstore::fileText(m);
        corehost::TextReceived t;
        t.packetId = m.packetId;
        t.from = nodeName(m.from);
        t.to = m.to;
        t.chanIdx = m.chanIdx;
        if (!m.direct) t.channel = channelName(m.chanIdx);
        t.direct = m.direct;
        t.via = m.via;
        t.epoch = m.epoch;
        if (m.text) t.text = m.text;
        t.reaction = m.emoji != 0 && m.replyId != 0;
        if (!t.reaction) chatstore::readMecp(t.text.c_str(), t.decoded, t.severity);
        t.alert = m.via != core::Transport::ChatServer && (m.direct || !channelMuted(m.chanIdx));
        t.notify = t.alert && settingsstore::notificationsOn();
        push(std::move(t));
    }
    void onChatServerBatch(int chanIdx, int count) override {
        corehost::ChatServerBatch b;
        b.chanIdx = chanIdx;
        b.channel = channelName(chanIdx);
        b.count = count;
        b.alert = !channelMuted(chanIdx);
        b.notify = b.alert && settingsstore::notificationsOn();
        push(std::move(b));
    }
    void onNodeUpdated(uint32_t nodeId) override {
        push(corehost::NodeChanged{nodeName(nodeId)});
    }
    void onRouting(const core::RoutingResult &r) override {
        adminstore::routing(r);
        chatstore::fileRouting(r);
        nodestore::traceRouting(r);
    }
    void onTracerouteReply(const MeshPacket &pkt) override {
        nodestore::traceReply(pkt);
    }
    void onAdminReply(const MeshPacket &pkt) override {
        adminstore::reply(pkt);
    }
};
HostListener s_listener;

void bootStatus(const char *msg) {
    push(corehost::BootStep{msg ? msg : ""});
}

void coreMain() {
    // Signals are the GTK main loop's (main_gtk.cpp), and threads the core
    // starts inherit this mask.
    sigset_t sigs;
    sigemptyset(&sigs);
    sigaddset(&sigs, SIGINT);
    sigaddset(&sigs, SIGTERM);
    sigaddset(&sigs, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &sigs, nullptr);

    // main_lvgl.cpp's order. Its loadConfigFromSd() is, for the core, the SD
    // mount and core::loadConfig(); the config store's hooks (the Wi-Fi
    // picker, the panel's orientation) are the LVGL UI's and stay unset.
    sdBegin();
    core::loadConfig();
    // Debug Logging as saved, which loadConfig() leaves to whatever changes it
    // (only its pre-blob reader applies it), as does the LVGL app.
    const bool debug = s_cfg.debugAcks || s_cfg.debugMessages || s_cfg.debugGps;
    debugSetFlags(debug, debug, debug);
    core::beginIdentity(bootStatus);
    core::addListener(&s_listener);
    chartstore::begin();
    webhost::begin();
    // Before batteryInitAdc(), which takes the first sample.
    batterySetCalibrationTrim((int)s_cfg.battCalTrim);
    batteryInitAdc();
    core::beginStores(bootStatus);
    const bool radioReady = core::beginRadio(bootStatus);

    corehost::Started started;
    started.self = corehost::selfName();
    started.radioReady = radioReady;
    // main_lvgl.cpp opens its setup here.
    if (s_firstBoot) started.setup = settingsstore::setupOffer();
    push(std::move(started));
    settingsstore::started();
    webhost::startAtBoot();

    for (;;) {
        std::deque<std::function<void()>> posted;
        {
            std::unique_lock<std::mutex> lock(s_mu);
            // The LVGL app's loop() ends each pass with delay(5); posted work
            // cuts the wait short.
            s_cv.wait_for(lock, std::chrono::milliseconds(5), [] { return !s_posted.empty(); });
            posted.swap(s_posted);
        }
        for (auto &fn : posted) fn();
        // The Wi-Fi shim (app/net_linux.cpp) reports the system's connection
        // only in station mode, which the LVGL app's serviceWifiStation() sets
        // and MQTT waits for.
        if (s_cfg.wifiEnabled && WiFi.getMode() == WIFI_OFF) WiFi.mode(WIFI_STA);
        core::service(millis(), core::ServiceInput{});
        chatstore::service(millis());
        nodestore::service(millis());
        settingsstore::service(millis());
        beaconstore::service(millis());
        weatherstore::service();
        losstore::service();
        mapstore::service();
        mqttmonitorstore::service(millis());
        livefeedstore::service(millis());
        chartstore::service(millis());
        homestore::service(millis());
        themestore::service();
        discoverystore::service(millis());
        mecpstore::service(millis());
        adminstore::service(millis());
        webhost::service();
    }
}

}  // namespace

void corehost::start(std::function<void()> wake) {
    s_wake = std::move(wake);
    std::thread(coreMain).detach();
}

std::vector<corehost::CoreEvent> corehost::takeEvents() {
    s_wakePending.store(false);
    std::vector<CoreEvent> out;
    std::lock_guard<std::mutex> lock(s_mu);
    out.swap(s_events);
    return out;
}

void corehost::post(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lock(s_mu);
        s_posted.push_back(std::move(fn));
    }
    s_cv.notify_one();
}

void corehost::setView(ConversationId conv, bool visible) {
    post([conv, visible] { chatstore::setView(conv, visible); });
}

void corehost::send(SendRequest req) {
    post([req = std::move(req)] { chatstore::send(req); });
}

void corehost::deleteDirect(uint32_t nodeId) {
    post([nodeId] { chatstore::deleteDirect(nodeId); });
}

void corehost::openDirect(uint32_t nodeId) {
    post([nodeId] { chatstore::openDirect(nodeId); });
}

void corehost::checkChatServer() {
    post([] { chatstore::checkChatServer(); });
}

void corehost::announce() {
    post([] {
        queueAnnounce();
        queueTelemetry();
    });
}

void corehost::setFavorite(uint32_t nodeId, bool favorite) {
    post([nodeId, favorite] { nodestore::setFavorite(nodeId, favorite); });
}

void corehost::setIgnored(uint32_t nodeId, bool ignored) {
    post([nodeId, ignored] { nodestore::setIgnored(nodeId, ignored); });
}

void corehost::requestNodeInfo(uint32_t nodeId) {
    post([nodeId] { nodestore::requestNodeInfo(nodeId); });
}

void corehost::requestPosition(uint32_t nodeId) {
    post([nodeId] { nodestore::requestPosition(nodeId); });
}

void corehost::requestMessageInfo(uint32_t from, uint32_t packetId) {
    post([from, packetId] { nodestore::messageInfo(from, packetId); });
}

uint32_t corehost::traceroute(uint32_t nodeId) {
    static std::atomic<uint32_t> s_traces{0};
    const uint32_t token = ++s_traces;
    post([nodeId, token] { nodestore::traceroute(nodeId, token); });
    return token;
}

void corehost::shareNode(uint32_t nodeId) {
    post([nodeId] { nodestore::shareNode(nodeId); });
}

void corehost::removeNode(uint32_t nodeId) {
    post([nodeId] { nodestore::removeNode(nodeId); });
}

void corehost::loadArchived(uint32_t nodeId) {
    post([nodeId] { nodestore::loadArchived(nodeId); });
}

void corehost::restoreNode(uint32_t nodeId) {
    post([nodeId] { nodestore::restoreNode(nodeId); });
}

void corehost::acceptKey(uint32_t nodeId, const PublicKey &key) {
    post([nodeId, key] { nodestore::acceptKey(nodeId, key); });
}

void corehost::rejectKey(uint32_t nodeId, const PublicKey &key) {
    post([nodeId, key] { nodestore::rejectKey(nodeId, key); });
}

void corehost::setSetting(SettingChange change) {
    post([change = std::move(change)] { settingsstore::set(change); });
}

void corehost::saveChannel(ChannelSetting channel) {
    post([channel = std::move(channel)] { settingsstore::saveChannel(channel); });
}

void corehost::clearData(ClearData what) {
    post([what] { settingsstore::clearData(what); });
}

void corehost::setUp(SetupAnswer answer) {
    post([answer = std::move(answer)] { settingsstore::setUp(answer); });
}

void corehost::importSetup(std::string path) {
    post([path = std::move(path)] { settingsstore::importSetup(path); });
}

void corehost::clearBeacons() {
    post([] { beaconstore::clear(); });
}

void corehost::fetchWeather(bool force) {
    post([force] { weatherstore::fetch(force); });
}

uint32_t corehost::lineOfSight(uint32_t nodeId) {
    static std::atomic<uint32_t> s_requests{0};
    const uint32_t token = ++s_requests;
    post([nodeId, token] { losstore::request(nodeId, token); });
    return token;
}

void corehost::cancelLineOfSight(uint32_t token) {
    post([token] { losstore::cancel(token); });
}

uint32_t corehost::mapTiles(std::vector<MapTileKey> tiles) {
    static std::atomic<uint32_t> s_requests{0};
    const uint32_t token = ++s_requests;
    post([tiles = std::move(tiles), token]() mutable { mapstore::request(token, std::move(tiles)); });
    return token;
}

void corehost::cancelMapTiles(uint32_t token) {
    post([token] { mapstore::cancel(token); });
}

void corehost::openMqttMonitor() {
    post([] { mqttmonitorstore::open(); });
}

void corehost::closeMqttMonitor() {
    post([] { mqttmonitorstore::close(); });
}

void corehost::resetMqttMonitor() {
    post([] { mqttmonitorstore::reset(); });
}

void corehost::startMqttScan(uint32_t windowMs, bool save) {
    post([windowMs, save] { mqttmonitorstore::startScan(windowMs, save); });
}

void corehost::sendMqttSummary(int channel, std::string text) {
    post([channel, text = std::move(text)] { mqttmonitorstore::send(channel, text); });
}

void corehost::openLiveFeed() {
    post([] { livefeedstore::open(); });
}

void corehost::closeLiveFeed() {
    post([] { livefeedstore::close(); });
}

void corehost::clearLiveFeed() {
    post([] { livefeedstore::clear(); });
}

void corehost::openCharts() {
    post([] { chartstore::open(); });
}

void corehost::closeCharts() {
    post([] { chartstore::close(); });
}

void corehost::openHome() {
    post([] { homestore::open(); });
}

void corehost::closeHome() {
    post([] { homestore::close(); });
}

void corehost::openDiscovery() {
    post([] { discoverystore::open(); });
}

void corehost::closeDiscovery() {
    post([] { discoverystore::close(); });
}

void corehost::askDiscoveryRun(bool scan) {
    post([scan] { discoverystore::ask(scan); });
}

void corehost::startDiscoverySweep(uint32_t windowMs, bool save) {
    post([windowMs, save] { discoverystore::sweep(windowMs, save); });
}

void corehost::startPresetScan(uint8_t preset, uint32_t windowMs, bool save) {
    post([preset, windowMs, save] { discoverystore::scan(preset, windowMs, save); });
}

void corehost::stopOrClearDiscovery() {
    post([] { discoverystore::stopOrClear(); });
}

void corehost::saveDiscovery() {
    post([] { discoverystore::save(); });
}

void corehost::openMecp() {
    post([] { mecpstore::open(); });
}

void corehost::sendMecp(MecpMessage msg) {
    post([msg = std::move(msg)] { mecpstore::send(msg); });
}

void corehost::startMecpBeacon(bool drill, int channel) {
    post([drill, channel] { mecpstore::start(drill, channel); });
}

void corehost::stopMecpBeacon() {
    post([] { mecpstore::stop(); });
}

void corehost::openCommunityPresets() {
    post([] { communitystore::open(); });
}

void corehost::applyCommunityPreset(int index) {
    post([index] { communitystore::apply(index); });
}

void corehost::openAdmin(uint32_t nodeId) {
    post([nodeId] { adminstore::open(nodeId); });
}

void corehost::sendAdmin(std::string line) {
    post([line = std::move(line)] { adminstore::send(line); });
}

void corehost::quit() {
    post([] { czeroExit(0); });
}

// For quit() and esp_deep_sleep_start() (app/esp_linux.cpp). Unlike the LVGL
// app's (app/main_linux.cpp), it leaves the backlight alone: on the desktop it
// is not the app's.
void czeroExit(int code) {
    flushPersistentState();
    fflush(stdout);
    fflush(stderr);
    // Not exit(): the GTK main loop and the core's own threads are still
    // running, and static destructors would pull objects out from under them.
    _exit(code);
}
