// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// MeshBeacon offers (port 37), owned by the core (issue #180). Beacons from
// other meshes: a node over there retuned its radio to our config long enough
// to say "there is a mesh on this channel/preset/region". The core keeps the
// last few while beacon listening is on (mesh_rx.cpp), and a front end shows
// them; nothing acts on one. Sending our own is beacon_broadcast.h's.
//
// The list is the core thread's, read and cleared in place: a front end clears
// it by setting s_beaconOfferCount to 0, and bumps s_beaconOfferSeq when it
// wants that seen as a change.
#include <stdint.h>

struct MeshPacket;
struct MeshBeaconPayload;

// Eight senders, because the whole point of the Beacons screen is that these
// arrive minutes or hours apart and a short list quietly loses the one you were
// waiting for. Cardputer keeps the original four: an entry is ~160 bytes of
// .bss, and first-boot onboarding there has almost none to spare.
#if defined(DEVICE_CARDPUTER_LORA_HAT)
static constexpr int kBeaconOfferMax = 4;
#else
static constexpr int kBeaconOfferMax = 8;
#endif

struct BeaconOffer {
    uint32_t sender;
    uint32_t rxMs;              // millis() of the most recent one from this sender
    uint32_t firstMs;           // millis() of the first, for the repeat interval
    uint16_t hits;              // how many we have heard from this sender
    float    snr;
    float    rssi;
    uint8_t  hops;              // only meaningful when hasHops
    bool     hasHops;
    char     message[101];
    bool     hasChannel;
    char     channelName[16];
    bool     channelHasPsk;
    bool     channelUsesAead;   // an AEAD channel: joining it means turning AEAD on here too
    int      preset;            // our PRESET_* index, or -1 when not offered/unmappable
    char     region[12];        // "" when not offered
    bool     hasSlot;
    uint32_t slot;              // offer_slot, 1-based; only when hasSlot
    int8_t   chanIdx;           // channel it arrived on, for legacy-split pairing
    bool     textPaired;        // message came from a split TEXT_MESSAGE, not the beacon
};

// Newest first: s_beaconOffers[0] is the most recent.
extern BeaconOffer s_beaconOffers[kBeaconOfferMax];
extern int         s_beaconOfferCount;
// Bumped on every stored beacon, so the Beacons screen can tell "same list" from
// "same list, one of them just repeated" without hashing the whole table.
extern uint32_t    s_beaconOfferSeq;

// mesh_rx.cpp's, with beacon listening on: a decoded beacon, and a broadcast
// text that may be a legacy-split beacon's other half.
void beaconOfferStore(const MeshPacket &pkt, const MeshBeaconPayload &b, int chanIdx);
void beaconOfferPairSplitText(uint32_t from, int chanIdx, const char *text);
