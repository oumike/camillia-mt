// SPDX-License-Identifier: GPL-3.0-or-later
// The mesh beacons heard (beacon_offers.h). Moved out of the LVGL build for
// issue #180; it was in src/ui/09_cfg_modals_display.inc and
// src/ui/10_cfg_channels.inc.
#include "beacon_offers.h"
#include <Arduino.h>
#include <string.h>
#include "debug_flags.h"
#include "mesh_channel_plan.h"
#include "mesh_proto.h"
#include "utf8_utils.h"

BeaconOffer s_beaconOffers[kBeaconOfferMax] = {};
int         s_beaconOfferCount = 0;
uint32_t    s_beaconOfferSeq = 0;

// Meshtastic's FLAG_LEGACY_SPLIT sender option splits a beacon in two: a
// MESH_BEACON_APP carrying the offer with no text, then a plain TEXT_MESSAGE_APP
// carrying the text, both on the same channel. The flag lives in the *sender's*
// module config and never travels on air, so there is nothing in the packet to
// key off -- the split is only visible as an offer that arrived without words,
// followed by words that arrived without an offer.
//
// This reunites them: a text from a node whose most recent beacon came in
// text-less, on the same channel and within the window, is stored as that
// beacon's message. The chat row is left alone; the text was broadcast to the
// channel and stays a message like any other. Only the Beacons view gains
// anything, which is why a wrong guess here is cheap.
//
// Deliberately narrow, because this is a heuristic and not a protocol:
//   - only an offer that has no text of its own is ever filled in,
//   - only from the same sender on the same channel,
//   - only within kBeaconSplitPairMs of that beacon,
//   - and only the first such text; a second one does not overwrite it.
static constexpr uint32_t kBeaconSplitPairMs = 30000;

void beaconOfferPairSplitText(uint32_t from, int chanIdx, const char *text) {
    if (!text || !text[0]) return;
    for (int i = 0; i < s_beaconOfferCount; i++) {
        BeaconOffer &o = s_beaconOffers[i];
        if (o.sender != from) continue;
        if (o.chanIdx != (int8_t)chanIdx) return;   // same node, other channel
        if (o.message[0]) return;                   // already has words
        const uint32_t nowMs = millis();
        if ((uint32_t)(nowMs - o.rxMs) > kBeaconSplitPairMs) return;
        utf8util::copyTruncate(o.message, sizeof(o.message), text);
        o.textPaired = true;
        s_beaconOfferSeq++;                          // repaint the Beacons list
        debugLogMessages("[beacon] paired split text from=!%08lx chan=%d \"%.40s\"\n",
                         (unsigned long)from, chanIdx, o.message);
        return;
    }
}

// Newest first, one entry per sender: a beacon repeats on an interval and the
// latest one is the only one worth keeping. The repeat itself is not thrown
// away though — the count and the first-heard stamp survive the overwrite, and
// together they are what lets the screen say how often this sender beacons.
void beaconOfferStore(const MeshPacket &pkt, const MeshBeaconPayload &b, int chanIdx) {
    int slot = -1;
    for (int i = 0; i < s_beaconOfferCount; i++) {
        if (s_beaconOffers[i].sender == pkt.hdr.from) { slot = i; break; }
    }
    const bool repeat = (slot >= 0);
    uint32_t firstMs = repeat ? s_beaconOffers[slot].firstMs : pkt.rxMs;
    uint16_t hits    = repeat ? s_beaconOffers[slot].hits : 0;
    // Carried across the move and memset below. A sender running Meshtastic's
    // FLAG_LEGACY_SPLIT emits the offer and the text as two packets, so a repeat
    // beacon from that node has no message in it -- clearing the slot outright
    // would drop text we had already paired to this offer, and the advert would
    // go blank on the second beacon.
    char prevMessage[sizeof(s_beaconOffers[0].message)] = {};
    if (repeat) {
        utf8util::copyTruncate(prevMessage, sizeof(prevMessage), s_beaconOffers[slot].message);
    }
    const bool prevPaired = repeat && s_beaconOffers[slot].textPaired;
    if (slot < 0) {
        if (s_beaconOfferCount < kBeaconOfferMax) slot = s_beaconOfferCount++;
        else slot = kBeaconOfferMax - 1;          // evict the oldest
    }
    // Move to the front so index 0 is always the most recent.
    for (int i = slot; i > 0; i--) s_beaconOffers[i] = s_beaconOffers[i - 1];
    BeaconOffer &o = s_beaconOffers[0];

    memset(&o, 0, sizeof(o));
    o.sender  = pkt.hdr.from;
    o.rxMs    = pkt.rxMs;
    o.firstMs = firstMs;
    o.chanIdx = (int8_t)chanIdx;
    o.hits    = (hits < 0xFFFFu) ? (uint16_t)(hits + 1) : hits;
    o.snr     = pkt.snr;
    o.rssi    = pkt.rssi;
    // Same derivation the node table uses: without hop_start, "0 hops" is an
    // absent field rather than a direct neighbor.
    {
        const uint8_t hopStart = (uint8_t)((pkt.hdr.flags >> 5) & 0x07);
        const uint8_t hopLimit = (uint8_t)(pkt.hdr.flags & 0x07);
        if (hopStart > 0) {
            o.hops = (hopStart > hopLimit) ? (uint8_t)(hopStart - hopLimit) : 0;
            o.hasHops = true;
        }
    }
    if (b.message[0]) {
        // A combined beacon carries its own text and always wins.
        utf8util::copyTruncate(o.message, sizeof(o.message), b.message);
        o.textPaired = false;
    } else if (prevPaired && prevMessage[0]) {
        // Offer-only repeat from a legacy-split sender: keep the text we paired
        // to the previous one rather than blanking the advert.
        utf8util::copyTruncate(o.message, sizeof(o.message), prevMessage);
        o.textPaired = true;
    }
    o.hasChannel = b.hasOfferChannel;
    if (b.hasOfferChannel) {
        utf8util::copyTruncate(o.channelName, sizeof(o.channelName), b.offerChannelName);
        o.channelHasPsk = (b.offerPskLen > 0);
        o.channelUsesAead = b.offerUsesAead;
    }
    o.preset = b.hasOfferPreset ? presetFromMeshtastic(b.offerPreset) : -1;
    const char *rc = regionCodeFromMeshtastic(b.offerRegion);
    if (rc) utf8util::copyTruncate(o.region, sizeof(o.region), rc);
    o.hasSlot = b.hasOfferSlot;
    o.slot    = b.offerSlot;
    s_beaconOfferSeq++;
}
