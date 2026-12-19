// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The Global channel: an internet-only Camillia chat on a fixed MQTT broker.
// Constants and pure decisions only -- no Arduino headers -- so the rules can
// be host-tested (tests/test_global_channel.cpp). The connection lives in
// mqtt_bridge.cpp, RX in core/mesh_rx.cpp, TX in channel_mgr/dm_mgr.

#include <stddef.h>
#include <stdint.h>

namespace gch {

constexpr const char *kHost = "mqtt.sumat.org";
constexpr uint16_t    kPort = 1883;   // plain TCP
constexpr const char *kUser = "meshdev";
constexpr const char *kPass = "large4cats";
constexpr const char *kRoot = "msh/US/Camillia";
// The wire channel id in the topic and ServiceEnvelope, and the tab's name.
constexpr const char *kChannelName = "Global";
// DMs to and from Global-only nodes: <root>/2/e/PKI/!<node>.
constexpr const char *kPkiChannel = "PKI";
constexpr const char *kOfflineHint = "Offline: Global needs internet";

// Camillia-only AES-256 key, generated once from a CSPRNG. It is in open
// source, so it keeps out casual stock-Meshtastic traffic, not a determined
// reader.
inline constexpr uint8_t kPsk[32] = {
    0x14, 0xc0, 0xe9, 0xde, 0xd5, 0xaf, 0x9e, 0x13, 0xb6, 0xbc, 0xda, 0xd1, 0x48, 0x8c, 0x8d, 0xe2,
    0xa1, 0x76, 0x22, 0x3b, 0xa1, 0x25, 0x76, 0x30, 0xa2, 0x2e, 0xee, 0x7e, 0x1c, 0x30, 0xfc, 0x15,
};

// A node heard on LoRa this recently stays a LoRa node even when its packets
// also arrive on Global: a node heard on both is DMed over the radio.
constexpr uint32_t kRadioGraceMs = 30UL * 60UL * 1000UL;

// "<root>/2/e/<chan>/!<node>". False (and out emptied) if it does not fit.
bool buildPublishTopic(char *out, size_t cap, const char *chan, uint32_t nodeId);
// "<root>/2/e/<chan>/#".
bool buildSubscription(char *out, size_t cap, const char *chan);
// Under <root>/2/e/Global/ or <root>/2/e/PKI/: the configured broker drops
// these, so Global traffic can never be routed to a mesh slot by name.
bool isGlobalTopic(const char *topic);

enum class Envelope : uint8_t { Drop, Channel, PkiToUs };
// What to do with a ServiceEnvelope that arrived on the Global connection.
// Our own echoes, plaintext, and PKI packets for someone else are dropped.
Envelope classifyEnvelope(const char *channelId, uint32_t to, uint32_t myNode,
                          uint32_t from, bool encrypted);

struct Gate {
    bool compiled;        // GLOBAL_CHANNEL_ENABLED
    bool wifiEnabled;
    bool globalEnabled;
    bool haveNodeId;
    bool haveSsid;        // or a host-managed network (CardputerZero)
    bool staUp;           // WL_CONNECTED
};
// Whether the Global connection should be up. Independent of mqttEnabled:
// the configured broker and Global are separate switches.
bool shouldRun(const Gate &g);

enum class DmRoute : uint8_t { Lora, Global, GlobalOffline };
// lastHeardViaGlobal set (and not licensed, where PKI is off) means Global.
DmRoute dmRoute(bool lastHeardViaGlobal, bool licensed, bool globalUp);

// Whether a packet arriving on Global marks its sender "heard via Global".
// lastRadioHeardMs 0 means never heard on the radio.
bool markViaGlobal(uint32_t nowMs, uint32_t lastRadioHeardMs);

// Nodeinfo on Global: on each connect, then every intervalS (0 = off after
// the connect one).
bool nodeInfoDue(bool connectedEdge, uint32_t nowMs, uint32_t lastSentMs,
                 uint32_t intervalS, bool everSent);

// Channel-tab stepping, wrapping both ways through the cycle Global, 0, 1, ..,
// meshCount-1 (Global only when shown) -- the channel list's order, read
// cyclically. `candidate` is the current tab plus or minus one;
// anything outside the mesh range is resolved to Global or a wrap.
int wrapChatTab(int candidate, int meshCount, int globalSlot, bool globalShown);

// The channel shown at list row `row`: Global first when shown, then the mesh
// slots in order. Display order only; slot numbers are unchanged.
int chatTabAtRow(int row, int meshCount, int globalSlot, bool globalShown);

// Whether our position goes out on Global this announce: Settings' Share
// Location master switch, Global turned on, Global's own Location flag (its
// Channel Actions toggle), and the Global connection up -- Global never falls
// back to LoRa.
bool sharesLocation(bool masterShare, bool globalEnabled, bool globalShare, bool connected);

// Precision for a position sent on Global. Its key ships in the source, so
// anyone can read it: capped like a channel on a public key.
uint8_t positionPrecision(uint8_t bits, uint8_t publicMax);

// Chat history kept on storage: the mesh slots and Global (DM and Live are
// not). A negative globalSlot (gate off) leaves only the mesh slots.
bool persistsHistory(int chanIdx, int meshCount, int globalSlot);

// Join messages: "<Long Name> has joined the chat." in this device's Global
// chat when a node new to the node DB is first heard on Global. Local only --
// a line in the chat, never a packet of any kind.
enum class JoinKind : uint8_t { NodeInfo, Text, Other };
enum class JoinStep : uint8_t {
    Ignore,         // nothing to say
    Wait,           // new but unnamed: remember it, wait for its nodeinfo
    AnnounceName,   // announce with its long name
    AnnounceId,     // announce with its !hex id (a text before any name)
};
// enabled: the Join messages toggle. wasKnown: in the node DB before this
// packet. pending: waiting on this node's name. hasLongName: the node DB has
// a long name for it now (after this packet).
JoinStep joinStep(bool enabled, bool isSelf, bool wasKnown, bool pending,
                  JoinKind kind, bool hasLongName);

// The nodes waiting on a name (JoinStep::Wait). RAM only; when full the
// oldest is dropped, and it simply never gets a join line.
class JoinPending {
public:
    static constexpr size_t kCap = 8;
    bool contains(uint32_t nodeId) const;
    void add(uint32_t nodeId);
    void remove(uint32_t nodeId);
private:
    uint32_t _ids[kCap] = {};
    size_t   _next = 0;
};

// "<longName> has joined the chat.", or "!<hex id> ..." with no name. False
// (and out emptied) if it does not fit.
bool formatJoinLine(char *out, size_t cap, const char *longName, uint32_t nodeId);

}  // namespace gch
