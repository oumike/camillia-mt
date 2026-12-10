// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's remote admin, on the core thread (core_thread.h): the LVGL
// UI's session, its transport and its probe of the favorites
// (src/ui/27_rx_relay.inc), for the Remote Admin window and the web config's
// terminal, which share the one session as they do on the device.
#include <Arduino.h>

#include <string.h>
#include <time.h>

#include <string>
#include <utility>

#include "admin_client.h"
#include "admin_peers.h"
#include "admin_proto.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "i18n.h"
#include "licensed_mode.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "mqtt_bridge.h"
#include "node_db.h"
#include "web_config.h"

namespace {

using AdminClient::Session;
using AdminClient::Transport;
using corehost::AdminLine;
using corehost::AdminUpdate;

// One, which the window and the web config's terminal share: a browser goes on
// with what the window has open rather than racing it for the node's session
// key.
Session s_session;

// adminSendPacket(). PKI only, on both transports: a node takes an admin
// message that is PKI-encrypted with a key in its security.admin_key. Every
// send comes here, and PKI is off while licensed.
uint32_t sendPacket(uint32_t nodeId, Transport via, const uint8_t *payload, size_t len, void *) {
    if (lic::active()) {
        Serial.printf("[admin] !%08lx refused - licensed mode (no PKI)\n", (unsigned long)nodeId);
        return 0;
    }
    NodeEntry *node = Nodes.find(nodeId);
    if (!node || !node->hasPubKey) {
        Serial.printf("[admin] !%08lx has no public key - cannot send\n", (unsigned long)nodeId);
        return 0;
    }

    // A read asks for a reply; a write is answered by a routing ACK alone.
    const bool wantResponse = AdminProto::isReadRequest(payload, len);
    uint8_t proto[256];
    const size_t protoLen = encodeAdminData(payload, len, s_myNodeId, nodeId, wantResponse, proto, sizeof(proto));
    if (!protoLen) return 0;

    const uint32_t packetId = nextMeshPacketId();
    MeshHdr hdr = {};
    hdr.to = nodeId;
    hdr.from = s_myNodeId;
    hdr.id = packetId;
    hdr.channel = 0;   // PKI: 0 is no channel key's hash
    hdr.flags = meshOriginHopFlagsForChannel(node->chanIdx, 1 << 3);   // want_ack
    hdr.relay_node = (uint8_t)(s_myNodeId & 0xFF);

    uint8_t cipher[288];
    if (!encryptPki(packetId, s_myNodeId, node->pubKey, proto, protoLen, cipher)) {
        Serial.println("[admin] PKI encrypt failed");
        return 0;
    }
    const size_t payloadLen = protoLen + 12;   // the ciphertext, its tag (8) and the extra nonce (4)

    if (via == AdminClient::TRANSPORT_MQTT) {
        // On the PKI pseudo-channel: <root>/2/e/PKI/<gateway>.
        if (!mqttBridgeConnected()) return 0;
        mqttBridgePublishRaw(hdr, cipher, payloadLen, "PKI");
        Serial.printf("[admin] sent id %08lx to !%08lx via mqtt\n", (unsigned long)packetId,
                      (unsigned long)nodeId);
        return packetId;
    }

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, payloadLen);
    if (!Radio.transmit(frame, sizeof(MeshHdr) + payloadLen)) {
        Serial.println("[admin] radio TX failed");
        return 0;
    }
    Serial.printf("[admin] sent id %08lx to !%08lx via rf\n", (unsigned long)packetId, (unsigned long)nodeId);
    return packetId;
}

// Heard on the radio in the last ten minutes, for the Auto transport: whether
// RF is likely, not certain.
bool rfRecent(uint32_t nodeId, void *) {
    const NodeEntry *n = Nodes.find(nodeId);
    if (!n || !n->lastHeardMs || n->lastHeardViaMqtt) return false;
    return (uint32_t)(millis() - n->lastHeardMs) < 600000UL;
}

bool mqttUp(void *) {
    return mqttBridgeConnected();
}

// 0 while the clock is not set: no time to give a node.
uint32_t epochNow(void *) {
    const time_t now = time(nullptr);
    return now >= 1700000000 ? (uint32_t)now : 0;
}

bool peerAt(int index, uint32_t &nodeId, const char *&state, void *) {
    const AdminPeer *p = AdminPeerList.at(index);
    if (!p) return false;
    nodeId = p->nodeId;
    state = AdminPeers::stateName(p->state);
    return true;
}

AdminClient::Hooks hooks() {
    AdminClient::Hooks h{};
    h.send = sendPacket;
    h.rfRecent = rfRecent;
    h.mqttUp = mqttUp;
    h.epochNow = epochNow;
    h.peerAt = peerAt;
    h.ctx = nullptr;
    return h;
}

// adminOpenSession(), for the window as for the web config: one open on the
// node goes on as it was, as webCfgAdminOpen() leaves it (the LVGL terminal
// opens it again, its lines lost).
bool openSession(uint32_t nodeId) {
    if (s_session.isOpen() && s_session.nodeId() == nodeId) return true;
    // While licensed it opens to say why, at once: every send is refused.
    const bool licensed = lic::active();
    if (!licensed && !AdminPeerList.mayOpenTerminal(nodeId)) {
        Serial.printf("[admin] refusing !%08lx - not a listed peer\n", (unsigned long)nodeId);
        return false;
    }
    // One ended by an exit or a refusal still holds its lines, which
    // Session::open() frees only for one open.
    s_session.close();
    if (!s_session.open(nodeId, hooks())) return false;
    if (licensed)
        s_session.notify(AdminClient::LINE_ERR, TR("Remote admin unavailable in licensed mode (no PKI)"));
    return true;
}

// The probe: once a run, each favorite with a key asked, in turn, whether it
// takes administration from this node, so the terminal is offered on those
// that do. Favorites alone, a list the user made: asking every node heard
// would put an admin packet in front of strangers. One ask at a time, apart
// from the session, which it stands aside for while a command is out.
constexpr uint32_t kProbeStartDelayMs = 45000;   // the radio and the node list settled
constexpr uint32_t kProbeGapMs = 8000;           // from one ask to the next
constexpr uint32_t kProbeTimeoutMs = 30000;      // the session's
constexpr uint32_t kRescanCooldownMs = 30000;    // between two the web config starts

struct Probe {
    bool     done = false;     // for this run
    bool     started = false;
    int      rank = 0;         // how far down the node list it has come
    uint32_t nextAtMs = 0;
    uint32_t pendingId = 0;    // the ask out; 0: none
    uint32_t pendingNode = 0;
    uint32_t sentAtMs = 0;
    uint8_t  probed = 0;
    uint8_t  confirmed = 0;
};
Probe s_probe;
uint32_t s_rescanAtMs = 0;
bool     s_rescanUsed = false;

// What the probe learnt of the node a session is open on, in its lines: its
// answer, matched by packet ID, never reaches the session.
void probeTellSession(uint32_t nodeId, bool authorised) {
    if (!s_session.isOpen() || s_session.nodeId() != nodeId) return;
    if (authorised) s_session.notify(AdminClient::LINE_INFO, "re-verified: this node still accepts us");
    else s_session.notify(AdminClient::LINE_ERR, "this node no longer accepts administration from us");
}

// adminProbeOnReply(): true when it answers the probe.
bool probeReply(uint32_t fromNode, uint32_t requestId, const uint8_t *payload, size_t len, Transport via) {
    if (!s_probe.pendingId || s_probe.pendingId != requestId || fromNode != s_probe.pendingNode) return false;
    AdminProto::Response r;
    // A session passkey is the proof: a node that refuses us sends none.
    const bool authorised = AdminProto::decodeResponse(payload, len, r) && r.hasPasskey;
    if (authorised) {
        AdminPeerList.add(s_probe.pendingNode);
        AdminPeerList.confirm(s_probe.pendingNode, via == AdminClient::TRANSPORT_MQTT ? ADMIN_VIA_MQTT : ADMIN_VIA_RF,
                              epochNow(nullptr));
        s_probe.confirmed++;
    }
    probeTellSession(s_probe.pendingNode, authorised);
    s_probe.pendingId = 0;
    s_probe.pendingNode = 0;
    return true;
}

// adminProbeOnRouting(): only 33 and 37 say anything of authorization; an
// ACK, no route or the duty cycle leave the peer as it was.
bool probeRouting(uint32_t requestId, uint32_t errorReason) {
    if (!s_probe.pendingId || s_probe.pendingId != requestId) return false;
    if (AdminClient::errorMeansUnauthorized(errorReason)) {
        AdminPeerList.add(s_probe.pendingNode);
        AdminPeerList.deny(s_probe.pendingNode);
        probeTellSession(s_probe.pendingNode, false);
    }
    s_probe.pendingId = 0;
    s_probe.pendingNode = 0;
    return true;
}

// GET_DEVICE_METADATA, by RF when the node was heard on it lately, else MQTT:
// the packet ID, or 0 when it did not go.
uint32_t ask(uint32_t nodeId) {
    uint8_t msg[64];
    const size_t len =
        AdminProto::encodeGetRequest(msg, sizeof(msg), AdminProto::GET_DEVICE_METADATA_REQUEST, 1);
    return sendPacket(nodeId, rfRecent(nodeId, nullptr) ? AdminClient::TRANSPORT_RF : AdminClient::TRANSPORT_MQTT,
                      msg, len, nullptr);
}

bool askable(const NodeEntry *n) {
    return n && n->favorite && n->hasPubKey && n->nodeId;
}

// serviceAdminBootProbe(), but an ask out times out before anything else is
// looked at: a Verify asks with the sweep over or no radio, and the LVGL one,
// left waiting there, refuses every Verify after it until a restart.
void serviceProbe(uint32_t nowMs) {
    if (s_probe.pendingId) {
        if ((uint32_t)(nowMs - s_probe.sentAtMs) < kProbeTimeoutMs) return;
        // Silence is no refusal: out of range, asleep or the broker down.
        Serial.printf("[admin-probe] !%08lx did not answer\n", (unsigned long)s_probe.pendingNode);
        s_probe.pendingId = 0;
        s_probe.pendingNode = 0;
        s_probe.nextAtMs = nowMs + kProbeGapMs;
        return;
    }
    if (s_probe.done || !Radio.isReady()) return;
    if (lic::active()) {
        s_probe.done = true;
        Serial.println("[admin-probe] skipped - licensed mode (no PKI)");
        return;
    }
    // Not while a command of the user's is out: the airtime is its. Only while
    // the session is open, which the LVGL probe does not ask: an exit with a
    // command out leaves the session busy until it opens again.
    if (s_session.isOpen() && s_session.busy()) return;
    if (!s_probe.started) {
        s_probe.started = true;
        s_probe.nextAtMs = nowMs + kProbeStartDelayMs;
        return;
    }
    if ((int32_t)(nowMs - s_probe.nextAtMs) < 0) return;

    // A favorite with no key cannot take PKI: its answer is known.
    while (s_probe.rank < Nodes.count()) {
        const NodeEntry *n = Nodes.getByRank(s_probe.rank);
        s_probe.rank++;
        if (!askable(n)) continue;
        const uint32_t id = ask(n->nodeId);
        if (!id) {
            // No way there now: on to the next.
            s_probe.nextAtMs = nowMs + kProbeGapMs;
            return;
        }
        s_probe.pendingId = id;
        s_probe.pendingNode = n->nodeId;
        s_probe.sentAtMs = nowMs;
        s_probe.probed++;
        Serial.printf("[admin-probe] asking !%08lx\n", (unsigned long)n->nodeId);
        return;
    }
    s_probe.done = true;
    Serial.printf("[admin-probe] sweep done: %u favourite%s asked, %u confirmed\n", (unsigned)s_probe.probed,
                  s_probe.probed == 1 ? "" : "s", (unsigned)s_probe.confirmed);
}

// What the window was last told, to tell it again on a change. The node's
// name is looked at about once a second.
struct Told {
    uint32_t  nodeId = 0;
    bool      open = false;
    bool      busy = false;
    bool      confirm = false;
    Transport transport = AdminClient::TRANSPORT_AUTO;
    uint32_t  revision = 0;
    bool operator==(const Told &o) const {
        return nodeId == o.nodeId && open == o.open && busy == o.busy && confirm == o.confirm &&
               transport == o.transport && revision == o.revision;
    }
};
constexpr uint32_t kNameCheckMs = 1000;

bool               s_watched = false;   // openAdmin() has been answered
Told               s_told;
corehost::NodeName s_toldName;
uint32_t           s_nameAtMs = 0;

// An ended session's command out and destructive command armed mean nothing.
Told sessionState() {
    Told t;
    t.nodeId = s_session.nodeId();
    t.open = s_session.isOpen();
    t.busy = t.open && s_session.busy();
    t.confirm = t.open && s_session.awaitingConfirm();
    t.transport = s_session.transport();
    t.revision = s_session.revision();
    return t;
}

AdminLine::Kind lineKind(uint8_t kind) {
    switch (kind) {
    case AdminClient::LINE_ECHO: return AdminLine::Kind::Echo;
    case AdminClient::LINE_INFO: return AdminLine::Kind::Info;
    case AdminClient::LINE_OK: return AdminLine::Kind::Ok;
    case AdminClient::LINE_ERR: return AdminLine::Kind::Error;
    default: return AdminLine::Kind::Plain;
    }
}

void tell(bool opened, bool exited) {
    s_told = sessionState();
    s_toldName = corehost::nodeName(s_told.nodeId);
    s_nameAtMs = millis();
    AdminUpdate u;
    u.node = s_toldName;
    u.open = s_told.open;
    u.busy = s_told.busy;
    u.confirm = s_told.confirm;
    u.transport = s_told.transport == AdminClient::TRANSPORT_RF     ? AdminUpdate::Transport::Rf
                  : s_told.transport == AdminClient::TRANSPORT_MQTT ? AdminUpdate::Transport::Mqtt
                                                                    : AdminUpdate::Transport::Auto;
    for (int i = 0; i < s_session.lineCount(); i++) {
        const AdminClient::Line *l = s_session.line(i);
        if (!l) continue;
        AdminLine line;
        line.kind = lineKind(l->kind);
        line.text.assign(l->text, strnlen(l->text, sizeof(l->text)));
        u.lines.push_back(std::move(line));
    }
    u.opened = opened;
    u.exited = exited;
    if (opened)
        for (int i = 0; i < Session::helpLineCount(); i++) u.help.emplace_back(Session::helpLine(i));
    corehost::push(std::move(u));
}

}  // namespace

void adminstore::open(uint32_t nodeId) {
    if (!openSession(nodeId)) {
        corehost::Notice notice;
        notice.text = "Remote Admin could not open on that node: it is not on the admin peer list, or it has "
                      "refused this node.";
        notice.warning = true;
        corehost::push(std::move(notice));
        return;
    }
    s_watched = true;
    tell(true, false);
}

void adminstore::send(const std::string &line) {
    const bool wasOpen = s_session.isOpen();
    if (wasOpen) s_session.submit(line.c_str(), millis());
    // Only an exit ends it here.
    tell(false, wasOpen && !s_session.isOpen());
}

void adminstore::routing(const core::RoutingResult &r) {
    // The probe's first: a NAK for one of its asks must not end a session open
    // on another node.
    if (probeRouting(r.requestId, r.errorReason)) return;
    // A write is answered by this alone.
    if (!s_session.isOpen() || s_session.nodeId() != r.from) return;
    const uint32_t peer = s_session.nodeId();
    s_session.onRouting(r.requestId, r.errorReason,
                        r.viaMqtt ? AdminClient::TRANSPORT_MQTT : AdminClient::TRANSPORT_RF, millis());
    // The session ends itself on 33 and 37; the peer list is not its own.
    if (AdminClient::errorMeansUnauthorized(r.errorReason)) AdminPeerList.deny(peer);
}

void adminstore::reply(const MeshPacket &pkt) {
    // via_mqtt is the header's flags bit 4.
    const Transport via = (pkt.hdr.flags & 0x10) ? AdminClient::TRANSPORT_MQTT : AdminClient::TRANSPORT_RF;
    if (probeReply(pkt.hdr.from, pkt.requestId, pkt.payload, pkt.payloadLen, via)) return;
    if (s_session.isOpen() && s_session.nodeId() == pkt.hdr.from)
        s_session.onAdminReply(pkt.requestId, pkt.payload, pkt.payloadLen, via, millis());
}

void adminstore::service(uint32_t nowMs) {
    // A command's timeout runs with the window shut.
    s_session.service(nowMs);
    serviceProbe(nowMs);
    if (!s_watched) return;
    bool changed = !(sessionState() == s_told);
    if (!changed && s_session.isOpen() && nowMs - s_nameAtMs >= kNameCheckMs) {
        s_nameAtMs = nowMs;
        changed = !(corehost::nodeName(s_session.nodeId()) == s_toldName);
    }
    if (changed) tell(false, false);
}

// The web config's terminal (web_config.h), on this thread: the session the
// window has.
bool webCfgAdminSessionOpen() {
    return s_session.isOpen();
}

uint32_t webCfgAdminNodeId() {
    return s_session.nodeId();
}

uint32_t webCfgAdminRevision() {
    return s_session.revision();
}

bool webCfgAdminBusy() {
    return s_session.busy();
}

bool webCfgAdminAwaitingConfirm() {
    return s_session.awaitingConfirm();
}

int webCfgAdminLineCount() {
    return s_session.lineCount();
}

const char *webCfgAdminLine(int i, uint8_t &kind) {
    const AdminClient::Line *l = s_session.line(i);
    if (!l) {
        kind = 0;
        return nullptr;
    }
    kind = l->kind;
    return l->text;
}

bool webCfgAdminOpen(uint32_t nodeId) {
    return openSession(nodeId);
}

void webCfgAdminSubmit(const char *line) {
    if (line && s_session.isOpen()) s_session.submit(line, millis());
}

// Through the probe, not the session, which opens only on a peer not yet
// refusing us: the probe is what decides that.
bool webCfgAdminVerify(uint32_t nodeId) {
    if (s_probe.pendingId) return false;   // one ask out at a time
    const NodeEntry *n = Nodes.find(nodeId);
    if (!n || !n->hasPubKey) return false;
    const uint32_t id = ask(nodeId);
    if (!id) return false;
    s_probe.pendingId = id;
    s_probe.pendingNode = nodeId;
    s_probe.sentAtMs = millis();
    Serial.printf("[admin-probe] verify asked !%08lx\n", (unsigned long)nodeId);
    return true;
}

// The probe from the top, at once: the radio and the node list have long
// settled. 30 seconds apart at least, from the last one started, so a button
// held down cannot keep the radio sending. An ask out is waited for.
int webCfgAdminRescanFavorites(uint32_t &waitSecs) {
    waitSecs = 0;
    const uint32_t nowMs = millis();
    if (s_rescanUsed) {
        const uint32_t since = nowMs - s_rescanAtMs;
        if (since < kRescanCooldownMs) {
            waitSecs = (kRescanCooldownMs - since + 999) / 1000;
            return ADMIN_RESCAN_COOLING;
        }
    }
    int candidates = 0;
    for (int i = 0; i < Nodes.count(); i++)
        if (askable(Nodes.getByRank(i))) candidates++;
    if (candidates == 0) return ADMIN_RESCAN_NOTHING;

    s_rescanUsed = true;
    s_rescanAtMs = nowMs;
    s_probe.done = false;
    s_probe.started = true;
    s_probe.rank = 0;
    s_probe.nextAtMs = nowMs;
    s_probe.probed = 0;
    s_probe.confirmed = 0;
    Serial.printf("[admin-probe] rescan requested: %d favourite%s to ask\n", candidates,
                  candidates == 1 ? "" : "s");
    return candidates;
}
