// SPDX-License-Identifier: GPL-3.0-or-later
// The receive path and the chat server client (mesh_rx.h). Moved out of the
// LVGL build for issue #180: what the LVGL UI does with a packet now happens in
// its core::Listener (LvglMeshListener, src/ui/27_rx_relay.inc).
#include "mesh_rx.h"
#include <Arduino.h>
#include <Preferences.h>
#include <esp_random.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "ack_proof.h"
#include "beacon_offers.h"
#include "channel_mgr.h"
#include "config.h"
#include "config_io.h"
#include "core_events.h"
#include "core_internal.h"
#include "core_state.h"
#include "cs_client.h"
#include "cs_proto.h"
#include "debug_flags.h"
#include "dm_mgr.h"
#include "i18n.h"
#include "identity.h"
#include "ignore_list.h"
#include "licensed_mode.h"
#include "live_feed.h"
#include "live_util.h"
#include "mesh_radio.h"
#include "mqtt_bridge.h"
#include "global_channel.h"
#include "node_db.h"
#include "relay_policy.h"
#include "routing_nak.h"
#include "sig_policy.h"
#include "utf8_utils.h"
#include "xeddsa_sig.h"

static constexpr int kRxDedupSize = 32;
struct SeenPkt {
    uint32_t from;
    uint32_t id;
};
static SeenPkt s_seenPkts[kRxDedupSize] = {};
static int s_seenHead = 0;

// Count of packets we have relayed onto the mesh this boot (managed flood).
uint32_t s_rebroadcastCount = 0;
uint32_t s_relayStoodDownCount = 0;   // queued relays cancelled by someone else's copy
// Licensed mode, since boot: packets dropped for an unlicensed peer
// (lic::allowPacket), and NodeInfo not stored for an is_licensed mismatch.
uint32_t s_licDropUnlicensed = 0;
uint32_t s_licNodeInfoMismatch = 0;
// True while processMeshPacket() is handling a packet our own radio received,
// as against one injected from the MQTT downlink: only an on-air copy tells a
// queued relay that someone nearby has already carried the packet.
static bool s_rxFromRadio = false;
// True while processMeshPacket() is handling a packet from the Global
// connection (globalDownlinkInject()). Such a packet never touches the radio
// or the configured broker: no relay, no uplink, and every reply it calls for
// goes back over Global.
static bool s_rxFromGlobal = false;

#if GLOBAL_CHANNEL_ENABLED
static gch::JoinPending s_globalJoinPending;

// BEGIN globalJoinNote -- LOCAL ONLY. A join message is a line in this
// device's Global chat (and so its saved history and web chat view) and
// nothing else: it must never call a send/publish/radio function.
// tests/test_global_join_local.py checks this body.
static void globalJoinNote(uint32_t from, bool wasKnown, gch::JoinKind kind) {
    const NodeEntry *ne = Nodes.find(from);
    const bool named = ne && ne->hasName && ne->longName[0];
    const bool pending = s_globalJoinPending.contains(from);
    const gch::JoinStep step = gch::joinStep(s_cfg.globalJoinMsgs, from == s_myNodeId,
                                             wasKnown, pending, kind, named);
    if (step == gch::JoinStep::Ignore) return;
    if (step == gch::JoinStep::Wait) {
        s_globalJoinPending.add(from);
        return;
    }
    s_globalJoinPending.remove(from);
    char line[80];
    if (!gch::formatJoinLine(line, sizeof(line),
                             step == gch::JoinStep::AnnounceName ? ne->longName : nullptr, from)) {
        return;
    }
    // A system line (sender 0, no packet id): not unread, no notification.
    Channel &ch = Channels.get(CHAN_GLOBAL);
    const bool wasUnread = ch.unread;
    Channels.addMessage(CHAN_GLOBAL, "", line, 0x8410 /* grey */);
    ch.unread = wasUnread;
}
// END globalJoinNote
#endif

static bool isDuplicate(uint32_t from, uint32_t id) {
    for (int i = 0; i < kRxDedupSize; i++) {
        if (s_seenPkts[i].from == from && s_seenPkts[i].id == id) return true;
    }
    s_seenPkts[s_seenHead] = {from, id};
    s_seenHead = (s_seenHead + 1) % kRxDedupSize;
    return false;
}

// Per-requester throttle on answering a NodeInfo want_response. Meshtastic
// suppresses for 12 h (NodeInfoModule.cpp:15-21); 1 h is a deliberate local
// divergence — our node table is far smaller and evicts sooner, so a peer that
// aged out and came back should not be invisible to us for half a day.
static constexpr uint32_t kNodeInfoReplyThrottleMs = 3600000UL;

// Asking an unnamed node for its NodeInfo (maybeRequestUnknownNodeInfo()), as
// Meshtastic does on hearing a node it has no user for (MeshService.cpp, "Heard
// new node"). Unlike upstream it is bounded three ways, because every request is
// a unicast flood and a busy mesh has many unnamed senders: per node, across all
// nodes, and by distance and channel load.
static constexpr uint32_t kAutoNodeInfoPerNodeMs = 1800000UL;   // 30 min
static constexpr uint32_t kAutoNodeInfoGapMs     = 30000UL;     // any node
static constexpr uint8_t  kAutoNodeInfoMaxHops   = 3;
static constexpr float    kAutoNodeInfoMaxChUtil = 25.0f;       // Meshtastic's polite threshold

// How a message reached us, for Message Info (MsgRxInfo, mesh_rx.h).
static constexpr int kMsgRxInfoCount = 64;
static MsgRxInfo s_msgRxInfo[kMsgRxInfoCount] = {};
static int s_msgRxInfoNext = 0;

static void noteMsgRxInfo(const MeshPacket &pkt) {
    MsgRxInfo &r = s_msgRxInfo[s_msgRxInfoNext];
    r.from = pkt.hdr.from;
    r.id = pkt.hdr.id;
    r.snr = pkt.snr;
    r.rssi = pkt.rssi;
    r.flags = pkt.hdr.flags;
    r.relayNode = pkt.hdr.relay_node;
    s_msgRxInfoNext = (s_msgRxInfoNext + 1) % kMsgRxInfoCount;
}

const MsgRxInfo *findMsgRxInfo(uint32_t from, uint32_t packetId) {
    if (packetId == 0) return nullptr;
    for (int i = 0; i < kMsgRxInfoCount; i++) {
        const MsgRxInfo &r = s_msgRxInfo[i];
        if (r.id == packetId && r.from == from) return &r;
    }
    return nullptr;
}

static const char *liveDestTag(uint32_t toNode) {
    if (toNode == 0xFFFFFFFF) return "B";
    if (s_myNodeId != 0 && toNode == s_myNodeId) return "M";
    return "U";
}

// Send our NodeInfo with want_response to a node we have heard but have no name
// for, so it stops showing as !xxxxxxxx. Only for a packet our own keys opened
// over RF from a node within kAutoNodeInfoMaxHops: an MQTT sighting may be a
// continent away, and a sender with no hop_start gives no bound on the flood.
static void maybeRequestUnknownNodeInfo(const MeshPacket &pkt) {
    static uint32_t sLastAutoReqMs = 0;
    // A base station hears far more nodes than a handheld, and asking each of
    // them is airtime spent on a node list nobody may look at. Upstream's
    // preferred rebroadcasters do not ask either.
    if (relay::isRouterRole(s_cfg.deviceRole)) return;
    if (!pkt.decrypted || (pkt.hdr.flags & 0x10)) return;
    // A NodeInfo carries the name itself; an S&F replay is not its author on air.
    if (pkt.portnum == NODEINFO_APP || pkt.portnum == STORE_FORWARD_APP) return;
    const uint32_t from = pkt.hdr.from;
    if (from == 0 || from == 0xFFFFFFFF || from == s_myNodeId || s_myNodeId == 0) return;

    NodeEntry *e = Nodes.find(from);
    // A name restored after an eviction still lacks the key and the rest of the
    // NodeInfo, so it is asked for like an unnamed node.
    if (!e || (e->hasName && !e->nameFromCache)) return;
    if (!e->hasHops || e->hops > kAutoNodeInfoMaxHops) return;

    const uint32_t now = millis();
    if (e->lastSentInfoMs != 0 && (uint32_t)(now - e->lastSentInfoMs) < kAutoNodeInfoPerNodeMs) return;
    if (sLastAutoReqMs != 0 && (uint32_t)(now - sLastAutoReqMs) < kAutoNodeInfoGapMs) return;
    if (!Radio.isReady() || announceHeldForOnboarding() || discoveryRadioParked()) return;
    if (Radio.channelUtilPercent() >= kAutoNodeInfoMaxChUtil) return;

    // Stamped before sending, success or not: a failing send must not be
    // retried on every packet the node sends.
    sLastAutoReqMs = now;
    e->lastSentInfoMs = now;
    const bool ok = Channels.sendNodeInfo(s_myNodeId, s_cfg.nodeLong, s_cfg.nodeShort,
                                          from, /*wantResponse=*/true, s_cfg.okToMqtt);
    debugLogMessages("[nodedb] !%08X unnamed (%u hops) - NodeInfo request %s\n",
                     (unsigned)from, (unsigned)e->hops, ok ? "sent" : "FAILED");
}

static void appendLiveRxSummary(const MeshPacket &pkt, int chanIdx, const char *portTag) {
    char timePrefix[12];
    char who[20];
    char line[96];

    liveBuildPrefix(timePrefix, sizeof(timePrefix));
    liveNodeLabel(pkt.hdr.from, who, sizeof(who), false);
    // Keep the compact, decodable form on every build so formatLiveLineText
    // can render the verbose live row (Cardputer previously emitted a shorter
    // unrecognised form that fell through to the raw fallback).
    snprintf(line, sizeof(line), "R %s>%s %s c%d",
             who,
             liveDestTag(pkt.hdr.to),
             (portTag && portTag[0]) ? portTag : "D",
             chanIdx);
    liveFeedAddPrefixed(timePrefix, line, kLiveGrey, 0, false,
                        (pkt.hdr.flags & 0x10) != 0);
}

static void appendLiveRxEncrypted(const MeshPacket &pkt) {
    char timePrefix[12];
    char who[20];
    char line[96];

    liveBuildPrefix(timePrefix, sizeof(timePrefix));
    liveNodeLabel(pkt.hdr.from, who, sizeof(who), false);
    snprintf(line, sizeof(line), "R %s ENC h%02X", who, pkt.hdr.channel);
    liveFeedAddPrefixed(timePrefix, line, kLiveGrey, 0, false,
                        (pkt.hdr.flags & 0x10) != 0);
}

// True for a packet that came in on an AES-CCM channel, whose tag already
// authenticates it: 2.8.2 neither signs on one nor asks for a signature there.
static bool packetOnAeadChannel(const MeshPacket &pkt) {
    return pkt.chanIdx >= 0 && pkt.chanIdx < MESH_CHANNELS
        && channelUsesAead(CHANNEL_KEYS[pkt.chanIdx]);
}

// Apply the packet signature policy (s_cfg.packetSigPolicy, src/sig_policy.h)
// to a decrypted packet: check its Data.xeddsa_signature against the sender's
// stored public key, then decide whether to accept it the way a 2.8.2 node on
// the same policy would. Called once per packet from processMeshPacket(), after
// any PKI decrypt and before anything else touches it — node list, relay, MQTT
// uplink — so RF, MQTT and PKI traffic are all judged the same way, and a
// dropped packet goes no further, as upstream drops it in its routing gate.
//
// A packet we could not decrypt has no Data to check and is not judged here;
// it is relayed opaquely, as upstream does.
static SigPolicyResult checkPacketSignature(const MeshPacket &pkt) {
    if (!pkt.decrypted) return {true, false, false};
    // Accepted under every policy with any signature ignored, as 2.8.2 does:
    // every hop rewrites the route, so a signature from the origin cannot
    // verify past the first relay. Only 2.8.0/2.8.1 ever signed one.
    if (pkt.portnum == TRACEROUTE_APP) return {true, false, false};

    SigPolicyInput in = {};
    in.policy       = s_cfg.packetSigPolicy;
    in.bootstrap    = SIG_BOOTSTRAP_NA;
    in.pkiEncrypted = (pkt.chanIdx == -2);
    in.exempt       = pkt.portnum == ROUTING_APP || pkt.portnum == KEY_VERIFICATION_APP
                   || packetOnAeadChannel(pkt);

    NodeEntry *n = Nodes.find(pkt.hdr.from);
    const bool haveKey = n && n->hasPubKey;
    in.knownSigner = haveKey && n->xeddsaVerified;

    XeddsaSignedFields f = {};
    f.from         = pkt.hdr.from;
    f.id           = pkt.hdr.id;
    f.to           = pkt.hdr.to;
    f.portnum      = pkt.portnum;
    f.requestId    = pkt.requestId;
    f.replyId      = pkt.env.replyId;
    f.emoji        = pkt.env.emoji;
    f.bitfield     = pkt.env.bitfield;
    f.hasBitfield  = pkt.env.hasBitfield;
    f.wantResponse = pkt.wantResponse;

    if (pkt.env.badSignature) {
        in.check = SIG_CHECK_MALFORMED;
    } else if (!pkt.env.hasSignature) {
        in.check = SIG_CHECK_UNSIGNED;
    } else if (haveKey) {
        // Checked on every signed packet, not just until the node first proves
        // itself: a failure drops the packet, so every one has to be judged.
        in.check = xeddsaVerify(n->pubKey, f, pkt.payload, pkt.payloadLen, pkt.env.signature)
                       ? SIG_CHECK_VERIFIED : SIG_CHECK_FAILED;
        // A signed NodeInfo from a node we know has to advertise the key that
        // signed it, and that key has to hash to the sender's node number --
        // the same test first contact gets below. Otherwise the signature
        // vouches for a packet whose content claims another identity.
        if (in.check == SIG_CHECK_VERIFIED && pkt.portnum == NODEINFO_APP) {
            UserInfo u = {};
            if (decodeUser(pkt.payload, pkt.payloadLen, u) && u.hasPubKey
                && (memcmp(u.pubKey, n->pubKey, 32) != 0
                    || meshCrc32(u.pubKey, 32) != pkt.hdr.from)) {
                in.check = SIG_CHECK_FAILED;
            }
        }
        // A node that was reset or reflashed signs its NodeInfo with its new
        // key, which fails against the pinned one. The packet is still dropped
        // below; the key is only parked as a conflict for the user to judge,
        // noting that it came signed by itself (proof of holding it, not of
        // being who it says).
        if (in.check == SIG_CHECK_FAILED && pkt.portnum == NODEINFO_APP) {
            UserInfo u = {};
            if (decodeUser(pkt.payload, pkt.payloadLen, u) && u.hasPubKey
                && memcmp(u.pubKey, n->pubKey, 32) != 0
                && xeddsaVerify(u.pubKey, f, pkt.payload, pkt.payloadLen, pkt.env.signature)
                && Nodes.offerKey(pkt.hdr.from, u.pubKey, true)) {
                core::emitKeyConflict(pkt.hdr.from);
            }
        }
    } else {
        in.check = SIG_CHECK_NO_KEY;
        // First contact. A signed NodeInfo carries the key to check it with,
        // and 2.8.1 trusts that key only if it hashes to the sender's ID.
        if (pkt.portnum == NODEINFO_APP) {
            UserInfo u = {};
            const bool ok = decodeUser(pkt.payload, pkt.payloadLen, u) && u.hasPubKey
                && meshCrc32(u.pubKey, 32) == pkt.hdr.from
                && xeddsaVerify(u.pubKey, f, pkt.payload, pkt.payloadLen, pkt.env.signature);
            in.bootstrap = ok ? SIG_BOOTSTRAP_VERIFIED : SIG_BOOTSTRAP_INVALID;
        }
    }

    const SigPolicyResult r = sigPolicyDecide(in);
    if (in.check == SIG_CHECK_VERIFIED || in.bootstrap == SIG_BOOTSTRAP_VERIFIED) {
        if (!in.knownSigner) {
            Serial.printf("[xeddsa] verified signature from !%08lx port=%lu\n",
                          (unsigned long)pkt.hdr.from, (unsigned long)pkt.portnum);
        }
    } else if (!r.accept) {
        // Worth a line each time: a failed signature means either the key we
        // hold is not theirs any more, or something is impersonating them.
        static const char *const kWhy[] = {
            "unsigned", "malformed signature", "", "signature FAILED", "unverifiable signature",
        };
        const char *why = (in.bootstrap == SIG_BOOTSTRAP_INVALID)
                              ? "invalid first-contact NodeInfo" : kWhy[in.check];
        Serial.printf("[xeddsa] drop %s from !%08lx port=%lu (policy %s)\n", why,
                      (unsigned long)pkt.hdr.from, (unsigned long)pkt.portnum,
                      sigPolicyName(s_cfg.packetSigPolicy));
    }
    return r;
}

// Check the Routing.ack_proof on an ack or nak that answered one of our DMs, and
// log the verdict. The caller has matched it to a DM sent to pkt.hdr.from, which
// is what binds the proof to the node we addressed (upstream #11932).
static void noteAckProof(const MeshPacket &pkt) {
    uint8_t claimed[ACK_PROOF_BYTES];
    uint8_t routing[sizeof(pkt.payload)];
    size_t routingLen = 0;
    const AckProofFind found = ackProofExtract(pkt.payload, pkt.payloadLen, claimed,
                                               routing, &routingLen);
    if (found == ACK_PROOF_ABSENT) return;
    if (found == ACK_PROOF_MALFORMED) {
        Serial.printf("[ackproof] malformed proof from !%08lx for %08lx\n",
                      (unsigned long)pkt.hdr.from, (unsigned long)pkt.requestId);
        return;
    }
    const NodeEntry *peer = Nodes.find(pkt.hdr.from);
    uint8_t key[32];
    if (!peer || !peer->hasPubKey || !pkiSharedKey(peer->pubKey, key)) {
        Serial.printf("[ackproof] proof from !%08lx, but no key to check it\n",
                      (unsigned long)pkt.hdr.from);
        return;
    }
    uint8_t expected[ACK_PROOF_BYTES];
    ackProofCompute(key, pkt.hdr.from, pkt.hdr.to, pkt.requestId, routing, routingLen, expected);
    memset(key, 0, sizeof(key));
    const bool valid = memcmp(claimed, expected, ACK_PROOF_BYTES) == 0;
    Serial.printf("[ackproof] %s proof from !%08lx for %08lx\n", valid ? "valid" : "INVALID",
                  (unsigned long)pkt.hdr.from, (unsigned long)pkt.requestId);
}

static bool sendRoutingResultGlobal(uint32_t toNodeId, uint32_t requestId,
                                    uint32_t errorReason);

static bool sendRoutingResult(uint32_t toNodeId, uint32_t requestId, uint32_t errorReason) {
    if (s_rxFromGlobal) return sendRoutingResultGlobal(toNodeId, requestId, errorReason);
    if (!Radio.isReady()) return false;
    if (toNodeId == 0 || toNodeId == 0xFFFFFFFF || requestId == 0) return false;
    if (s_myNodeId == 0) deriveNodeId();
    if (s_myNodeId == 0) return false;

    // Prove the receipt when we share a key with the sender (Meshtastic 2.8.1
    // Routing.ack_proof): their client can then show the message as delivered to
    // us rather than to whoever sent an ack with our number on it. Upstream
    // proves every ack to a keyed peer, PKI-encrypted original or not.
    uint8_t proofKey[32];
    bool haveProofKey = false;
    if (const NodeEntry *peer = Nodes.find(toNodeId)) {
        haveProofKey = peer->hasPubKey && pkiSharedKey(peer->pubKey, proofKey);
    }

    uint8_t proto[64];
    size_t protoLen = encodeRouting(requestId, s_myNodeId, errorReason, proto, sizeof(proto),
                                    s_cfg.okToMqtt ? 0x01 : 0,
                                    haveProofKey ? proofKey : nullptr, toNodeId);
    memset(proofKey, 0, sizeof(proofKey));
    if (protoLen == 0) return false;

    const ChannelKey &ck = CHANNEL_KEYS[0];  // ROUTING replies on primary channel.
    uint8_t cipher[96 + MESH_AEAD_OVERHEAD];
    uint32_t packetId = nextMeshPacketId();
    const size_t cipherLen = encryptChannelPayload(ck, packetId, s_myNodeId, toNodeId,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) {
        return false;
    }

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to = toNodeId;
    hdr.from = s_myNodeId;
    hdr.id = packetId;
    hdr.channel = ck.hash;
    hdr.flags   = meshOriginHopFlagsForChannel(0);
    hdr.relay_node = (uint8_t)(s_myNodeId & 0xFF);

    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);
    return Radio.transmit(frame, sizeof(hdr) + cipherLen);
}

// The answer to a packet that came over Global goes back the same way, never
// on the air. PKI to the sender when we hold its key (the usual case: its DM
// was PKI), on the PKI topic; else under the Global key on the Global topic,
// where only the addressee's pending table matches it. Hop limit 0: there is
// no mesh to cross.
static bool sendRoutingResultGlobal(uint32_t toNodeId, uint32_t requestId,
                                    uint32_t errorReason) {
#if GLOBAL_CHANNEL_ENABLED
    if (toNodeId == 0 || toNodeId == 0xFFFFFFFF || requestId == 0 || s_myNodeId == 0) return false;
    if (!mqttGlobalConnected()) return false;

    const NodeEntry *peer = Nodes.find(toNodeId);
    const bool pki = !lic::active() && peer && peer->hasPubKey;
    uint8_t proofKey[32];
    const bool haveProofKey = pki && pkiSharedKey(peer->pubKey, proofKey);
    uint8_t proto[64];
    const size_t protoLen = encodeRouting(requestId, s_myNodeId, errorReason, proto, sizeof(proto),
                                          0, haveProofKey ? proofKey : nullptr, toNodeId);
    memset(proofKey, 0, sizeof(proofKey));
    if (protoLen == 0) return false;

    MeshHdr hdr = {};
    hdr.to = toNodeId;
    hdr.from = s_myNodeId;
    hdr.id = nextMeshPacketId();
    hdr.relay_node = (uint8_t)(s_myNodeId & 0xFF);
    uint8_t cipher[96 + MESH_AEAD_OVERHEAD];
    size_t cipherLen = 0;
    if (pki) {
        if (!encryptPki(hdr.id, s_myNodeId, peer->pubKey, proto, protoLen, cipher)) return false;
        cipherLen = protoLen + 12;
        hdr.channel = 0;
    } else {
        const ChannelKey &ck = globalChannelKey();
        cipherLen = encryptChannelPayload(ck, hdr.id, s_myNodeId, toNodeId, proto, protoLen,
                                          cipher, sizeof(cipher));
        if (cipherLen == 0) return false;
        hdr.channel = ck.hash;
    }
    return mqttGlobalPublish(hdr, cipher, cipherLen, pki ? gch::kPkiChannel : gch::kChannelName);
#else
    (void)toNodeId; (void)requestId; (void)errorReason;
    return false;
#endif
}

// Answer a traceroute aimed at us. Stock Meshtastic's destination node echoes
// the RouteDiscovery it received back to the requester with request_id set. We
// used to send only the routing ACK, so anyone tracing this node — including
// another board running this firmware — waited for a reply that never came.
static bool sendTracerouteReply(uint32_t toNodeId, uint32_t requestId,
                                const uint8_t *routePayload, size_t routePayloadLen,
                                int chanIdx, float rxSnr) {
    if (!Radio.isReady()) return false;
    if (toNodeId == 0 || toNodeId == 0xFFFFFFFF || requestId == 0) return false;
    if (s_myNodeId == 0) deriveNodeId();
    if (s_myNodeId == 0 || toNodeId == s_myNodeId) return false;
    if (chanIdx < 0 || chanIdx >= MESH_CHANNELS) chanIdx = 0;

    // Sized for a full 7-hop RouteDiscovery with SNR arrays and change to spare;
    // an echo that won't fit is dropped rather than truncated into nonsense.
    uint8_t proto[208];
    size_t protoLen = encodeTracerouteReply(proto, sizeof(proto),
                                            routePayload, routePayloadLen,
                                            requestId, s_myNodeId, rxSnr,
                                            s_cfg.okToMqtt ? 0x01 : 0);
    if (protoLen == 0) return false;

    // Reply on the channel the request arrived on: that is the one the sender is
    // listening to, and it need not be the primary.
    const ChannelKey &ck = CHANNEL_KEYS[chanIdx];
    uint8_t cipher[sizeof(proto) + MESH_AEAD_OVERHEAD];
    uint32_t packetId = nextMeshPacketId();
    const size_t cipherLen = encryptChannelPayload(ck, packetId, s_myNodeId, toNodeId,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) {
        return false;
    }

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to = toNodeId;
    hdr.from = s_myNodeId;
    hdr.id = packetId;
    hdr.channel = ck.hash;
    hdr.flags   = meshOriginHopFlagsForChannel(chanIdx);
    hdr.relay_node = (uint8_t)(s_myNodeId & 0xFF);

    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);
    const bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);

    // Logged like the outbound request, so the Live feed shows both halves of a
    // traceroute and answering one can be confirmed without a second device.
    char timePrefix[12];
    char dst[16];
    char line[72];
    liveBuildPrefix(timePrefix, sizeof(timePrefix));
    liveNodeLabel(toNodeId, dst, sizeof(dst), true);
    snprintf(line, sizeof(line), "T TRC U %s %08lX %s",
             dst, (unsigned long)requestId, ok ? "RPLY" : "ER");
    liveFeedAddPrefixed(timePrefix, line, ok ? kLiveGrey : kLiveRed, 0, false);

    return ok;
}


// ── Managed flood rebroadcasting ──────────────────────────────────────────────
// Which roles relay, how long a relay waits, and what hearing another node's
// copy does to it are relay_policy.h's, host-tested. TRACKER needed nothing
// there: a tracker relays exactly like a CLIENT upstream, and reports its own
// position on top of that. Anyone wanting a node that only reports itself wants
// CLIENT_MUTE, not TRACKER.

// The packet is from, or (unicast) to, a node we favorited: the traffic a
// CLIENT_BASE relays like ROUTER_LATE. Upstream's isFromOrToFavoritedNode().
static bool relayFavoriteParty(const MeshHdr &hdr) {
    if (Nodes.isFavorite(hdr.from)) return true;
    return hdr.to != 0xFFFFFFFF && Nodes.isFavorite(hdr.to);
}

// CLIENT_BASE and this copy came straight from a favorited sender: the relay
// goes in the ROUTER window rather than the ordinary one (upstream #12401).
static bool relayEarlyForFavorite(const MeshHdr &hdr) {
    if (s_cfg.deviceRole != relay::ROLE_CLIENT_BASE) return false;
    const uint8_t hopLimit = hdr.flags & 0x07;
    const uint8_t hopStart = (uint8_t)((hdr.flags >> 5) & 0x07);
    if (!relay::heardFromSender(hopStart, hopLimit, hdr.relay_node, (uint8_t)(s_myNodeId & 0xFF))) return false;
    // Not for infrastructure favorites (upstream #12761)
    const NodeEntry *sender = Nodes.find(hdr.from);
    return sender && sender->favorite && relay::favoriteGetsEarlyRelay(sender->role);
}


// One contention slot for the radio settings in use. Recomputed per relay
// rather than cached: it is a few float operations, and a cache would be one
// more thing a preset change or a preset scan's retune has to remember.
static uint32_t relaySlotMs() {
    const uint32_t slot = relay::slotTimeMsec(s_cfg.loraSf, s_cfg.loraBw,
                                              strcmp(s_cfg.region, "LORA_24") == 0);
    return slot ? slot : 1;
}

// A PKI direct message between two other nodes, at least one of whom we know.
// LOCAL_ONLY and KNOWN_ONLY relay these although they cannot read them (upstream
// #11898): DMs, remote administration and key verification all travel this way,
// and a relay that drops them black-holes them for the two nodes either side.
// An unreadable broadcast, or a unicast between two strangers, is still dropped
// -- ignoring foreign meshes is what those modes are for.
static bool isPkiUnicastWithKnownParty(const MeshPacket &pkt) {
    if (pkt.decrypted || pkt.hdr.channel != 0 || pkt.hdr.to == 0xFFFFFFFF) return false;
    return Nodes.find(pkt.hdr.from) != nullptr || Nodes.find(pkt.hdr.to) != nullptr;
}

// Apply the configured rebroadcastMode filter to a received packet.
static bool rebroadcastModeAllows(const MeshPacket &pkt) {
    switch (s_cfg.rebroadcastMode) {
        case 2: // LOCAL_ONLY — only packets we decrypted on a known channel
            return (pkt.decrypted && pkt.chanIdx >= 0) || isPkiUnicastWithKnownParty(pkt);
        case 3: // KNOWN_ONLY — only from nodes already in our DB
            return Nodes.find(pkt.hdr.from) != nullptr || isPkiUnicastWithKnownParty(pkt);
        case 4: // CORE_PORTNUMS_ONLY — only decoded core portnums
            // A packet we cannot read is relayed as it is (upstream #11844): the
            // portnum filter cannot apply to a payload nobody here can see, and
            // dropping it broke remote admin through ROUTER-role nodes, whose
            // default this mode is.
            if (!pkt.decrypted) return true;
            // Upstream Router.cpp's list, exactly (unchanged from 2.8.0 to
            // 2.8.1). This is about what we relay for the rest of the mesh, not
            // what we handle ourselves: a node in this mode that drops key
            // verification or admin cuts off whoever it is the only path for,
            // and one that relays neighbor info or beacons spends airtime that
            // every stock node in the same mode saves.
            switch (pkt.portnum) {
                case TEXT_MESSAGE_APP: case TEXT_MESSAGE_COMPRESSED_APP:
                case POSITION_APP: case NODEINFO_APP: case ROUTING_APP:
                case TELEMETRY_APP: case ADMIN_APP: case ALERT_APP:
                case KEY_VERIFICATION_APP: case WAYPOINT_APP:
                case STORE_FORWARD_APP: case TRACEROUTE_APP:
                case STORE_FORWARD_PLUSPLUS_APP:
                    return true;
                default: return false;
            }
        default: // ALL / ALL_SKIP_DECODING — relay raw regardless of decode
            return true;
    }
}

// Deferred rebroadcast queue. A relay waits out an SNR-weighted contention
// window (relay::relayDelayMsec(), upstream's) before re-transmitting, and is
// cancelled or moved to the late window if another node's copy is heard first
// (relayHeardDuplicate()). This wait MUST NOT be a blocking delay() on the main
// loop — that starves the front end sharing it and makes the UI sluggish.
// Instead we stash the framed packet with a send-after deadline and transmit it
// from servicePendingRebroadcast() once the window elapses.
//
// The windows are long -- on LongFast, 0.7 s to 12 s -- so the queue holds more
// at once than the 20-150 ms jitter it replaced did. Sixteen is upstream's TX
// queue depth; the Cardputer, with no PSRAM and the DRAM already tight, keeps
// eight. A full queue drops the new relay: relaying is discretionary.
struct PendingRebroadcast {
    uint8_t  frame[sizeof(MeshHdr) + sizeof(((MeshPacket *)nullptr)->rawCipher)];
    size_t   len;
    uint32_t sendAtMs;
    uint32_t from, id;   // the packet's identity, to match a copy heard later
    float    snr;        // as we heard it: sizes the late window
    int32_t  portnum;    // decoded portnum, -1 if we could not decrypt it
    bool     broadcast;
    uint8_t  dupes;      // other nodes' copies heard so far (#10962)
    bool     late;       // already moved to the late window once
    bool     early;      // CLIENT_BASE favorite heard directly: never moved late
    bool     active;
    // Relay bytes of the copies heard so far, ours excluded: a favorite that
    // relayed any of them has the packet (upstream wasRelayer, #12761).
    uint8_t  relayers[6];
    uint8_t  relayerCount;
};
#if defined(DEVICE_CARDPUTER_LORA_HAT)
static constexpr uint8_t kMaxPendingRebroadcast = 8;
#else
static constexpr uint8_t kMaxPendingRebroadcast = 16;
#endif
static PendingRebroadcast s_pendingRebroadcast[kMaxPendingRebroadcast];

// Remember who relayed a copy of a queued packet; our own byte never counts.
static void notePendingRelayer(PendingRebroadcast &p, uint8_t relayByte) {
    if (relayByte == 0 || relayByte == (uint8_t)(s_myNodeId & 0xFF)) return;
    for (uint8_t k = 0; k < p.relayerCount; k++)
        if (p.relayers[k] == relayByte) return;
    if (p.relayerCount < sizeof(p.relayers)) p.relayers[p.relayerCount++] = relayByte;
}

static PendingRebroadcast *allocPendingRebroadcast() {
    for (uint8_t i = 0; i < kMaxPendingRebroadcast; i++)
        if (!s_pendingRebroadcast[i].active) return &s_pendingRebroadcast[i];
    return nullptr;
}

// Empty the queue. Called on both edges of every temporary retune (a preset
// scan, a MeshBeacon send), because a
// queued frame is a packet already framed for the preset it was heard on: sent
// after the radio moved, it lands on a mesh that never carried it, under a
// channel hash computed for somewhere else. Up to 150 ms of jitter is exactly
// the window a retune fits inside. Dropping is the honest outcome — a relay is
// discretionary, and the mesh it belonged to has other nodes in it.
void dropPendingRebroadcasts() {
    for (uint8_t i = 0; i < kMaxPendingRebroadcast; i++) s_pendingRebroadcast[i].active = false;
}

// Licensed mode: peers whose NodeInfo mismatched but that have no node entry
// (none is created for them). RAM only, round-robin; filled only while
// lic::active(), so licPeerStatus() equals Nodes.licenseStatus() otherwise.
static constexpr uint8_t kLicUnlicensedMax = 32;
static uint32_t s_licUnlicensedIds[kLicUnlicensedMax] = {};
static uint8_t s_licUnlicensedNext = 0;

static int licUnlicensedIndex(uint32_t nodeId) {
    if (nodeId == 0 || nodeId == 0xFFFFFFFF) return -1;
    for (uint8_t i = 0; i < kLicUnlicensedMax; i++)
        if (s_licUnlicensedIds[i] == nodeId) return i;
    return -1;
}

static lic::PeerStatus licPeerStatus(uint32_t nodeId) {
    const lic::PeerStatus s = Nodes.licenseStatus(nodeId);
    if (s == lic::PEER_UNKNOWN && licUnlicensedIndex(nodeId) >= 0) return lic::PEER_UNLICENSED;
    return s;
}

// Record a peer's is_licensed from a NodeInfo: on its entry when it has one,
// otherwise (unlicensed only) in the RAM set. Never creates an entry.
static void licRecordPeerLicensed(uint32_t nodeId, bool isLicensed) {
    if (nodeId == 0 || nodeId == 0xFFFFFFFF) return;
    const int idx = licUnlicensedIndex(nodeId);
    if (idx >= 0) s_licUnlicensedIds[idx] = 0;
    if (NodeEntry *e = Nodes.find(nodeId)) {
        e->isLicensed = isLicensed;
        e->licensedKnown = true;
    } else if (!isLicensed) {
        s_licUnlicensedIds[s_licUnlicensedNext] = nodeId;
        s_licUnlicensedNext = (uint8_t)((s_licUnlicensedNext + 1) % kLicUnlicensedMax);
    }
}

// Licensed: a NodeInfo whose is_licensed differs from ours. The peer is marked
// unlicensed; nothing is stored, replied to, acked or relayed.
static void licHandleNodeInfoMismatch(const MeshPacket &pkt, bool peerLicensed) {
    s_licNodeInfoMismatch++;
    licRecordPeerLicensed(pkt.hdr.from, peerLicensed);
    debugLogMessages("[lic] NodeInfo mismatch from=%08lx (is_licensed=%d)\n",
                     (unsigned long)pkt.hdr.from, (int)peerLicensed);
    const int chanIdx = (pkt.chanIdx >= 0 && pkt.chanIdx < MESH_CHANNELS) ? pkt.chanIdx : 0;
    appendLiveRxSummary(pkt, chanIdx, "N");
}

// Re-transmit a freshly received packet verbatim (hop limit decremented) so it
// propagates across the mesh. Caller guarantees the packet is new (passed
// isDuplicate) and not from us. The original on-air payload is relayed as-is
// from pkt.rawCipher — no re-encryption.
static void maybeRebroadcastPacket(const MeshPacket &pkt) {
    if (!Radio.isReady() || s_myNodeId == 0) return;
    if (!relay::roleRebroadcasts(s_cfg.deviceRole)) return;

    uint8_t hopLimit = pkt.hdr.flags & 0x07;
    if (hopLimit == 0) return;               // out of hops
    if (pkt.hdr.to == s_myNodeId) return;    // we're the endpoint; broadcasts/others relay
    if (pkt.rawLen == 0) return;             // no stored on-air payload to relay
    if (!rebroadcastModeAllows(pkt)) return;
    // Licensed: never relay what we could not decode, nor traffic to or from a
    // node known to be unlicensed. Always true when not licensed.
    if (!lic::allowRelay(lic::active(), pkt.decrypted,
                         licPeerStatus(pkt.hdr.from),
                         licPeerStatus(pkt.hdr.to))) return;

    // Meshtastic 2.8 classifies hop_start < hop_limit as INVALID and drops the
    // packet before it is even decrypted, so relaying one spends airtime on a
    // frame every 2.8 node in range refuses. This also catches hop_start == 0,
    // i.e. pre-2.3.0 firmware that never populated the field — those frames are
    // dropped by 2.8 too, so carrying them only helps inside a mesh with no 2.8
    // node in it. Matching upstream is the better trade.
    const uint8_t hopStart = (uint8_t)((pkt.hdr.flags >> 5) & 0x07);
    if (hopStart < hopLimit) {
        debugLogMessages("[fwd] drop (hop_start %u < hop_limit %u) from=%08lx id=%08lx\n",
                         hopStart, hopLimit,
                         (unsigned long)pkt.hdr.from, (unsigned long)pkt.hdr.id);
        return;
    }

    // A unicast routed through a chosen relay names it in next_hop (the low byte
    // of its node number). As upstream's NextHopRouter, relay only one that
    // names nobody or names us: the sender picked another path, and a node that
    // floods it anyway spends airtime and makes duplicates for nothing.
    const uint8_t ourRelayByte = (uint8_t)(s_myNodeId & 0xFF);
    if (pkt.hdr.next_hop != 0 && pkt.hdr.next_hop != ourRelayByte) {
        debugLogMessages("[fwd] skip (next_hop %02x is not us) from=%08lx id=%08lx\n",
                         pkt.hdr.next_hop,
                         (unsigned long)pkt.hdr.from, (unsigned long)pkt.hdr.id);
        return;
    }

    // A router-type node relaying for a favorited router-type node does not
    // spend a hop (upstream's shouldDecrementHopLimit()). Only CLIENT_BASE can
    // be that here, and only when the relay byte names one node unambiguously.
    relay::PrevRelay prev = {};
    if (relay::isRouterRole(s_cfg.deviceRole)) {
        const NodeEntry *via = Nodes.resolveRelayHop(pkt.hdr.relay_node, s_myNodeId);
        if (via) {
            prev.unique   = true;
            prev.favorite = via->favorite;
            prev.hasRole  = via->hasRole;
            prev.role     = via->role;
        }
    }
    const bool spendHop = relay::shouldDecrementHopLimit(s_cfg.deviceRole, hopStart, hopLimit, prev);
    const uint8_t outHopLimit = spendHop ? (uint8_t)(hopLimit - 1) : hopLimit;

    MeshHdr hdr = pkt.hdr;
    hdr.flags = (uint8_t)((pkt.hdr.flags & 0xF8) | (outHopLimit & 0x07));
    hdr.relay_node = ourRelayByte;
    // Upstream rewrites next_hop from its route table as it relays. We keep no
    // routes, which upstream treats as no preference: left as our own byte, the
    // nodes after us would see a packet routed to someone else and drop it.
    hdr.next_hop = 0;

    PendingRebroadcast *slot = allocPendingRebroadcast();
    if (!slot) {                             // queue full: drop rather than block
        debugLogMessages("[fwd] drop (queue full) id=%08lx\n",
                         (unsigned long)pkt.hdr.id);
        return;
    }
    // CLIENT_BASE relays a favorite's packet heard straight from it in the
    // ROUTER window (upstream #12401): it relays it anyway, and the favorite
    // may need it as its implicit ACK.
    const bool early = relayEarlyForFavorite(pkt.hdr);
    const uint32_t delayMs = early ? relay::earlyRelayDelayMsec(pkt.snr, relaySlotMs(), esp_random())
                                   : relay::relayDelayMsec(pkt.snr, relaySlotMs(), esp_random());
    memcpy(slot->frame, &hdr, sizeof(hdr));
    memcpy(slot->frame + sizeof(hdr), pkt.rawCipher, pkt.rawLen);
    slot->len      = sizeof(hdr) + pkt.rawLen;
    slot->sendAtMs = millis() + delayMs;
    slot->from     = pkt.hdr.from;
    slot->id       = pkt.hdr.id;
    slot->snr      = pkt.snr;
    slot->portnum  = pkt.decrypted ? (int32_t)pkt.portnum : -1;
    slot->broadcast = pkt.hdr.to == 0xFFFFFFFF;
    slot->dupes    = 0;
    slot->late     = false;
    slot->early    = early;
    slot->active   = true;
    slot->relayerCount = 0;
    notePendingRelayer(*slot, pkt.hdr.relay_node);

    debugLogMessages("[fwd] queued from=%08lx id=%08lx hop %u->%u in %lu ms%s %s\n",
                     (unsigned long)pkt.hdr.from, (unsigned long)pkt.hdr.id,
                     hopLimit, outHopLimit, (unsigned long)delayMs, early ? " (early)" : "",
                     portnumName(pkt.portnum));
}

// Too busy for extra repeats (upstream RepeatScalingModule): channel or our
// own TX airtime over its limit, or more than ten direct neighbours heard in
// the last hour.
static bool relayMeshTooBusy() {
    return relay::meshTooBusy(Radio.channelUtilPercent(), Radio.airUtilTxPercent(),
                              Nodes.countDirectNeighbours(60UL * 60UL * 1000UL));
}

// Another node's copy of a packet we may have queued: heard over the radio, so
// someone has just carried it. An ordinary relay stands down (that node covered
// the ground ours would have) once it has heard enough copies -- two for chat
// and undecodable flooded DMs on a quiet mesh, else one; a CLIENT_BASE relaying
// for a favorite, or for a broadcast a favorited neighbour may have missed,
// moves to the late window instead, so it still goes out once, after everyone
// else. MQTT-downlinked copies never get here: a broker delivering a packet
// says nothing about who heard it on the air around us.
static void relayHeardDuplicate(const MeshPacket &pkt) {
    for (uint8_t i = 0; i < kMaxPendingRebroadcast; i++) {
        PendingRebroadcast &p = s_pendingRebroadcast[i];
        if (!p.active || p.from != pkt.hdr.from || p.id != pkt.hdr.id) continue;

        const uint8_t hopLimit = pkt.hdr.flags & 0x07;
        const uint8_t hopStart = (uint8_t)((pkt.hdr.flags >> 5) & 0x07);
        const bool repeatedByOrigin = hopStart > 0 && hopStart == hopLimit;
        // A later copy straight from a favorite earns the early slot too
        if (!p.early && relayEarlyForFavorite(pkt.hdr)) p.early = true;
        notePendingRelayer(p, pkt.hdr.relay_node);
        const bool baseFillIn = s_cfg.deviceRole == relay::ROLE_CLIENT_BASE && p.broadcast &&
                                Nodes.favoriteNeighbourMayLack(p.relayers, p.relayerCount, s_myNodeId);
        switch (relay::onDuplicateHeard(s_cfg.deviceRole, relayFavoriteParty(pkt.hdr), repeatedByOrigin,
                                        baseFillIn)) {
            case relay::DupeAction::Cancel: {
                const int32_t portnum = pkt.decrypted ? (int32_t)pkt.portnum : p.portnum;
                uint8_t threshold = relay::dupeCancelThreshold(portnum, p.broadcast, pkt.hdr.next_hop, false);
                if (threshold > 1 && relayMeshTooBusy()) threshold = 1;
                if (p.dupes < 0xFF) p.dupes++;
                if (p.dupes < threshold) {
                    debugLogMessages("[fwd] keep id=%08lx (%u/%u dupes)\n", (unsigned long)pkt.hdr.id,
                                     p.dupes, threshold);
                    break;
                }
                p.active = false;
                s_relayStoodDownCount++;
                debugLogMessages("[fwd] stood down id=%08lx (heard relayed, %u/%u)\n",
                                 (unsigned long)pkt.hdr.id, p.dupes, threshold);
                break;
            }
            case relay::DupeAction::MoveLate:
                // An early relay keeps its slot: a late one would defeat its purpose
                if (!p.late && !p.early) {
                    p.sendAtMs = millis() + relay::lateWindowMsec(p.snr, relaySlotMs());
                    p.late = true;
                    debugLogMessages("[fwd] late window id=%08lx\n", (unsigned long)pkt.hdr.id);
                }
                break;
            case relay::DupeAction::Keep:
                break;
        }
        return;
    }
}

// Milliseconds until the earliest queued relay is due (0 when one already is),
// or false when nothing is queued. Light-sleep naps are cut to this, so a relay
// leaves when its window says rather than up to a nap later.
bool relayNextDueInMs(uint32_t now, uint32_t &outMs) {
    bool any = false;
    uint32_t best = 0;
    for (uint8_t i = 0; i < kMaxPendingRebroadcast; i++) {
        const PendingRebroadcast &p = s_pendingRebroadcast[i];
        if (!p.active) continue;
        const int32_t left = (int32_t)(p.sendAtMs - now);
        const uint32_t ms = left > 0 ? (uint32_t)left : 0;
        if (!any || ms < best) best = ms;
        any = true;
    }
    outMs = best;
    return any;
}

// Transmit at most one queued rebroadcast whose contention-jitter deadline has
// passed. One TX per loop bounds how long a burst of relays can block the loop
// (Radio.transmit() blocks for the packet airtime); remaining slots go out on
// subsequent iterations a few ms later, which also spreads them out on-air.
void servicePendingRebroadcast(uint32_t now) {
    if (!Radio.isReady()) return;
    for (uint8_t i = 0; i < kMaxPendingRebroadcast; i++) {
        PendingRebroadcast &p = s_pendingRebroadcast[i];
        if (!p.active || (int32_t)(now - p.sendAtMs) < 0) continue;
        p.active = false;
        if (Radio.transmit(p.frame, p.len)) s_rebroadcastCount++;
        return;
    }
}

// ── camillia chat server client ──────────────────────────────────────────────
// Catches up on channel messages missed while this node was off or away, from a
// camillia chat server (camillia-chat-server repo; protocol in cs_proto.h). The
// decisions live in cs_client.cpp, host-tested; this is the radio, storage and
// UI around it. Port 256 (Meshtastic PRIVATE_APP).
static constexpr uint32_t kCsPortnum = 256;
static constexpr int      kCsDiscoveryChanIdx = -3;   // pkt.chanIdx for the camillia-cs channel
static csc::Client s_csClient;
static bool        s_csStarted = false;
static uint32_t    s_csChanIds[MESH_CHANNELS] = {};

static uint8_t csDiscoveryHash() {
    static int16_t hash = -1;
    if (hash < 0) hash = computeChannelHash(csp::DISCOVERY_CHANNEL_NAME, csp::DISCOVERY_KEY, 16);
    return (uint8_t)hash;
}

static void csComputeChanIds(uint32_t out[MESH_CHANNELS]) {
    for (int i = 0; i < MESH_CHANNELS; i++) {
        const ChannelKey &ck = CHANNEL_KEYS[i];
        const char *name = ck.name_buf[0] ? ck.name_buf : ck.name;
        out[i] = (ck.role != 2 && name && name[0]) ? csp::channelId(name, ck.key, ck.keyLen) : 0;
    }
}

// Saved catch-up positions: which server they belong to and, per channel, which
// channel (by id) they were for, so a reconfigured channel never reuses one.
struct CsSavedStates {
    uint32_t serverId;
    uint32_t chanId[MESH_CHANNELS];
    csc::ChannelState st[MESH_CHANNELS];
};

static void csLoadStates(csc::ChannelState out[MESH_CHANNELS]) {
    memset(out, 0, sizeof(csc::ChannelState) * MESH_CHANNELS);
    CsSavedStates saved = {};
    Preferences p;
    if (!p.begin("cschan", true)) return;
    bool ok = p.getBytesLength("st") == sizeof(saved) && p.getBytes("st", &saved, sizeof(saved)) == sizeof(saved);
    p.end();
    if (!ok || saved.serverId != s_cfg.chatServerNodeId) return;
    for (int i = 0; i < MESH_CHANNELS; i++)
        if (saved.chanId[i] && saved.chanId[i] == s_csChanIds[i]) out[i] = saved.st[i];
}

static void csSaveStates() {
    CsSavedStates saved = {};
    saved.serverId = s_csClient.serverId();
    for (int i = 0; i < MESH_CHANNELS; i++) {
        saved.chanId[i] = s_csChanIds[i];
        saved.st[i] = s_csClient.state(i);
    }
    Preferences p;
    if (!p.begin("cschan", false)) return;
    p.putBytes("st", &saved, sizeof(saved));
    p.end();
}

static void csBegin(uint32_t nowMs) {
    csComputeChanIds(s_csChanIds);
    csc::ChannelState saved[MESH_CHANNELS];
    csLoadStates(saved);
    s_csClient.begin((csc::Mode)s_cfg.chatServerMode, s_cfg.chatServerNodeId,
                     (s_cfg.chatServerFlags & CHAT_SERVER_FLAG_MANUAL) != 0,
                     s_csChanIds, MESH_CHANNELS, saved, nowMs,
                     (s_cfg.chatServerFlags & CHAT_SERVER_FLAG_AUTO_FIND) != 0);
    s_csStarted = true;
}

static void csServerLabel(uint32_t nodeId, char *out, size_t outLen) {
    liveNodeLabel(nodeId, out, outLen, false);
}

static void csLive(const char *text, uint16_t color) {
    Serial.printf("[cs] %s\n", text);
    char timePrefix[12];
    liveBuildPrefix(timePrefix, sizeof(timePrefix));
    liveFeedAddPrefixed(timePrefix, text, color, 0, false);
}

// Mirror the client's server choice into the persisted config, and keep the
// server in use at the top of the known list with its announced short name.
static void csSyncConfig() {
    const uint32_t id = s_csClient.serverId();
    const uint32_t prevId = s_cfg.chatServerNodeId;
    const uint8_t flags = (uint8_t)(CHAT_SERVER_FLAGS_MAGIC
                                    | (s_cfg.chatServerFlags & CHAT_SERVER_FLAG_AUTO_FIND)
                                    | (s_csClient.manual() ? CHAT_SERVER_FLAG_MANUAL : 0));
    if (id != s_cfg.chatServerNodeId || flags != s_cfg.chatServerFlags) {
        s_cfg.chatServerNodeId = id;
        s_cfg.chatServerFlags = flags;
        markConfigDirty();
    }
    // Only a change of server adds to the list, so a cleared list stays clear.
    if (cs_known::noteCurrent(s_cfg.chatServerKnown, prevId, id, s_csClient.serverShortName())) {
        markConfigDirty();
    }
}

static bool csTransmit(const csc::Send &out) {
    // Off while licensed: every chat-server frame is encrypted.
    if (lic::active()) return false;
    if (!Radio.isReady() || s_myNodeId == 0) return false;
    uint8_t data[csp::MAX_PAYLOAD + 16];
    size_t n = 0;
    data[n++] = (1 << 3) | 0;                 // Data.portnum = 256 (varint)
    data[n++] = 0x80; data[n++] = 0x02;
    data[n++] = (2 << 3) | 2;                 // Data.payload
    if (out.len < 128) {
        data[n++] = (uint8_t)out.len;
    } else {
        data[n++] = (uint8_t)(out.len | 0x80);
        data[n++] = (uint8_t)(out.len >> 7);
    }
    memcpy(data + n, out.payload, out.len);
    n += out.len;
    data[n++] = (9 << 3) | 0;                 // Data.bitfield = 0 (2.8 drops Data without it)
    data[n++] = 0;

    uint8_t frame[sizeof(MeshHdr) + sizeof(data) + MESH_AEAD_OVERHEAD];
    MeshHdr hdr = {};
    hdr.to = out.to;
    hdr.from = s_myNodeId;
    hdr.id = nextMeshPacketId();
    const uint8_t hop = out.hopLimit & 0x07;
    hdr.flags = (uint8_t)(hop | (hop << 5));
    hdr.relay_node = (uint8_t)(s_myNodeId & 0xFF);
    size_t cipherLen = 0;
    if (out.chanIdx < 0) {
        // The discovery channel is ours alone and stays AES-CTR.
        hdr.channel = csDiscoveryHash();
        if (encryptPayload(hdr.id, s_myNodeId, csp::DISCOVERY_KEY, 16, data, frame + sizeof(MeshHdr), n))
            cipherLen = n;
    } else {
        const ChannelKey &ck = CHANNEL_KEYS[out.chanIdx];
        hdr.channel = ck.hash;
        cipherLen = encryptChannelPayload(ck, hdr.id, s_myNodeId, hdr.to, data, n,
                                          frame + sizeof(MeshHdr), sizeof(frame) - sizeof(MeshHdr));
    }
    if (cipherLen == 0) return false;
    memcpy(frame, &hdr, sizeof(hdr));
    const bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);

    csp::Type t = csp::DISCOVER;
    csp::peekType(out.payload, out.len, t);
    char dst[16], line[72];
    liveNodeLabel(out.to, dst, sizeof(dst), true);
    snprintf(line, sizeof(line), "T CS U %s %s %s", dst, t == csp::REQUEST ? "REQ" : "DISC", ok ? "TX" : "ER");
    csLive(line, ok ? kLiveGrey : kLiveRed);
    return ok;
}

// A packet on the camillia-cs discovery channel is not in CHANNEL_KEYS, so the
// radio path leaves it encrypted. AES-CTR is symmetric: encryptPayload decrypts.
static void chatServerTryDiscovery(MeshPacket &pkt) {
    if (pkt.decrypted || pkt.rawLen == 0 || pkt.hdr.channel != csDiscoveryHash()) return;
    uint8_t plain[256];
    if (pkt.rawLen > sizeof(plain)) return;
    if (!encryptPayload(pkt.hdr.id, pkt.hdr.from, csp::DISCOVERY_KEY, 16, pkt.rawCipher, plain, pkt.rawLen))
        return;
    uint32_t portnum = 0, requestId = 0;
    bool wantResponse = false;
    const uint8_t *pay = nullptr;
    size_t payLen = 0;
    if (!decodeData(plain, pkt.rawLen, portnum, pay, payLen, requestId, wantResponse)) return;
    if (portnum != kCsPortnum || !pay || payLen > sizeof(pkt.payload)) return;
    memcpy(pkt.payload, pay, payLen);
    pkt.payloadLen = payLen;
    pkt.portnum = portnum;
    pkt.decrypted = true;
    pkt.chanIdx = kCsDiscoveryChanIdx;
}

static uint8_t csHopsTravelled(const MeshHdr &hdr) {
    const uint8_t start = (hdr.flags >> 5) & 0x07, limit = hdr.flags & 0x07;
    return (start == 0 || limit > start) ? 0 : (uint8_t)(start - limit);
}

// Files one batch's messages, each at its place in time: an event apiece,
// stamped with when it was sent, then one for the batch.
static int csPostItems(int chanIdx, const csp::BatchHeader &h, const csp::Item *items, uint8_t n) {
    const time_t nowT = time(nullptr);
    const bool clockSet = nowT >= 1700000000;
    int posted = 0;
    for (uint8_t k = 0; k < n; k++) {
        const csp::Item &it = items[k];
        if (Channels.hasMessage(chanIdx, it.from, it.packetId) || Ignored.contains(it.from)) continue;

        char text[MESH_TEXT_MAX_LEN + 1];
        utf8util::copyTruncateBytes(text, sizeof(text), (const uint8_t *)it.text, it.textLen);
        for (char *c = text; *c; c++) if (*c == '\r' || *c == '\n') *c = ' ';

        core::TextMessage ev{};
        ev.packetId = it.packetId;
        ev.from     = it.from;
        ev.to       = 0xFFFFFFFF;
        ev.chanIdx  = chanIdx;
        ev.direct   = false;
        ev.via      = core::Transport::ChatServer;
        ev.epoch    = csc::displayEpoch((uint32_t)nowT, clockSet, it.ageSec);
        ev.text     = text;
        core::emitTextMessage(ev);
        posted++;
    }
    (void)h;
    if (posted) core::emitChatServerBatch(chanIdx, posted);
    return posted;
}

// Port-256 packet on a channel (or the discovery channel).
static void chatServerHandleRx(const MeshPacket &pkt) {
    if (!s_csStarted) return;
    csp::Type t;
    if (!csp::peekType(pkt.payload, pkt.payloadLen, t)) return;
    const uint32_t now = millis();
    const uint8_t hops = csHopsTravelled(pkt.hdr);

    if (t == csp::ANNOUNCE && pkt.chanIdx == kCsDiscoveryChanIdx &&
        (pkt.hdr.to == s_myNodeId || pkt.hdr.to == 0xFFFFFFFF)) {
        csp::Announce a;
        if (csp::decodeAnnounce(pkt.payload, pkt.payloadLen, a)) {
            Serial.printf("[cs] rx ANNOUNCE from !%08lx \"%s\" hops %u, %u channel(s)\n",
                          (unsigned long)pkt.hdr.from, a.shortName, hops, a.count);
            s_csClient.onAnnounce(pkt.hdr.from, hops, a, now, (int16_t)pkt.rssi, pkt.snr);
        }
        return;
    }
    if (t == csp::CANCEL && pkt.chanIdx == kCsDiscoveryChanIdx && pkt.hdr.to == s_myNodeId) {
        if (csp::decodeCancel(pkt.payload, pkt.payloadLen)) {
            Serial.printf("[cs] rx CANCEL from !%08lx\n", (unsigned long)pkt.hdr.from);
            s_csClient.onCancel(pkt.hdr.from, now);
        }
        return;
    }
    if (t == csp::BATCH && pkt.hdr.to == s_myNodeId && pkt.chanIdx >= 0 && pkt.chanIdx < MESH_CHANNELS &&
        pkt.hdr.channel == CHANNEL_KEYS[pkt.chanIdx].hash) {
        csp::BatchHeader h;
        static csp::Item items[csp::MAX_PAYLOAD / csp::ITEM_OVERHEAD];
        uint8_t n = 0;
        if (!csp::decodeBatch(pkt.payload, pkt.payloadLen, h, items,
                              (uint8_t)(sizeof(items) / sizeof(items[0])), n))
            return;
        const int accepted = s_csClient.onBatch(pkt.hdr.from, pkt.chanIdx, h, items, n, now);
        Serial.printf("[cs] rx BATCH ch%d %u item(s)%s%s%s seq %lu..%lu -> cursor %lu (epoch %08lx)\n",
                      pkt.chanIdx, n, (h.flags & csp::FLAG_FIRST) ? " FIRST" : "",
                      (h.flags & csp::FLAG_LAST) ? " LAST" : "", (h.flags & csp::FLAG_MORE) ? " MORE" : "",
                      n ? (unsigned long)items[0].seq : 0UL, n ? (unsigned long)items[n - 1].seq : 0UL,
                      (unsigned long)s_csClient.state(pkt.chanIdx).cursor,
                      (unsigned long)s_csClient.state(pkt.chanIdx).epoch);
        if ((h.flags & csp::FLAG_TIME_VALID) && !clockIsSet() && clockIsOursToSet()) {
            struct timeval tv = {(time_t)h.serverTime, 0};
            settimeofday(&tv, nullptr);
            csLive("[cs] clock set from chat server", kLiveGrey);
        }
        if (accepted > 0) csPostItems(pkt.chanIdx, h, items, (uint8_t)accepted);
    }
}

void chatServerService(uint32_t now) {
    if (s_myNodeId == 0) return;
    if (!s_csStarted) csBegin(now);

    // The mode as configured, on screen or from the web config. The web
    // config's other requests are passed on by the front end.
    if (s_cfg.chatServerMode != (uint8_t)s_csClient.mode()) chatServerModeChanged();
    const bool autoFind = (s_cfg.chatServerFlags & CHAT_SERVER_FLAG_AUTO_FIND) != 0;
    if (autoFind != s_csClient.autoFind()) s_csClient.setAutoFind(autoFind);
    // The client is off while licensed: no discovery, no requests, no search.
    if (lic::active()) {
        if (s_csClient.scanActive()) s_csClient.cancelScan();
        return;
    }

    uint32_t ids[MESH_CHANNELS];
    csComputeChanIds(ids);
    if (memcmp(ids, s_csChanIds, sizeof(ids)) != 0) csBegin(now);   // channels reconfigured

    csc::Send out;
    if (s_csClient.poll(now, [](int i) {
            csc::Anchor a{0, 0};
            Channels.newestReceived(i, s_myNodeId, a.from, a.packetId);
            return a;
        }, out)) {
        csTransmit(out);
    }

    for (csc::Notice n = s_csClient.takeNotice(); n != csc::NOTICE_NONE; n = s_csClient.takeNotice()) {
        char who[16], line[96];
        csServerLabel(s_csClient.serverId(), who, sizeof(who));
        if (n == csc::NOTICE_FOUND) {
            snprintf(line, sizeof(line), TR("Chat server %s found"), who);
            csLive(line, kLiveGreen);
        } else if (n == csc::NOTICE_UNREACHABLE) {
            snprintf(line, sizeof(line), TR("Can't reach chat server %s"), who);
            csLive(line, kLiveRed);
        } else if (n == csc::NOTICE_REACHABLE) {
            snprintf(line, sizeof(line), TR("Chat server %s reachable again"), who);
            csLive(line, kLiveGreen);
        } else if (n == csc::NOTICE_CANCELLED) {
            snprintf(line, sizeof(line), TR("Chat server %s cancelled the catch-up"), who);
            csLive(line, kLiveGrey);
        } else if (n == csc::NOTICE_SWITCHED) {
            char old[16];
            csServerLabel(s_csClient.previousServer(), old, sizeof(old));
            snprintf(line, sizeof(line), TR("Chat server %s not answering, switched to %s"), old, who);
            csLive(line, kLiveGreen);
        } else if (n == csc::NOTICE_NO_ALTERNATIVE) {
            snprintf(line, sizeof(line), TR("Chat server %s not answering, no other server found"), who);
            csLive(line, kLiveGrey);
        }
    }
    csSyncConfig();
    if (s_csClient.takeStatesDirty()) csSaveStates();
}

bool chatServerCheckNow(const char **why) {
    if (lic::active()) {
        if (why) *why = TR("Chat server is off while licensed");
        return false;
    }
    const char *reason = nullptr;
    if (!s_csStarted) {
        reason = "busy";
    } else if (s_csClient.checkNow(millis(), &reason)) {
        if (why) *why = reason;   // "searching" when there is no server yet, else null
        return true;
    }
    if (why) {
        *why = !strcmp(reason, "off")       ? TR("Chat server is off")
             : !strcmp(reason, "cooldown")  ? TR("Checked recently, try again in a few minutes")
                                            : TR("Already checking");
    }
    return false;
}

void chatServerSetManual(uint32_t nodeId) {
    if (!s_csStarted) csBegin(millis());
    s_csClient.setServer(nodeId, true, millis());
    csSyncConfig();
    // A pick is a use, even of the server already in use after a clear.
    cs_known::touch(s_cfg.chatServerKnown, nodeId, s_csClient.serverShortName());
    markConfigDirty();
    csSaveStates();
}

void chatServerClear() {
    if (!s_csStarted) csBegin(millis());
    s_csClient.clearServer(millis());
    csSyncConfig();
    csSaveStates();
}

int chatServerChannelCount() {
    uint32_t ids[MESH_CHANNELS];
    if (s_csStarted) memcpy(ids, s_csChanIds, sizeof(ids));
    else csComputeChanIds(ids);
    int n = 0;
    for (int i = 0; i < MESH_CHANNELS; i++) if (ids[i]) n++;
    return n;
}

bool chatServerStartScan() {
    if (lic::active() || s_cfg.chatServerMode == CHAT_SERVER_MODE_OFF) return false;
    if (!s_csStarted) csBegin(millis());
    s_csClient.startScan(millis());
    return true;
}

void chatServerCancelScan() {
    if (s_csStarted) s_csClient.cancelScan();
}

bool chatServerScanActive() {
    return s_csStarted && s_csClient.scanActive();
}

int chatServerScanSecondsLeft() {
    if (!chatServerScanActive()) return 0;
    const int32_t left = (int32_t)(s_csClient.scanEndsAtMs() - millis());
    return left <= 0 ? 0 : (int)((left + 999) / 1000);
}

bool chatServerTakeScanResults(csc::ScanHit *out, int cap, int *n) {
    if (!s_csStarted || !s_csClient.scanDone()) return false;
    *n = s_csClient.scanResults(out, cap);
    s_csClient.cancelScan();
    return true;
}

void chatServerSetAutoFind(bool on) {
    const uint8_t f = on ? (uint8_t)(s_cfg.chatServerFlags | CHAT_SERVER_FLAG_AUTO_FIND)
                         : (uint8_t)(s_cfg.chatServerFlags & ~CHAT_SERVER_FLAG_AUTO_FIND);
    if (f != s_cfg.chatServerFlags) {
        s_cfg.chatServerFlags = f;
        markConfigDirty();
    }
    if (s_csStarted) s_csClient.setAutoFind(on);
}

bool chatServerAutoFind() {
    return (s_cfg.chatServerFlags & CHAT_SERVER_FLAG_AUTO_FIND) != 0;
}

void chatServerModeChanged() {
    if (s_csStarted) s_csClient.setMode((csc::Mode)s_cfg.chatServerMode, millis());
}

// "RiCs (manual)" / "RiCs" / "none".
void chatServerLabel(char *out, size_t outLen) {
    const uint32_t id = s_csStarted ? s_csClient.serverId() : s_cfg.chatServerNodeId;
    if (!id) { snprintf(out, outLen, "%s", TR("none")); return; }
    char who[16];
    csServerLabel(id, who, sizeof(who));
    const bool manual = s_csStarted ? s_csClient.manual() : (s_cfg.chatServerFlags & CHAT_SERVER_FLAG_MANUAL);
    if (manual) snprintf(out, outLen, TR("%s (manual)"), who);
    else snprintf(out, outLen, "%s", who);
}

bool chatServerHoldsOwnTx(uint32_t now) {
    return s_csStarted && s_csClient.holdOwnTx(now);
}

// One received packet, from the radio or the MQTT downlink. True when an ack
// state changed; the rest of what a front end shows of it reaches it as core
// events.
// Our NodeInfo to one node that cannot decrypt our DMs, or whose DM we could
// not decrypt; over Global when that is where the packet came from. At most
// once per node per 5 s, and held like the announces until onboarding is done:
// on a fresh device it is still the compiled-in default identity.
static void sendOurNodeInfoTo(uint32_t node, bool wantResponse) {
    if (announceHeldForOnboarding()) return;
    static uint32_t sLastNode = 0;
    static uint32_t sLastMs = 0;
    const uint32_t now = millis();
    if (node == sLastNode && (now - sLastMs) <= 5000) return;
    if (s_rxFromGlobal) {
        (void)Channels.sendGlobalNodeInfo(s_myNodeId, s_cfg.nodeLong, s_cfg.nodeShort, node, wantResponse);
    } else {
        (void)Channels.sendNodeInfo(s_myNodeId, s_cfg.nodeLong, s_cfg.nodeShort, node, wantResponse,
                                    s_cfg.okToMqtt);
    }
    sLastNode = node;
    sLastMs = now;
}

static bool processMeshPacket(const MeshPacket &rxPkt) {
    MeshPacket pkt = rxPkt;

    if (isDuplicate(pkt.hdr.from, pkt.hdr.id)) {
        if (s_rxFromRadio) relayHeardDuplicate(pkt);
        return false;
    }

    // Match v1 behavior: ignore reflected copies of our own transmitted packets.
    if (s_myNodeId != 0 && pkt.hdr.from == s_myNodeId) return false;

    // User preference: drop packets that arrived from MQTT before any handling
    // (display, rebroadcast, or node-state updates). Not Global's: that has its
    // own switch, and turning it on is the opt-in.
    if (s_cfg.ignoreMqtt && (pkt.hdr.flags & 0x10) && !s_rxFromGlobal) return false;

    // Licensed: PKI-encrypted packets are not decrypted, as upstream.
    if (!lic::active() && !pkt.decrypted && pkt.hdr.channel == 0 && pkt.rawLen > 12) {
        NodeEntry *sender = Nodes.find(pkt.hdr.from);
        if (sender && sender->hasPubKey) {
            uint8_t plain[256];
            size_t plainLen = sizeof(plain);
            if (decryptPki(pkt.hdr, pkt.rawCipher, pkt.rawLen, sender->pubKey, plain, plainLen)) {
                pkt.decrypted = true;
                pkt.chanIdx = -2;
                const uint8_t *payPtr = nullptr;
                size_t payLen = 0;
                decodeData(plain, plainLen, pkt.portnum, payPtr, payLen,
                           pkt.requestId, pkt.wantResponse,
                           &pkt.dataDest, &pkt.hasDataDest,
                           &pkt.dataSource, &pkt.hasDataSource,
                           &pkt.env);
                if (payPtr && payLen <= sizeof(pkt.payload)) {
                    memcpy(pkt.payload, payPtr, payLen);
                    pkt.payloadLen = payLen;
                } else if (payPtr) {
                    Serial.printf("[rx] PKI payload too long: port=%lu len=%u cap=%u (dropped)\n",
                                  (unsigned long)pkt.portnum,
                                  (unsigned)payLen,
                                  (unsigned)sizeof(pkt.payload));
                }
            }
        }
    }

    // Licensed: a decoded NodeInfo is read before anything else sees the
    // packet, so a mismatched one makes no node entry and is not relayed. It
    // also passes the unlicensed-sender check below, so a peer that has since
    // become licensed can say so. 0 = not one, 1 = matches, 2 = mismatch.
    uint8_t licNodeInfo = 0;
    bool licPeerIsLicensed = false;
    // Global never touches the air, so licensing's rules about who we talk to
    // on it do not apply there (the spec keeps Global on in licensed mode).
    if (lic::active() && !s_rxFromGlobal && pkt.decrypted && pkt.portnum == NODEINFO_APP) {
        UserInfo lu = {};
        if (decodeUser(pkt.payload, pkt.payloadLen, lu)) {
            licPeerIsLicensed = lu.isLicensed;
            licNodeInfo = lic::acceptNodeInfo(true, lu.isLicensed) ? 1 : 2;
        }
    }

    // Licensed: traffic to or from a node known to be unlicensed is neither
    // processed nor relayed; unknown nodes pass. Always true when not licensed.
    if (!s_rxFromGlobal && !lic::allowPacket(lic::active(),
                          licNodeInfo ? lic::PEER_UNKNOWN : licPeerStatus(pkt.hdr.from),
                          licPeerStatus(pkt.hdr.to))) {
        s_licDropUnlicensed++;
        debugLogMessages("[lic] drop (unlicensed peer) from=%08lx to=%08lx id=%08lx\n",
                         (unsigned long)pkt.hdr.from, (unsigned long)pkt.hdr.to,
                         (unsigned long)pkt.hdr.id);
        return false;
    }

    // Before the node list hears of the packet: one the policy drops does not
    // mark its sender as heard, any more than it is relayed or shown.
    const SigPolicyResult sig = checkPacketSignature(pkt);
    if (!sig.accept) {
        // Not delivered, not marked heard, no ACK, no MQTT uplink: only the
        // original bytes go onward, for a destination that may hold the key we
        // lack. Never to or from us, never Global.
        if (sig.relayOpaque && !s_rxFromGlobal && pkt.hdr.from != s_myNodeId
            && pkt.hdr.to != s_myNodeId && !discoveryRadioParked()) {
            maybeRebroadcastPacket(pkt);
        }
        return false;
    }

    // Licensed NodeInfo, once the signature policy has accepted it.
    if (licNodeInfo == 2) {
        licHandleNodeInfoMismatch(pkt, licPeerIsLicensed);
        return false;
    }
    if (licNodeInfo == 1) licRecordPeerLicensed(pkt.hdr.from, licPeerIsLicensed);

    // Store-and-Forward is the one port where hdr.from is not who we just heard.
    // On a replay it is the *original author* of a message the router stored
    // hours ago, while the SNR, hop count and arrival time all describe the
    // router's transmission right now — so feeding it here marks a node that has
    // been silent all afternoon as freshly heard, at someone else's signal
    // strength, and reshuffles the node list every time a burst lands. The S&F
    // case below calls this itself for the frames a router really did originate
    // (heartbeats, pings, stats), where hdr.from means what it usually means.
#if GLOBAL_CHANNEL_ENABLED
    const bool knownBeforeGlobal = s_rxFromGlobal && Nodes.find(pkt.hdr.from) != nullptr;
#endif
    if (!(pkt.decrypted && pkt.portnum == STORE_FORWARD_APP)
        // Nothing vouches for the sender of a packet no key opened, so it may
        // refresh a node already known but never create (and persist) one.
        && (pkt.decrypted || Nodes.find(pkt.hdr.from))) {
        Nodes.updateFromPacket(pkt);
    }
    // Which way a DM to this node goes (gch::dmRoute): a radio sighting
    // claims it for LoRa, and Global only gets it once the radio has been
    // quiet for a while. Neither marks a node that has no entry.
    if (NodeEntry *seen = Nodes.find(pkt.hdr.from)) {
        if (s_rxFromRadio) {
            seen->lastRadioHeardMs = pkt.rxMs ? pkt.rxMs : 1;
            seen->lastHeardViaGlobal = false;
        } else if (s_rxFromGlobal) {
            seen->lastHeardViaGlobal = gch::markViaGlobal(millis(), seen->lastRadioHeardMs);
        }
    }
#if GLOBAL_CHANNEL_ENABLED
    // Before the packet's own handling, so a join line lands above the first
    // text of a newcomer. NodeInfo goes after its name is stored (below).
    if (s_rxFromGlobal && pkt.decrypted && pkt.portnum != NODEINFO_APP) {
        globalJoinNote(pkt.hdr.from, knownBeforeGlobal,
                       pkt.portnum == TEXT_MESSAGE_APP ? gch::JoinKind::Text
                                                       : gch::JoinKind::Other);
    }
#endif
    // After the update above, which creates the entry for a first contact.
    if (sig.markSigner) Nodes.markSigner(pkt.hdr.from);
    maybeRequestUnknownNodeInfo(pkt);
    core::emitPacket(pkt);

    // Managed flood: relay new traffic onward before handling it locally. Held
    // while a preset scan has the radio parked: relaying there makes this node a
    // router on a mesh it is visiting for five minutes, and a downlinked MQTT
    // packet relayed from that perch puts one mesh's traffic on another's air.
    // Global traffic is neither: it must never reach LoRa.
    if (!s_rxFromGlobal) {
        chatServerTryDiscovery(pkt);
        if (!discoveryRadioParked()) maybeRebroadcastPacket(pkt);
    }

    // Native MQTT uplink: mirror packets heard on a known, named, uplink-enabled
    // channel up to the broker. Never re-publish packets that arrived via MQTT
    // (via_mqtt flag) — that would form an MQTT→RF→MQTT loop with downlink.
    // Nor packets heard while a preset scan has the radio parked on a foreign
    // mesh: they are not this node's mesh to mirror, and channel 0 is wearing
    // the scanned preset's name for the duration, so they would be published
    // under a channel_id this node does not normally speak on.
    if (s_rxFromGlobal) {
        // Never uplinked to the configured broker.
    } else if (pkt.chanIdx >= 0 && pkt.chanIdx < MESH_CHANNELS &&
        !(pkt.hdr.flags & 0x10) &&
        !discoveryRadioParked() &&
        CHANNEL_KEYS[pkt.chanIdx].name[0] &&
        CHANNEL_KEYS[pkt.chanIdx].uplinkEnabled) {
        mqttBridgePublish(pkt, CHANNEL_KEYS[pkt.chanIdx].name);
    }
    // A PKI DM between two other nodes, relayed here but not ours to read: a
    // gateway publishes it to the PKI topic still end-to-end encrypted, as
    // upstream does (meshtastic/firmware#12110), so DMs between nodes this
    // gateway bridges reach the broker. Same gates as above, plus the channel
    // hash 0 that marks PKI, a unicast neither to nor from us, and room for the
    // tag and nonce. Only with encrypted uplink: there is no plaintext to send
    // a JSON/decoded consumer. isDuplicate() above already let only the first
    // copy through.
    else if (pkt.hdr.channel == 0 && !pkt.decrypted
             && pkt.hdr.to != 0xFFFFFFFF && pkt.hdr.to != s_myNodeId
             && pkt.hdr.from != s_myNodeId && s_myNodeId != 0
             && !(pkt.hdr.flags & 0x10)
             && !discoveryRadioParked()
             && s_cfg.mqttEnabled && s_cfg.mqttEncryption
             && pkt.rawLen > 12) {
        mqttBridgePublish(pkt, "PKI");
    }

    bool wantsAck = ((pkt.hdr.flags & (1 << 3)) != 0);
    bool addressedToMe = (pkt.hdr.to == s_myNodeId)
                      || (pkt.hasDataDest && pkt.dataDest == s_myNodeId);

    int chanIdx = (pkt.chanIdx >= 0 && pkt.chanIdx < MESH_CHANNELS) ? pkt.chanIdx : 0;
#if GLOBAL_CHANNEL_ENABLED
    if (pkt.chanIdx == CHAN_GLOBAL) chanIdx = CHAN_GLOBAL;
#endif
    if (!pkt.decrypted) {
        appendLiveRxEncrypted(pkt);

        // As 2.8.4 answers (routing_nak.h): 35 when we hold no key for the
        // sender, 6 when the one we hold did not open it, nothing for a
        // channel frame we lack the key for.
        const bool pkiToUs = pkt.hdr.channel == 0 && pkt.hdr.to == s_myNodeId
                          && pkt.hdr.from != s_myNodeId && pkt.rawLen > 12;
        const NodeEntry *sender = Nodes.find(pkt.hdr.from);
        const uint32_t err = undecodableNakReason(wantsAck, pkiToUs, sender && sender->hasPubKey,
                                                  lic::active());
        if (err != NAK_NONE) {
            (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, err);
            // Older senders (2.8.0-2.8.3) ignore the 35: ask for their key too.
            if (err == NAK_PKI_UNKNOWN_PUBKEY) sendOurNodeInfoTo(pkt.hdr.from, true);
        }
        return false;
    }

    switch (pkt.portnum) {
        case TEXT_MESSAGE_APP: {
            char textBuf[MESH_TEXT_MAX_LEN + 1];
            size_t copy = utf8util::copyTruncateBytes(
                textBuf,
                sizeof(textBuf),
                pkt.payload,
                pkt.payloadLen);
            for (size_t i = 0; i < copy; i++) {
                if (textBuf[i] == '\r' || textBuf[i] == '\n') textBuf[i] = ' ';
            }

            if (textBuf[0]) {
                const bool viaMqtt = (pkt.hdr.flags & 0x10) != 0;
                noteMsgRxInfo(pkt);   // for Message Info (message actions)
                bool isDirectToMe = (pkt.hdr.to == s_myNodeId)
                                 || (pkt.hasDataDest && pkt.dataDest == s_myNodeId);

                // A broadcast may be the text half of a legacy-split beacon.
                // Checked before the ignore test and before any display work,
                // because this only annotates the stored offer -- the message
                // itself carries on to the chat exactly as it would have.
                // Direct messages are excluded: a beacon is always a broadcast.
                if (!isDirectToMe && s_cfg.meshBeaconListen && !s_rxFromGlobal) {
                    beaconOfferPairSplitText(pkt.hdr.from, chanIdx, textBuf);
                    core::emitBeaconText(pkt.hdr.from, chanIdx, textBuf);
                }

                // Suppress chat/DM display for user-ignored senders. We still
                // ACK direct-to-me messages so the sender's radio stops
                // retrying, and NodeDB/Live traffic summaries still get the
                // update via the callers above and appendLiveRxSummary below.
                if (Ignored.contains(pkt.hdr.from)) {
                    if (wantsAck && isDirectToMe) {
                        (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, 0);
                    }
                    appendLiveRxSummary(pkt, chanIdx, "T");
                    return false;
                }

                // Filing it, showing it and the alert are the front ends'.
                {
                    core::TextMessage ev{};
                    ev.packetId = pkt.hdr.id;
                    ev.from     = pkt.hdr.from;
                    ev.to       = pkt.hdr.to;
                    ev.chanIdx  = chanIdx;
                    ev.direct   = isDirectToMe;
                    ev.via      = viaMqtt ? core::Transport::Mqtt : core::Transport::Radio;
                    ev.epoch    = core::wallEpochNow();
                    ev.replyId  = pkt.env.replyId;
                    ev.emoji    = pkt.env.emoji;
                    ev.rssi     = pkt.rssi;
                    ev.snr      = pkt.snr;
                    ev.text     = textBuf;
                    core::emitTextMessage(ev);
                }

                if (wantsAck && isDirectToMe) {
                    (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, 0);
                }

                appendLiveRxSummary(pkt, chanIdx, "T");
                return false;
            }
            return false;
        }

        case kCsPortnum:
            chatServerHandleRx(pkt);
            appendLiveRxSummary(pkt, chanIdx, "C");
            return false;

        case STORE_FORWARD_APP:
            // Meshtastic Store & Forward is no longer a client here (replaced by
            // the camillia chat server); its traffic stays visible in Live.
            appendLiveRxSummary(pkt, chanIdx, "F");
            return false;

        case ROUTING_APP: {
            if (!pkt.requestId) return false;

            uint32_t errorReason = 0;
            const uint8_t *routeReplyPayload = nullptr;
            size_t routeReplyLen = 0;
            size_t i = 0;
            while (i < pkt.payloadLen) {
                uint64_t tag = 0;
                i = pbReadVarint(pkt.payload, pkt.payloadLen, i, tag);
                if (!i) break;

                uint32_t field = (uint32_t)(tag >> 3);
                uint32_t wt = (uint32_t)(tag & 7);
                if (wt == 0) {
                    uint64_t v = 0;
                    i = pbReadVarint(pkt.payload, pkt.payloadLen, i, v);
                    if (!i) break;
                    if (field == 3) {
                        errorReason = (uint32_t)v;
                    }
                } else if (wt == 2) {
                    uint64_t sz = 0;
                    size_t j = pbReadVarint(pkt.payload, pkt.payloadLen, i, sz);
                    if (!j) break;
                    if (sz > pkt.payloadLen - j) break;
                    if (field == 2) {
                        routeReplyPayload = pkt.payload + j;
                        routeReplyLen = (size_t)sz;
                    }
                    i = j + (size_t)sz;
                } else if (wt == 5) {
                    if (i + 4 > pkt.payloadLen) break;
                    i += 4;
                } else if (wt == 1) {
                    if (i + 8 > pkt.payloadLen) break;
                    i += 8;
                } else {
                    break;
                }
            }

            const bool isAck = (errorReason == 0);
            bool nakFromAddressee = false;
            const bool dmRoutingMatched = DMs.handleRoutingResult(pkt.hdr.from, pkt.requestId, errorReason,
                                                                  &nakFromAddressee);
            // The node we DMed holds no key for us (2.8.4 answers 35): send it
            // our NodeInfo so the next DM decrypts, as upstream's sender does.
            if (dmRoutingMatched && nakFromAddressee && errorReason == NAK_PKI_UNKNOWN_PUBKEY) {
                debugLogMessages("[dm] NAK PKI_UNKNOWN_PUBKEY from !%08lx -> sending our NodeInfo\n",
                                 (unsigned long)pkt.hdr.from);
                sendOurNodeInfoTo(pkt.hdr.from, false);
            }
            // Routing.ack_proof (Meshtastic 2.8.1). Only for an answer to one of
            // our DMs, from the node it went to -- a nak from a relay is not a
            // receipt -- and advisory, as upstream's is: the verdict is logged,
            // and the ack counts the same either way.
            if (dmRoutingMatched) noteAckProof(pkt);

            // Both managers retire the pending record on the first match, so
            // further ACKs for the same message (other nodes, a relay and then
            // the addressee) match nothing.
            bool chanMatched = false;
            if (isAck) {
                chanMatched = Channels.setAckStateFrom(pkt.requestId, pkt.hdr.from);
            } else {
                Channels.setAckState(pkt.requestId, DisplayLine::NAKED);
            }

            core::RoutingResult rr{};
            rr.from          = pkt.hdr.from;
            rr.requestId     = pkt.requestId;
            rr.errorReason   = errorReason;
            rr.routeReply    = routeReplyPayload;
            rr.routeReplyLen = routeReplyLen;
            rr.viaMqtt       = (pkt.hdr.flags & 0x10) != 0;
            rr.dmMatched     = dmRoutingMatched;
            rr.chanMatched   = chanMatched;
            core::emitRouting(rr);

            appendLiveRxSummary(pkt, chanIdx, isAck ? "A" : "K");
            return true;
        }

        case NODEINFO_APP: {
            UserInfo u = {};
            if (decodeUser(pkt.payload, pkt.payloadLen, u)) {
                if (!s_rxFromGlobal && !lic::acceptNodeInfo(lic::active(), u.isLicensed)) {
                    if (lic::active()) {
                        // Normally caught before the node update and relay;
                        // kept so no path stores, replies to or acks one.
                        licHandleNodeInfoMismatch(pkt, u.isLicensed);
                        return false;
                    }
                    // Not licensed: a licensed peer's NodeInfo is not stored.
                    // Its status alone is kept on a record the packet made.
                    s_licNodeInfoMismatch++;
                    if (NodeEntry *e = Nodes.find(pkt.hdr.from)) {
                        e->isLicensed = u.isLicensed;
                        e->licensedKnown = true;
                    }
                    debugLogMessages("[lic] NodeInfo mismatch from=%08lx (is_licensed=%d)\n",
                                     (unsigned long)pkt.hdr.from, (int)u.isLicensed);
                } else {
                    // Balanced/Strict: an unsigned NodeInfo may not rename or
                    // re-role a node that has signed before. The rest of it is
                    // still taken; the name and role stay as they were.
                    NodeEntry *known = Nodes.find(pkt.hdr.from);
                    if (known && sigRefusesUnsignedIdentity(s_cfg.packetSigPolicy,
                                                            pkt.env.hasSignature,
                                                            known->hasPubKey && known->xeddsaVerified,
                                                            packetOnAeadChannel(pkt))) {
                        const bool renames =
                            (u.longName[0] && known->longName[0]
                             && strncmp(u.longName, known->longName, sizeof(known->longName) - 1) != 0)
                            || (u.shortName[0] && known->shortName[0]
                                && strncmp(u.shortName, known->shortName, sizeof(known->shortName) - 1) != 0);
                        const bool reroles = known->hasRole && u.role != known->role;
                        if (renames || reroles) {
                            core::emitIdentityRefused(pkt.hdr.from, u);
                            utf8util::copyTruncate(u.longName, sizeof(u.longName), known->longName);
                            utf8util::copyTruncate(u.shortName, sizeof(u.shortName), known->shortName);
                            if (known->hasRole) u.role = known->role;
                        }
                    }
                    if (Nodes.updateUser(pkt.hdr.from, u)) {
                        // Key pinned on first use; a different one only raises a
                        // conflict for the user (NodeDB::updateUser).
                        core::emitKeyConflict(pkt.hdr.from);
                    }
                }
            }
#if GLOBAL_CHANNEL_ENABLED
            if (s_rxFromGlobal) globalJoinNote(pkt.hdr.from, knownBeforeGlobal, gch::JoinKind::NodeInfo);
#endif
            // Answer a discovery ping. Discovery is symmetric: we sweep the mesh
            // with want_response, so we owe other nodes the same answer.
            //
            // Throttled per requester off lastSentInfoMs. Meshtastic suppresses
            // for 12 h (NodeInfoModule.cpp:15-21); we use 1 h deliberately —
            // our node table is much smaller and evicts faster, so a peer that
            // fell out of it and came back should not wait half a day to be
            // seen again. The unicast reply also skips sendNodeInfo()'s 15 s
            // broadcast window, so this throttle is the only thing bounding it.
            if (pkt.wantResponse && (s_rxFromGlobal || Radio.isReady()) && s_myNodeId != 0
                && !announceHeldForOnboarding()
                && pkt.hdr.from != 0 && pkt.hdr.from != s_myNodeId) {
                NodeEntry *requester = Nodes.find(pkt.hdr.from);
                const uint32_t now = millis();
                const bool throttled = requester && requester->lastSentInfoMs != 0
                    && (uint32_t)(now - requester->lastSentInfoMs) < kNodeInfoReplyThrottleMs;
                if (!throttled) {
                    // want_response false on the reply: theirs was the question,
                    // and answering a question with one is how a ping-pong starts.
                    const bool ok = s_rxFromGlobal
                        ? Channels.sendGlobalNodeInfo(s_myNodeId, s_cfg.nodeLong, s_cfg.nodeShort,
                                                      pkt.hdr.from, /*wantResponse=*/false)
                        : Channels.sendNodeInfo(s_myNodeId,
                                                s_cfg.nodeLong,
                                                s_cfg.nodeShort,
                                                pkt.hdr.from,
                                                /*wantResponse=*/false,
                                                s_cfg.okToMqtt);
                    if (ok && requester) requester->lastSentInfoMs = now;
                }
            }
            if (wantsAck && addressedToMe) {
                (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, 0);
            }
            appendLiveRxSummary(pkt, chanIdx, "N");
            return false;
        }

#if HAS_ADMIN_TERMINAL
        case ADMIN_APP: {
            // Client only: we administer other nodes and do not serve the other
            // half, so the only admin traffic we act on is a reply to something
            // we sent. Anything else is somebody else's conversation passing
            // through -- relayed by the rebroadcast path, ignored here.
            //
            // RF needs nothing extra: handleRx() already PKI-decrypts a
            // hdr.channel == 0 packet from a known key and fills in requestId.
            // Only a PKI reply: the request id and `from` are cleartext, and a
            // channel-key packet can claim any sender. Whether it is from the
            // node that was asked is for the front end to judge.
            if (pkt.requestId && addressedToMe && pkt.chanIdx == -2) {
                core::emitAdminReply(pkt);
            }
            if (addressedToMe && pkt.requestId == 0 && (wantsAck || pkt.wantResponse)) {
                // A request: nobody administers this node over the mesh, so
                // refuse it as stock does (upstream #12225) rather than ACK a
                // write we never applied. PKI-sent: the sender's key is not an
                // admin key here (ADMIN_PUBLIC_KEY_UNAUTHORIZED); otherwise
                // NOT_AUTHORIZED.
                (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, pkt.chanIdx == -2 ? 37u : 33u);
            } else if (wantsAck && addressedToMe) {
                (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, 0);
            }
            appendLiveRxSummary(pkt, chanIdx, "A");
            return false;
        }
#endif

        case POSITION_APP: {
            PositionInfo p = {};
            if (decodePosition(pkt.payload, pkt.payloadLen, p)) {
                Nodes.updatePosition(pkt.hdr.from, p);
            }
            if (wantsAck && addressedToMe) {
                (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, 0);
            }
            appendLiveRxSummary(pkt, chanIdx, "P");
            return false;
        }

        case TELEMETRY_APP: {
            TelemetryInfo t = {};
            if (decodeTelemetry(pkt.payload, pkt.payloadLen, t) && t.valid) {   // empty = a request
                Nodes.updateTelemetry(pkt.hdr.from, t);
                core::emitTelemetry(pkt.hdr.from, t);
            }
            if (wantsAck && addressedToMe) {
                (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, 0);
            }
            appendLiveRxSummary(pkt, chanIdx, "E");
            return false;
        }

        case NEIGHBORINFO_APP: {
            NeighborInfoPayload n = {};
            if (decodeNeighborInfo(pkt.payload, pkt.payloadLen, n)) {
#if FEATURE_DISCOVERY
                // The only view we get of links that do not touch us, and so of
                // nodes we have heard about but never heard from. Discovery is
                // built on it; nothing else consumes it, which is why storing it
                // goes away with Discovery rather than costing RAM for nothing.
                Nodes.updateNeighbors(pkt.hdr.from, n, (pkt.hdr.flags & 0x10) != 0);
#endif
                debugLogMessages("[neighborinfo] from=!%08lx node=!%08lx neighbors=%u interval=%lus\n",
                                 (unsigned long)pkt.hdr.from,
                                 (unsigned long)n.nodeId,
                                 (unsigned)n.neighborCount,
                                 (unsigned long)n.nodeBroadcastIntervalS);
            }
            if (wantsAck && addressedToMe) {
                (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, 0);
            }
            appendLiveRxSummary(pkt, chanIdx, "G");
            return false;
        }

        case MESH_BEACON_APP: {
            // Off by default and gated here rather than at the display: with the
            // setting off nothing is decoded, cached or shown. The live-feed tag
            // below still fires — Live is a traffic monitor, and a packet that
            // arrived did arrive.
            MeshBeaconPayload b = {};
            // A beacon offers a LoRa channel; one from the internet offers
            // nothing this radio can hear.
            if (s_cfg.meshBeaconListen && !s_rxFromGlobal
                && decodeMeshBeacon(pkt.payload, pkt.payloadLen, b)) {
                beaconOfferStore(pkt, b, chanIdx);
                core::emitBeacon(pkt, b, chanIdx);
                debugLogMessages("[beacon] from=!%08lx msg=\"%.40s\" chan=%s preset=%u region=%u\n",
                                 (unsigned long)pkt.hdr.from, b.message,
                                 b.hasOfferChannel ? b.offerChannelName : "-",
                                 (unsigned)b.offerPreset, (unsigned)b.offerRegion);
            }
            if (wantsAck && addressedToMe) {
                (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, 0);
            }
            appendLiveRxSummary(pkt, chanIdx, "B");
            return false;
        }

        case TRACEROUTE_APP: {
            // want_response marks the outbound half of a traceroute; anything
            // else on this port is somebody's reply, including the one our own
            // progress modal is waiting for.
            // Not answered over Global: there is no route to trace there.
            const bool isRequestToUs = addressedToMe && pkt.wantResponse && !s_rxFromGlobal;
            if (isRequestToUs) {
                (void)sendTracerouteReply(pkt.hdr.from, pkt.hdr.id,
                                          pkt.payload, pkt.payloadLen, chanIdx,
                                          pkt.snr);
            } else if (!(addressedToMe && pkt.wantResponse)) {
                core::emitTracerouteReply(pkt);
            }
            if (wantsAck && addressedToMe) {
                (void)sendRoutingResult(pkt.hdr.from, pkt.hdr.id, 0);
            }
            appendLiveRxSummary(pkt, chanIdx, "R");
            return false;
        }

        default:
            return false;
    }
}

bool pollMeshRx() {
    bool changed = false;
    MeshPacket pkt;
    while (Radio.pollRx(pkt)) {
        s_rxFromRadio = true;
        changed = processMeshPacket(pkt) || changed;
        s_rxFromRadio = false;
    }

    if (Channels.expireAcks()) {
        changed = true;
    }
    // DMs are transmitted straight from DmMgr and never enter ChannelMgr's
    // pending table, so they need their own sweep or they never time out at all.
    if (DMs.expireAcks()) {
        changed = true;
    }

    return changed;
}

// Set by the MQTT downlink inject when a packet changed an ack state; taken by
// the loop so the same refresh path as RX packets runs this iteration.
static bool s_mqttDownlinkDirty = false;

bool mqttDownlinkTakeDirty() {
    const bool d = s_mqttDownlinkDirty;
    s_mqttDownlinkDirty = false;
    return d;
}

// Downlink sink: a ServiceEnvelope arrived from the broker. Reconstruct a
// received-style packet and run it through the normal RX pipeline so it displays
// and (for router roles) rebroadcasts onto LoRa — gated by the channel's
// downlink flag. Called from mqttBridgeLoop() on the main loop.
//
// plaintext: the envelope's packet carried `decoded` Data rather than
// ciphertext, as stock nodes publish with MQTT encryption off. Such a packet is
// encrypted here with the named channel's key and stamped with its hash, so from
// there on it is the encrypted form and takes the same path — decrypt, dedup
// against the RF and encrypted-MQTT copies, and a relay that has on-air bytes
// to send. Upstream does the same, re-encrypting on its way back to LoRa.
void mqttDownlinkInject(const MeshHdr &hdrIn, const uint8_t *cipherIn,
                        size_t cipherLen, bool plaintext, const char *chanName) {
    MeshHdr hdr = hdrIn;
    const uint8_t *cipher = cipherIn;
    // Nothing from the broker enters the RX pipeline while a preset scan has the
    // radio parked on another preset. The bridge keeps its session — dropping a
    // downlink costs one packet, where dropping the session costs a reconnect —
    // but an injected packet updates the node table, feeds Discovery's neighbor
    // graph and is a candidate for rebroadcast, all of it attributed to a window
    // that is supposed to describe five minutes of one foreign preset's air.
    if (discoveryRadioParked()) return;

    // Licensed: third-party traffic from the internet is not this station's
    // transmission, so nothing from the broker enters the RX (and relay) path.
    if (lic::active()) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            Serial.println("[mqtt] downlink drop: licensed mode refuses MQTT downlink");
        }
        return;
    }

    // Loop guard: ignore our own packets echoed back by the broker. The dedup
    // check (against RF-heard copies and duplicate MQTT copies) is left to
    // processMeshPacket() below — isDuplicate() records as a side effect, so
    // calling it here would make that check drop the packet.
    if (s_myNodeId != 0 && hdr.from == s_myNodeId) {
        Serial.println("[mqtt] downlink drop: own packet echoed back");
        return;
    }

    // PKI traffic rides a pseudo-channel named "PKI" at <root>/2/e/PKI/<gateway>,
    // with ServiceEnvelope.channel_id = "PKI". It resolves against no local
    // channel and its hdr.channel is 0 -- which is the PKI marker itself -- so
    // the two rules below would drop every one of these. Narrowed to packets
    // addressed to us, which is upstream's own isToUs rule for this topic.
    //
    // Deliberate side effect: PKI direct messages over MQTT start working. They
    // were silently discarded by these same two lines, not by anything that
    // meant to reject them.
    const bool isPkiEnvelope = chanName && !strcmp(chanName, "PKI");
    if (isPkiEnvelope) {
        // A PKI packet is only ever ciphertext; there is no key to check a
        // "decoded" one against, so it would be an unauthenticated DM.
        if (plaintext) {
            Serial.println("[mqtt] downlink drop: decoded packet on PKI topic");
            return;
        }
        if (s_myNodeId == 0 || hdr.to != s_myNodeId) {
            Serial.println("[mqtt] downlink drop: PKI packet not addressed to us");
            return;
        }
        Serial.printf("[mqtt] downlink inject: PKI from=%08lx\n",
                      (unsigned long)hdr.from);
        MeshPacket pkt;
        memset(&pkt, 0, sizeof(pkt));
        pkt.hdr = hdr;
        pkt.rxMs = millis();
        pkt.chanIdx = -1;
        pkt.decrypted = false;
        if (cipherLen > 0 && cipherLen <= sizeof(pkt.rawCipher)) {
            memcpy(pkt.rawCipher, cipher, cipherLen);
            pkt.rawLen = cipherLen;
        }
        // Decryption is handleRx()'s job: it already does the PKI path for a
        // hdr.channel == 0 packet from a node whose key we hold, which is
        // exactly this. Handing it the ciphertext keeps one implementation.
        processMeshPacket(pkt);
        return;
    }

    // Resolve the channel by name; require it to exist locally with downlink on.
    int idx = -1;
    for (int i = 0; i < MESH_CHANNELS; i++) {
        if (CHANNEL_KEYS[i].name[0] && chanName &&
            strcmp(CHANNEL_KEYS[i].name, chanName) == 0) { idx = i; break; }
    }
    if (idx < 0) {
        Serial.printf("[mqtt] downlink drop: no local channel named '%s'\n",
                      chanName ? chanName : "(null)");
        return;
    }
    if (!CHANNEL_KEYS[idx].downlinkEnabled) {
        Serial.printf("[mqtt] downlink drop: channel '%s' has downlink disabled\n",
                      CHANNEL_KEYS[idx].name);
        return;
    }

    uint8_t sealed[sizeof(((MeshPacket *)nullptr)->rawCipher)];
    if (plaintext) {
        uint32_t port = 0, reqId = 0; bool wantResp = false;
        const uint8_t *pay = nullptr; size_t payLen = 0;
        if (cipherLen == 0 || cipherLen > sizeof(sealed) ||
            !decodeData(cipher, cipherLen, port, pay, payLen, reqId, wantResp)) {
            Serial.printf("[mqtt] downlink drop: malformed decoded packet on '%s'\n",
                          CHANNEL_KEYS[idx].name);
            return;
        }
        // Upstream's rule: anyone on the broker can write a decoded packet, and
        // nothing in it proves who sent it, so it never reaches admin handling.
        if (port == ADMIN_APP) {
            Serial.printf("[mqtt] downlink drop: decoded ADMIN packet from=%08lx\n",
                          (unsigned long)hdr.from);
            return;
        }
        // Sealed the way the channel is: AES-CCM with its tag on an AEAD
        // channel, so decryptPacket() and every node we relay it to can open it
        // under the hash set below. Never signed here: our own packets were
        // dropped above, and the signer only signs as us.
        const size_t sealedLen = encryptChannelPayload(CHANNEL_KEYS[idx], hdr.id, hdr.from, hdr.to,
                                                       cipher, cipherLen, sealed, sizeof(sealed));
        if (sealedLen == 0) {
            Serial.println("[mqtt] downlink drop: could not encrypt decoded packet");
            return;
        }
        cipher = sealed;
        cipherLen = sealedLen;
        // A decoded packet's channel field is the sender's channel index, not
        // the on-air hash decryptPacket() and the relay need.
        hdr.channel = CHANNEL_KEYS[idx].hash;
    }

    Serial.printf("[mqtt] downlink inject: channel='%s' from=%08lx%s\n",
                  CHANNEL_KEYS[idx].name, (unsigned long)hdr.from,
                  plaintext ? " (decoded)" : "");

    // Reconstruct the decoded packet the same way MeshRadio::pollRx() does, then
    // hand it to the shared RX handler (decrypt/display + rebroadcast).
    MeshPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr      = hdr;               // via_mqtt already forced on by the decoder
    pkt.rxMs     = millis();
    pkt.chanIdx  = -1;
    pkt.decrypted = false;
    if (cipherLen > 0 && cipherLen <= sizeof(pkt.rawCipher) && hdr.channel != 0) {
        memcpy(pkt.rawCipher, cipher, cipherLen);
        pkt.rawLen = cipherLen;
        uint8_t plain[256];
        size_t plainLen = 0;
        pkt.chanIdx = decryptPacket(pkt.hdr, cipher, plain, cipherLen, plainLen);
        pkt.decrypted = (pkt.chanIdx >= 0);
        if (pkt.decrypted) {
            const uint8_t *payPtr; size_t payLen;
            decodeData(plain, plainLen, pkt.portnum, payPtr, payLen,
                       pkt.requestId, pkt.wantResponse,
                       &pkt.dataDest, &pkt.hasDataDest,
                       &pkt.dataSource, &pkt.hasDataSource,
                       &pkt.env);
            if (payPtr && payLen <= sizeof(pkt.payload)) {
                memcpy(pkt.payload, payPtr, payLen);
                pkt.payloadLen = payLen;
            }
        }
    }

    if (processMeshPacket(pkt)) s_mqttDownlinkDirty = true;
}

// Global connection sink (mqttGlobalSetInject()): a ServiceEnvelope from the
// internet-only Global channel. Decrypted with the Global key alone, never by
// name against the mesh slots, then run through processMeshPacket() for dedup,
// the node list and display, with s_rxFromGlobal keeping it off the radio and
// the configured broker. PKI envelopes addressed to us take the same PKI path
// as one from the configured broker.
void globalDownlinkInject(const MeshHdr &hdr, const uint8_t *cipher, size_t cipherLen,
                          bool plaintext, const char *chanName) {
#if GLOBAL_CHANNEL_ENABLED
    if (s_myNodeId == 0) return;
    if (discoveryRadioParked()) return;   // as mqttDownlinkInject(): the node table is the scan's
    const gch::Envelope kind = gch::classifyEnvelope(chanName, hdr.to, s_myNodeId, hdr.from,
                                                     !plaintext);
    if (kind == gch::Envelope::Drop) return;

    MeshPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr = hdr;
    pkt.rxMs = millis();
    pkt.chanIdx = -1;
    if (cipherLen == 0 || cipherLen > sizeof(pkt.rawCipher)) return;
    memcpy(pkt.rawCipher, cipher, cipherLen);
    pkt.rawLen = cipherLen;

    if (kind == gch::Envelope::PkiToUs) {
        // Licensed mode does not decrypt PKI (processMeshPacket()), and its
        // DMs stay on LoRa (gch::dmRoute()).
        if (lic::active() || hdr.channel != 0) return;
    } else {
        const ChannelKey &ck = globalChannelKey();
        if (hdr.channel != ck.hash) return;
        uint8_t plain[256];
        size_t plainLen = 0;
        if (!decryptChannelPayload(ck, hdr, cipher, cipherLen, plain, plainLen)) return;
        const uint8_t *payPtr = nullptr;
        size_t payLen = 0;
        decodeData(plain, plainLen, pkt.portnum, payPtr, payLen,
                   pkt.requestId, pkt.wantResponse,
                   &pkt.dataDest, &pkt.hasDataDest,
                   &pkt.dataSource, &pkt.hasDataSource,
                   &pkt.env);
        if (!payPtr || payLen > sizeof(pkt.payload)) return;
        // Admin over a shared key proves nothing about the sender.
        if (pkt.portnum == ADMIN_APP) return;
        memcpy(pkt.payload, payPtr, payLen);
        pkt.payloadLen = payLen;
        pkt.decrypted = true;
        pkt.chanIdx = CHAN_GLOBAL;
    }

    s_rxFromGlobal = true;
    const bool changed = processMeshPacket(pkt);
    s_rxFromGlobal = false;
    if (changed) s_mqttDownlinkDirty = true;
#else
    (void)hdr; (void)cipher; (void)cipherLen; (void)plaintext; (void)chanName;
#endif
}
