#include "mqtt_bridge.h"
#include "debug_flags.h"
#include "global_channel.h"
#include <WiFi.h>
#include <WiFiClient.h>
#include <PubSubClient.h>
#include <atomic>

// ── Tunables ──────────────────────────────────────────────────
namespace {
constexpr uint32_t kMinBackoffMs        = 2000;    // first reconnect delay
constexpr uint32_t kMaxBackoffMs        = 60000;   // cap between reconnect tries
constexpr int      kMqttBufferBytes     = 512;     // whole MQTT packet (topic+payload)
// PubSubClient::connect() is blocking and defaults to MQTT_SOCKET_TIMEOUT (15s).
// A stuck connect therefore freezes the whole UI, so cap it much lower: the TCP
// handshake and the CONNACK wait each get a few seconds. Name resolution, which
// neither bounds, is done off the loop (see resolveBroker()).
constexpr uint16_t kConnectTimeoutSecs  = 3;
constexpr uint32_t kTcpConnectTimeoutMs = 3000;
constexpr uint16_t kTlsPort             = 8883;    // legacy; no TLS client here
constexpr uint16_t kPlainPort           = 1883;

const RhinoConfig *s_cfg      = nullptr;
uint32_t           s_myNodeId = 0;
MqttInjectFn       s_inject   = nullptr;

WiFiClient       s_plain;
PubSubClient     s_mqtt;

uint16_t s_activePort     = 0;    // port actually used (may differ from cfg)

// Broker address, resolved by a one-shot worker. WiFi.hostByName() can wait
// ~15 s on a dead name, plus up to 16 s more for the process-wide DNS lock
// (see weather.cpp), so it must never run on the loop.
enum : uint8_t { DNS_IDLE, DNS_BUSY, DNS_OK, DNS_FAIL };
std::atomic<uint8_t> s_dnsState{DNS_IDLE};
char      s_dnsHost[sizeof(RhinoConfig::mqttServer)] = {0};   // owned by the worker while busy
IPAddress s_dnsResult;
IPAddress s_brokerIp;
bool      s_brokerIpValid = false;
uint32_t s_lastAttemptMs  = 0;
uint32_t s_backoffMs      = kMinBackoffMs;
bool     s_configured     = false;   // transport/server pushed into s_mqtt

void gatewayId(char *out, size_t cap) {
    snprintf(out, cap, "!%08lx", (unsigned long)s_myNodeId);
}

// ── Topic monitor state ───────────────────────────────────────
// Allocated only while a screen is watching; see mqttMonitorStart().
MqttTopicStat *s_monTable     = nullptr;
uint32_t      *s_monHashes    = nullptr;   // parallel to s_monTable, see monRecord()
int            s_monCount     = 0;
uint32_t       s_monTotal     = 0;
uint32_t       s_monOther     = 0;
uint32_t       s_monTopicSeq  = 0;

inline void monBump(uint32_t &c) {
    if (c < kMqttMonitorCountMax) c++;
}

uint32_t monHash(const char *s) {
    uint32_t h = 2166136261UL;                 // FNV-1a
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619UL;
    return h;
}

// "<root>/2/e/<channel>/<gateway>" reduced to "<channel>". The root is the same
// on every message and the gateway is the thing being merged away, so what is
// left is the one field the row is about. A topic with no envelope marker at all
// falls back to its own first segment, which is wrong in an obvious way on
// screen rather than wrong in a way that looks like data.
void monTopicKey(const char *topic, char *out, size_t outLen) {
    // Anchored on the envelope marker rather than on the configured root string.
    // "/2/e/" is the structural part of the topic and cannot move; matching the
    // root by text would key every message on "msh" the moment the root carried
    // a stray trailing slash, or was edited while the screen was up.
    const char *start = strstr(topic, "/2/e/");
    start = start ? start + 5 : topic;

    // Up to the gateway separator, or the whole remainder when there is none.
    size_t n = 0;
    while (start[n] && start[n] != '/' && n + 1 < outLen) n++;
    memcpy(out, start, n);
    out[n] = '\0';
}

void monRecord(const char *topic) {
    if (!s_monTable || !topic || !topic[0]) return;

    monBump(s_monTotal);

    char key[MQTT_MONITOR_TOPIC_MAX];
    monTopicKey(topic, key, sizeof(key));
    if (!key[0]) return;                       // nothing between the separators
    const uint32_t h = monHash(key);

    // Hash first, strcmp only on a hit: a busy broker can push hundreds of
    // messages a second through here, and this runs on the main loop.
    for (int i = 0; i < s_monCount; i++) {
        if (s_monHashes[i] != h) continue;
        if (strcmp(s_monTable[i].channel, key) != 0) continue;
        monBump(s_monTable[i].count);
        return;
    }

    if (s_monCount >= MQTT_MONITOR_TOPIC_SLOTS) {
        // Table full. New channels are counted in bulk rather than evicting a row
        // the user is watching — this screen is about what is on the air, and a
        // list that reshuffles itself is not readable.
        monBump(s_monOther);
        return;
    }

    MqttTopicStat &e = s_monTable[s_monCount];
    memcpy(e.channel, key, sizeof(key));
    e.count = 1;
    s_monHashes[s_monCount] = h;
    s_monCount++;
    s_monTopicSeq++;
}

// Recent downlinks and the gateway each came through; see mqttBridgeGatewayFor().
// Sixteen covers the gap between delivery and the UI asking about a message
// many times over: the question is asked of messages already on screen.
struct GatewaySeen {
    uint32_t from;
    uint32_t id;
    uint32_t gateway;
};
constexpr int kGatewaySeenCount = 16;
GatewaySeen s_gatewaySeen[kGatewaySeenCount] = {};
int s_gatewaySeenNext = 0;

// "!aabbccdd" as the topic's last segment, or 0.
uint32_t topicGatewayNode(const char *topic) {
    if (!topic) return 0;
    const char *last = strrchr(topic, '/');
    last = last ? last + 1 : topic;
    if (last[0] != '!' || strlen(last) != 9) return 0;
    char *end = nullptr;
    const unsigned long v = strtoul(last + 1, &end, 16);
    return (end && *end == '\0') ? (uint32_t)v : 0;
}

// Downlink: decode a received ServiceEnvelope and hand it to the app sink.
void onMessage(char *topic, uint8_t *payload, unsigned int len) {
    // Counted before the inject gate: the monitor is interested in every message
    // that lands, including ones no sink wants.
    if (s_monTable && topic) monRecord(topic);

    if (!s_inject) return;
    // Global's tree belongs to the Global connection alone. A configured broker
    // that also carries it (the same server, a root above it) must not hand
    // those packets to the mesh path, which files by channel name and could
    // relay them onto LoRa. Only while Global is on: otherwise nothing else
    // receives them, and they are ordinary traffic under the user's own root.
#if GLOBAL_CHANNEL_ENABLED
    if (s_cfg && s_cfg->globalEnabled && gch::isGlobalTopic(topic)) return;
#endif
    MeshHdr hdr;
    uint8_t cipher[240];
    size_t  cipherLen = 0;
    bool    plaintext = false;
    char    chan[16];
    bool decoded = decodeServiceEnvelope(payload, len, hdr, cipher, sizeof(cipher),
                                         cipherLen, plaintext, chan, sizeof(chan));
    // Serial.printf("[mqtt] downlink rx topic=%s len=%u decoded=%d chan=%s from=%08lx\n",
    //               topic ? topic : "(null)", len, decoded ? 1 : 0,
    //               decoded ? chan : "?", decoded ? (unsigned long)hdr.from : 0UL);
    if (!decoded) {
        Serial.printf("[mqtt] downlink drop: no ciphertext and no decoded payload, "
                      "or oversized (topic=%s len=%u)\n", topic ? topic : "(null)", len);
        return;
    }
    // Before the inject, so the gateway is known by the time anything asks.
    const uint32_t gw = topicGatewayNode(topic);
    if (gw != 0) {
        s_gatewaySeen[s_gatewaySeenNext] = { hdr.from, hdr.id, gw };
        s_gatewaySeenNext = (s_gatewaySeenNext + 1) % kGatewaySeenCount;
    }
    s_inject(hdr, cipher, cipherLen, plaintext, chan);
}

void applyTransport() {
    // Plaintext only. TLS was removed from this firmware: the handshake needs
    // ~40KB of contiguous internal heap, which these boards can't reliably spare,
    // and channel payloads are already end-to-end encrypted with the channel key.
    s_mqtt.setClient(s_plain);

    // Configs saved before TLS was removed still hold 8883. Connecting in the
    // clear to a TLS port gets no CONNACK, and the blocking connect() then stalls
    // the main loop for its whole timeout — which presents as the firmware
    // hanging. Migrate to the plaintext port rather than stalling.
    s_activePort = s_cfg->mqttPort;
    if (s_activePort == kTlsPort) {
        debugLogMessages("[mqtt] port %u is TLS-only; using %u (no TLS in firmware)\n",
                         (unsigned)kTlsPort, (unsigned)kPlainPort);
        s_activePort = kPlainPort;
    }

    // Bound the blocking connect so a bad endpoint can't freeze the UI. The
    // server is set by address in attemptConnect(), once resolved.
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    s_plain.setConnectionTimeout(kTcpConnectTimeoutMs);
#else
    s_plain.setTimeout((kTcpConnectTimeoutMs + 999) / 1000);
#endif
    s_mqtt.setSocketTimeout(kConnectTimeoutSecs);
    s_mqtt.setBufferSize(kMqttBufferBytes);
    s_mqtt.setCallback(onMessage);
    s_configured = true;
}

// Subscribe to the configured root's envelope wildcard. Both the downlink sink
// and the topic monitor want exactly this filter, so a re-subscribe for the
// second one is a no-op at the broker (MQTT replaces a filter, it does not
// stack it) and no message is delivered twice.
void subscribeRoot() {
    if (!s_cfg || !s_mqtt.connected()) return;
    if (!s_inject && !s_monTable) return;      // nobody is listening
    char topic[80];
    snprintf(topic, sizeof(topic), "%s/2/e/#", s_cfg->mqttRoot);
    s_mqtt.subscribe(topic);
}

void dnsTask(void *) {
    IPAddress ip;
    const bool ok = WiFi.hostByName(s_dnsHost, ip) == 1 && (uint32_t)ip != 0;
    s_dnsResult = ip;
    s_dnsState.store(ok ? DNS_OK : DNS_FAIL, std::memory_order_release);
    vTaskDelete(nullptr);
}

void backOff(uint32_t now) {
    s_backoffMs = s_backoffMs * 2 < kMaxBackoffMs ? s_backoffMs * 2 : kMaxBackoffMs;
    s_lastAttemptMs = now;
}

// Non-blocking. True with the broker's address in ip; false while a lookup is
// running (poll again next loop) or after one failed (backed off).
bool resolveBroker(uint32_t now, IPAddress &ip) {
    const char *host = s_cfg->mqttServer;
    if (ip.fromString(host)) return true;
    if (s_brokerIpValid) { ip = s_brokerIp; return true; }

    const uint8_t st = s_dnsState.load(std::memory_order_acquire);
    if (st == DNS_BUSY) return false;
    if (st == DNS_OK || st == DNS_FAIL) {
        s_dnsState.store(DNS_IDLE, std::memory_order_relaxed);
        if (strcmp(s_dnsHost, host) != 0) return false;   // config changed mid-lookup
        if (st == DNS_OK) {
            s_brokerIp = s_dnsResult;
            s_brokerIpValid = true;
            ip = s_brokerIp;
            return true;
        }
        backOff(now);
        debugLogMessages("[mqtt] DNS failed for %s, backoff=%lums\n", host,
                         (unsigned long)s_backoffMs);
        return false;
    }

    strncpy(s_dnsHost, host, sizeof(s_dnsHost) - 1);
    s_dnsHost[sizeof(s_dnsHost) - 1] = '\0';
    s_dnsState.store(DNS_BUSY, std::memory_order_release);
    if (xTaskCreate(dnsTask, "mqtt_dns", 3072, nullptr, 1, nullptr) != pdPASS) {
        s_dnsState.store(DNS_IDLE, std::memory_order_relaxed);
        backOff(now);
    }
    return false;
}

// True when it made the blocking connect() call.
bool attemptConnect(uint32_t now) {
    if (!s_configured) applyTransport();

    IPAddress ip;
    if (!resolveBroker(now, ip)) return false;
    s_mqtt.setServer(ip, s_activePort);

    char clientId[16];
    gatewayId(clientId, sizeof(clientId));

    bool ok = s_mqtt.connect(clientId,
                             s_cfg->mqttUser[0] ? s_cfg->mqttUser : nullptr,
                             s_cfg->mqttPass[0] ? s_cfg->mqttPass : nullptr);

    if (ok) {
        s_backoffMs = kMinBackoffMs;
        debugLogMessages("[mqtt] connected %s:%u\n", s_cfg->mqttServer, (unsigned)s_activePort);
        subscribeRoot();
    } else {
        // Re-resolve next time: the name may have moved.
        s_brokerIpValid = false;
        backOff(now);
        debugLogMessages("[mqtt] connect failed state=%d, backoff=%lums\n",
                         s_mqtt.state(), (unsigned long)s_backoffMs);
    }
    s_lastAttemptMs = now;
    return true;
}
} // namespace

// ── Public API ────────────────────────────────────────────────
void mqttBridgeBegin(const RhinoConfig *cfg, uint32_t myNodeId) {
    s_cfg = cfg;
    s_myNodeId = myNodeId;
}

void mqttBridgeSetInject(MqttInjectFn fn) { s_inject = fn; }

bool mqttBridgeGatewayFor(uint32_t from, uint32_t packetId, uint32_t &gatewayNode) {
    for (int i = 0; i < kGatewaySeenCount; i++) {
        const GatewaySeen &g = s_gatewaySeen[i];
        if (g.gateway != 0 && g.from == from && g.id == packetId) {
            gatewayNode = g.gateway;
            return true;
        }
    }
    return false;
}

void mqttBridgeConfigChanged() {
    if (s_mqtt.connected()) s_mqtt.disconnect();
    s_configured = false;      // re-push server/transport on next attempt
    s_brokerIpValid = false;
    s_backoffMs  = kMinBackoffMs;
    s_lastAttemptMs = 0;
}

bool mqttBridgeConnected() { return s_mqtt.connected(); }

// ── Topic monitor ─────────────────────────────────────────────
bool mqttMonitorStart() {
    if (s_monTable) return true;               // already counting

    // One allocation for the rows, one for the hash sidecar. Both are freed on
    // stop; nothing here is touched while the monitor is off.
    s_monTable = (MqttTopicStat *)calloc(MQTT_MONITOR_TOPIC_SLOTS, sizeof(MqttTopicStat));
    if (!s_monTable) return false;
    s_monHashes = (uint32_t *)calloc(MQTT_MONITOR_TOPIC_SLOTS, sizeof(uint32_t));
    if (!s_monHashes) {
        free(s_monTable);
        s_monTable = nullptr;
        return false;
    }

    s_monCount = 0;
    s_monTotal = 0;
    s_monOther = 0;
    s_monTopicSeq++;

    // The bridge subscribes on connect, but only when it connected with a
    // listener; ask again in case this monitor is the first one.
    subscribeRoot();
    return true;
}

void mqttMonitorStop() {
    if (!s_monTable) return;
    free(s_monTable);
    free(s_monHashes);
    s_monTable  = nullptr;
    s_monHashes = nullptr;
    s_monCount  = 0;
    s_monTotal  = 0;
    s_monOther  = 0;
    s_monTopicSeq++;
    // The subscription itself stays: the downlink sink wants the same filter,
    // and dropping it here would silence the bridge.
}

bool mqttMonitorActive() { return s_monTable != nullptr; }

int mqttMonitorTopicCount() { return s_monCount; }

const MqttTopicStat *mqttMonitorTopicAt(int index) {
    if (!s_monTable || index < 0 || index >= s_monCount) return nullptr;
    return &s_monTable[index];
}

uint32_t mqttMonitorTotalMsgs() { return s_monTotal; }
uint32_t mqttMonitorOtherMsgs() { return s_monOther; }
uint32_t mqttMonitorTopicSeq() { return s_monTopicSeq; }

#if GLOBAL_CHANNEL_ENABLED
namespace { bool globalLoop(uint32_t nowMs, bool mayBlock); }
#endif

// True when this pass made a blocking connect() call.
static bool configuredLoop(uint32_t nowMs) {
    if (!s_cfg || !s_cfg->wifiEnabled || !s_cfg->mqttEnabled || s_myNodeId == 0) {
        if (s_mqtt.connected()) s_mqtt.disconnect();
        return false;
    }
#if !defined(DEVICE_CARDPUTER_ZERO)
    // The CardputerZero joins whatever network the OS is on (issue #162) and
    // never has station credentials of its own, so this check would keep the
    // bridge off for good; WiFi.status() below reflects the system link there.
    if (!s_cfg->wifiSsid[0]) return false;   // no station credentials configured
#endif

    if (WiFi.status() != WL_CONNECTED) return false;  // station link managed by main loop

    if (s_mqtt.connected()) {
        s_mqtt.loop();
        return false;
    }

    if (s_lastAttemptMs != 0 && (nowMs - s_lastAttemptMs) < s_backoffMs) return false;
    return attemptConnect(nowMs);
}

void mqttBridgeLoop(uint32_t nowMs) {
    const bool blocked = configuredLoop(nowMs);
#if GLOBAL_CHANNEL_ENABLED
    // At most one blocking connect per pass: two dead brokers back to back
    // would freeze the UI for twice the timeout.
    globalLoop(nowMs, !blocked);
#else
    (void)blocked;
#endif
}

namespace {
// Shared envelope publish used by both the RX (heard) and TX (self) uplink paths.
void publishEnvelope(const MeshHdr &hdr, const uint8_t *cipher, size_t cipherLen,
                     float snr, int32_t rssi, const char *chanName) {
    if (!s_mqtt.connected() || !chanName || !chanName[0] || cipherLen == 0) return;

    char gw[16];
    gatewayId(gw, sizeof(gw));

    uint8_t env[400];
    size_t n = encodeServiceEnvelope(hdr, cipher, cipherLen, snr, rssi, /*rxTime=*/0,
                                     chanName, gw, env, sizeof(env));
    if (n == 0) {
        Serial.printf("[mqtt] uplink DROP: envelope too big (chan=%s cipher=%u)\n",
                      chanName, (unsigned)cipherLen);
        return;
    }

    char topic[96];
    snprintf(topic, sizeof(topic), "%s/2/e/%s/%s", s_cfg->mqttRoot, chanName, gw);
    bool ok = s_mqtt.publish(topic, env, n);
    Serial.printf("[mqtt] uplink %s topic=%s len=%u\n",
                  ok ? "OK" : "FAIL", topic, (unsigned)n);
}
} // namespace

void mqttBridgePublish(const MeshPacket &pkt, const char *chanName) {
    if (pkt.rawLen == 0) return;   // no raw ciphertext to forward
    publishEnvelope(pkt.hdr, pkt.rawCipher, pkt.rawLen,
                    pkt.snr, (int32_t)pkt.rssi, chanName);
}

void mqttBridgePublishRaw(const MeshHdr &hdr, const uint8_t *cipher, size_t cipherLen,
                          const char *chanName) {
    // Self-originated frame: no RX metadata (snr/rssi = 0).
    publishEnvelope(hdr, cipher, cipherLen, 0.0f, 0, chanName);
}

bool mqttBridgePublishMapReport(const MapReportInfo &info, const char *chanName) {
    // Gated here as well as at the caller: this is the one publish that is not a
    // mirror of something the mesh already saw, so "map reporting is off" has to
    // mean nothing leaves, no matter who calls.
    if (!s_cfg || !s_cfg->mqttMapReport) return false;
    if (!s_mqtt.connected()) return false;

    char gw[16];
    gatewayId(gw, sizeof(gw));

    uint8_t env[400];
    const size_t n = encodeMapReportEnvelope(s_myNodeId, info,
                                             (chanName && chanName[0]) ? chanName : "",
                                             gw, env, sizeof(env));
    if (n == 0) {
        Serial.println("[mqtt] map report DROP: envelope too big");
        return false;
    }

    // Trailing slash and no per-channel or per-gateway segment: unlike /2/e/,
    // the map topic is a single well-known sink that consumers subscribe to
    // whole. The gateway id travels inside the envelope instead.
    char topic[96];
    snprintf(topic, sizeof(topic), "%s/2/map/", s_cfg->mqttRoot);
    const bool ok = s_mqtt.publish(topic, env, n);
    Serial.printf("[mqtt] map report %s topic=%s len=%u\n",
                  ok ? "OK" : "FAIL", topic, (unsigned)n);
    return ok;
}

// ── Global channel connection ─────────────────────────────────
// The internet-only Global chat (src/global_channel.h): a second, independent
// session on a fixed broker. It shares nothing with the configured one above
// except the loop pass, so a user's own broker keeps serving the mesh channels
// whatever it points at.
#if GLOBAL_CHANNEL_ENABLED
namespace {
WiFiClient        s_gPlain;
PubSubClient      s_gMqtt;
MqttInjectFn      s_gInject = nullptr;
bool              s_gConfigured = false;
uint32_t          s_gLastAttemptMs = 0;
uint32_t          s_gBackoffMs = kMinBackoffMs;
bool              s_gWasConnected = false;
bool              s_gConnectedEdge = false;
std::atomic<uint8_t> s_gDnsState{DNS_IDLE};
IPAddress         s_gDnsResult;
IPAddress         s_gBrokerIp;
bool              s_gBrokerIpValid = false;

void onGlobalMessage(char *topic, uint8_t *payload, unsigned int len) {
    if (!s_gInject || !gch::isGlobalTopic(topic)) return;
    MeshHdr hdr;
    uint8_t cipher[240];
    size_t  cipherLen = 0;
    bool    plaintext = false;
    char    chan[16];
    if (!decodeServiceEnvelope(payload, len, hdr, cipher, sizeof(cipher),
                               cipherLen, plaintext, chan, sizeof(chan))) {
        return;
    }
    s_gInject(hdr, cipher, cipherLen, plaintext, chan);
}

void globalDnsTask(void *) {
    IPAddress ip;
    const bool ok = WiFi.hostByName(gch::kHost, ip) == 1 && (uint32_t)ip != 0;
    s_gDnsResult = ip;
    s_gDnsState.store(ok ? DNS_OK : DNS_FAIL, std::memory_order_release);
    vTaskDelete(nullptr);
}

void globalBackOff(uint32_t now) {
    s_gBackoffMs = s_gBackoffMs * 2 < kMaxBackoffMs ? s_gBackoffMs * 2 : kMaxBackoffMs;
    s_gLastAttemptMs = now;
}

// As resolveBroker(), for the fixed Global host.
bool resolveGlobal(uint32_t now, IPAddress &ip) {
    if (s_gBrokerIpValid) { ip = s_gBrokerIp; return true; }
    const uint8_t st = s_gDnsState.load(std::memory_order_acquire);
    if (st == DNS_BUSY) return false;
    if (st == DNS_OK || st == DNS_FAIL) {
        s_gDnsState.store(DNS_IDLE, std::memory_order_relaxed);
        if (st == DNS_OK) {
            s_gBrokerIp = s_gDnsResult;
            s_gBrokerIpValid = true;
            ip = s_gBrokerIp;
            return true;
        }
        globalBackOff(now);
        debugLogMessages("[global] DNS failed for %s, backoff=%lums\n", gch::kHost,
                         (unsigned long)s_gBackoffMs);
        return false;
    }
    s_gDnsState.store(DNS_BUSY, std::memory_order_release);
    if (xTaskCreate(globalDnsTask, "global_dns", 3072, nullptr, 1, nullptr) != pdPASS) {
        s_gDnsState.store(DNS_IDLE, std::memory_order_relaxed);
        globalBackOff(now);
    }
    return false;
}

void globalSubscribe() {
    char topic[64];
    if (gch::buildSubscription(topic, sizeof(topic), gch::kChannelName)) s_gMqtt.subscribe(topic);
    if (gch::buildSubscription(topic, sizeof(topic), gch::kPkiChannel)) s_gMqtt.subscribe(topic);
}

bool globalAttemptConnect(uint32_t now) {
    if (!s_gConfigured) {
        s_gMqtt.setClient(s_gPlain);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
        s_gPlain.setConnectionTimeout(kTcpConnectTimeoutMs);
#else
        s_gPlain.setTimeout((kTcpConnectTimeoutMs + 999) / 1000);
#endif
        s_gMqtt.setSocketTimeout(kConnectTimeoutSecs);
        s_gMqtt.setBufferSize(kMqttBufferBytes);
        s_gMqtt.setCallback(onGlobalMessage);
        s_gConfigured = true;
    }
    IPAddress ip;
    if (!resolveGlobal(now, ip)) return false;
    s_gMqtt.setServer(ip, gch::kPort);

    // Our gateway id plus "-g": a broker drops the older of two sessions with
    // the same client id, and the configured bridge may be on this broker too.
    char clientId[20];
    snprintf(clientId, sizeof(clientId), "!%08lx-g", (unsigned long)s_myNodeId);
    if (s_gMqtt.connect(clientId, gch::kUser, gch::kPass)) {
        s_gBackoffMs = kMinBackoffMs;
        debugLogMessages("[global] connected %s:%u\n", gch::kHost, (unsigned)gch::kPort);
        globalSubscribe();
    } else {
        s_gBrokerIpValid = false;
        globalBackOff(now);
        debugLogMessages("[global] connect failed state=%d, backoff=%lums\n",
                         s_gMqtt.state(), (unsigned long)s_gBackoffMs);
    }
    s_gLastAttemptMs = now;
    return true;
}

bool globalLoop(uint32_t nowMs, bool mayBlock) {
    gch::Gate g{};
    g.compiled = true;
    g.wifiEnabled = s_cfg && s_cfg->wifiEnabled;
    g.globalEnabled = s_cfg && s_cfg->globalEnabled;
    g.haveNodeId = s_myNodeId != 0;
#if defined(DEVICE_CARDPUTER_ZERO)
    g.haveSsid = true;   // the OS owns the network (see configuredLoop())
#else
    g.haveSsid = s_cfg && s_cfg->wifiSsid[0];
#endif
    g.staUp = WiFi.status() == WL_CONNECTED;

    bool blocked = false;
    if (!gch::shouldRun(g)) {
        if (s_gMqtt.connected()) s_gMqtt.disconnect();
    } else if (s_gMqtt.connected()) {
        s_gMqtt.loop();
    } else if (mayBlock
               && (s_gLastAttemptMs == 0 || (nowMs - s_gLastAttemptMs) >= s_gBackoffMs)) {
        blocked = globalAttemptConnect(nowMs);
    }

    const bool up = s_gMqtt.connected();
    if (up && !s_gWasConnected) s_gConnectedEdge = true;
    s_gWasConnected = up;
    return blocked;
}
} // namespace

void mqttGlobalSetInject(MqttInjectFn fn) { s_gInject = fn; }

bool mqttGlobalConnected() { return s_gMqtt.connected(); }

bool mqttGlobalTakeConnectedEdge() {
    const bool e = s_gConnectedEdge;
    s_gConnectedEdge = false;
    return e;
}

void mqttGlobalConfigChanged() {
    if (s_gMqtt.connected()) s_gMqtt.disconnect();
    s_gWasConnected = false;
    s_gConnectedEdge = false;
    s_gBackoffMs = kMinBackoffMs;
    s_gLastAttemptMs = 0;
}

bool mqttGlobalPublish(const MeshHdr &hdr, const uint8_t *cipher, size_t cipherLen,
                       const char *chanName) {
    if (!s_gMqtt.connected() || !chanName || !chanName[0] || cipherLen == 0) return false;
    char gw[16];
    gatewayId(gw, sizeof(gw));
    uint8_t env[400];
    const size_t n = encodeServiceEnvelope(hdr, cipher, cipherLen, 0.0f, 0, /*rxTime=*/0,
                                           chanName, gw, env, sizeof(env));
    if (n == 0) return false;
    char topic[64];
    if (!gch::buildPublishTopic(topic, sizeof(topic), chanName, s_myNodeId)) return false;
    const bool ok = s_gMqtt.publish(topic, env, n);
    debugLogMessages("[global] publish %s topic=%s len=%u\n", ok ? "OK" : "FAIL", topic,
                     (unsigned)n);
    return ok;
}
#else
void mqttGlobalSetInject(MqttInjectFn) {}
bool mqttGlobalConnected() { return false; }
bool mqttGlobalTakeConnectedEdge() { return false; }
void mqttGlobalConfigChanged() {}
bool mqttGlobalPublish(const MeshHdr &, const uint8_t *, size_t, const char *) { return false; }
#endif
