// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The receive path, owned by the core (issue #180). Packets from the radio and
// the MQTT downlink go through dedupe, PKI decryption, the licensing and
// signature policies, the node list, managed-flood relaying and the MQTT
// uplink, then per-port handling: acks, NodeInfo replies, traceroute answers.
// What a front end shows of it reaches the front end as core events
// (core_events.h). The camillia chat server client lives here as well: the same
// path feeds it, and it files what it fetches the same way.
//
// Everything here runs on the thread running the core -- loop() on the ESP32
// boards.
#include <stddef.h>
#include <stdint.h>
#include "mesh_proto.h"
#include "cs_client.h"   // csc::ScanHit

// Drains the radio's receive queue, then expires overdue acks. True when an ack
// state changed.
bool pollMeshRx();

// The MQTT bridge's downlink sink (mqttBridgeSetInject()): runs a packet from
// the broker through the same receive path.
void mqttDownlinkInject(const MeshHdr &hdr, const uint8_t *cipher, size_t cipherLen,
                        bool plaintext, const char *chanName);
// The Global connection's sink (mqttGlobalSetInject()): Global channel and
// PKI-to-us packets, filed under CHAN_GLOBAL / the DM tab and never relayed.
void globalDownlinkInject(const MeshHdr &hdr, const uint8_t *cipher, size_t cipherLen,
                          bool plaintext, const char *chanName);
// True once after a downlinked packet (either connection) changed an ack state.
bool mqttDownlinkTakeDirty();

// Managed flood: relays wait out a contention window in a queue, and this sends
// at most one whose window has ended.
void servicePendingRebroadcast(uint32_t now);
// Milliseconds until the earliest queued relay is due (0 when one already is),
// or false when nothing is queued.
bool relayNextDueInMs(uint32_t now, uint32_t &outMs);
// Empties the relay queue. Called on both edges of every temporary retune: a
// queued frame is framed for the preset it was heard on.
void dropPendingRebroadcasts();

// Since boot: packets relayed, queued relays cancelled by someone else's copy,
// packets dropped for an unlicensed peer (lic::allowPacket), and NodeInfo not
// stored for an is_licensed mismatch.
extern uint32_t s_rebroadcastCount;
extern uint32_t s_relayStoodDownCount;
extern uint32_t s_licDropUnlicensed;
extern uint32_t s_licNodeInfoMismatch;

// camillia chat server client (cs_client.h): catches up on channel messages
// missed while this node was off or away.
void chatServerService(uint32_t now);
// True for a few seconds after each request: this node cannot hear the reply
// while it transmits, so non-urgent transmissions wait.
bool chatServerHoldsOwnTx(uint32_t now);
bool chatServerCheckNow(const char **why);
// Also puts nodeId at the top of the known list (s_cfg.chatServerKnown).
void chatServerSetManual(uint32_t nodeId);
// Config → Chat Server Node → Find new servers: a 30-second search. False when
// the chat server is off or licensed. Results are taken once, when it ends.
// How many local channels the client watches: the T in a picker's "S of T ch".
int  chatServerChannelCount();
bool chatServerStartScan();
void chatServerCancelScan();
bool chatServerScanActive();
int  chatServerScanSecondsLeft();
bool chatServerTakeScanResults(csc::ScanHit *out, int cap, int *n);
void chatServerSetAutoFind(bool on);
bool chatServerAutoFind();
void chatServerClear();
void chatServerModeChanged();
// "RiCs (manual)" / "RiCs" / "none".
void chatServerLabel(char *out, size_t outLen);

// How a text message reached us: over the air or through an MQTT broker, and
// which node handed it over on the last leg. That is only in the packet header,
// gone once the text is filed, so each text that arrives notes it here, keyed
// by sender and packet id. A ring of recent ones: a message older than the
// ring, or from before this boot, has no entry.
struct MsgRxInfo {
    uint32_t from;
    uint32_t id;
    float    snr;
    float    rssi;
    uint8_t  flags;      // MeshHdr.flags: hop_limit, via_mqtt, hop_start
    uint8_t  relayNode;  // MeshHdr.relay_node: low byte of the last transmitter
};
const MsgRxInfo *findMsgRxInfo(uint32_t from, uint32_t packetId);
