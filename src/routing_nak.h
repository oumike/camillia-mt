// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// How Meshtastic 2.8.4 answers a want_ack DM addressed to us that would not
// decrypt (meshtastic/firmware#12612, #12637). Header-only and free of Arduino
// so it can be tested on the host (tests/test_routing_nak.cpp).
#include <stdint.h>

enum : uint32_t {
    NAK_NONE               = 0,    // no answer (Routing error 0 is an ACK, never sent here)
    NAK_NO_CHANNEL         = 6,
    NAK_PKI_UNKNOWN_PUBKEY = 35,
};

// pkiToUs: channel 0, unicast to us, longer than the PKI overhead. haveKey: we
// hold a public key for the sender. A 35 makes a 2.8.4 sender send us its
// NodeInfo; a 6 tells it the key one side holds is stale. An undecodable
// channel frame gets nothing: a node without the channel should not answer.
inline uint32_t undecodableNakReason(bool wantAck, bool pkiToUs, bool haveKey, bool licensed) {
    if (!wantAck || !pkiToUs) return NAK_NONE;
    if (!haveKey) return NAK_PKI_UNKNOWN_PUBKEY;
    return licensed ? NAK_NONE : NAK_NO_CHANNEL;
}
