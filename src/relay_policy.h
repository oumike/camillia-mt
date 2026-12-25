#pragma once
// Managed-flooding relay policy: which roles relay, how long a relay waits,
// when hearing someone else's copy stands it down, and when a relay keeps the
// hop it would otherwise spend. Mirrors meshtastic/firmware's FloodingRouter,
// RadioInterface (contention windows) and Router::shouldDecrementHopLimit, so
// a Camillia node in a mesh of stock nodes contends for the channel the way
// they do instead of always keying up first.
//
// The model, as upstream has it:
//
//   * A relaying node waits a random number of slots before transmitting. The
//     window grows with the SNR it heard the packet at, so the *weakest*
//     listener -- the one furthest away, whose relay covers the most new
//     ground -- tends to go first, and everyone closer hears that relay and
//     stands down (cancel-on-duplicate). That is what keeps a flood from
//     costing one transmission per node.
//   * The late window starts after every ordinary window has closed. ROUTER_LATE
//     and CLIENT_BASE (for favorites) move a queued relay there instead of
//     cancelling it, so they always relay once, but only after everyone else.
//   * Between two router-type nodes that have each other favorited, a relay
//     does not spend a hop.
//
// Header-only and free of Arduino so it can be tested on the host
// (tests/test_relay_policy.cpp).
#include <stdint.h>

namespace relay {

// Canonical Meshtastic Config.DeviceConfig.Role positions, the ones this
// policy distinguishes. ROUTER and ROUTER_LATE are here because other nodes
// advertise them, not because this firmware offers them.
enum : uint8_t {
    ROLE_CLIENT        = 0,
    ROLE_CLIENT_MUTE   = 1,
    ROLE_ROUTER        = 2,
    ROLE_CLIENT_HIDDEN = 8,
    ROLE_ROUTER_LATE   = 11,
    ROLE_CLIENT_BASE   = 12,
};

// Upstream's contention-window bounds, as powers of two of slots.
static constexpr uint8_t kCwMin = 3;
static constexpr uint8_t kCwMax = 8;

// SNR range the window is mapped across (dB): the floor and ceiling of what
// LoRa reports in practice, upstream's SNR_MIN / SNR_MAX.
static constexpr int32_t kSnrMin = -20;
static constexpr int32_t kSnrMax = 10;

// CLIENT_MUTE does not forward other people's packets. CLIENT_HIDDEN does not
// here either -- a known divergence: upstream's still relays (under local-only
// rebroadcast), and changing it would alter what existing CLIENT_HIDDEN nodes
// do on the mesh.
inline bool roleRebroadcasts(uint8_t role) {
    return role != ROLE_CLIENT_MUTE && role != ROLE_CLIENT_HIDDEN;
}

// The roles upstream treats as infrastructure: they relay favorites without
// spending a hop, get the router NodeInfo limits, and do not go asking unknown
// nodes for their NodeInfo.
inline bool isRouterRole(uint8_t role) {
    return role == ROLE_ROUTER || role == ROLE_ROUTER_LATE || role == ROLE_CLIENT_BASE;
}

// Slot length (ms): one channel-activity scan plus propagation, turnaround and
// MAC time. SX126x and LR11x0/LR2021 scan 4 symbols sub-GHz (+0.5 symbol to
// finish), the 2.4 GHz band 8 plus the SX1280 processing tail. Rounded down to
// whole ms, as upstream's uint32_t return does.
inline uint32_t slotTimeMsec(uint8_t sf, float bwKhz, bool wideLora) {
    if (bwKhz <= 0.0f || sf == 0 || sf > 12) return 0;
    const float symbolMs = (float)(1u << sf) / bwKhz;
    const float macMs = 0.2f + 0.4f + 7.0f;
    if (wideLora) return (uint32_t)((8.0f + (2.0f * sf + 3.0f) / 32.0f) * symbolMs + macMs);
    return (uint32_t)(4.5f * symbolMs + macMs);
}

// Window size (power of two of slots) for an SNR: linear from kCwMin at
// kSnrMin to kCwMax at kSnrMax, as Arduino's integer map() computes it.
// Clamped to the bounds, where upstream's map() extrapolates past them; an SNR
// outside -20..10 is not something an SX126x reports in practice.
inline uint8_t cwSize(float snr) {
    int32_t s = (int32_t)snr;   // map() takes a long: truncation, not rounding
    if (s < kSnrMin) s = kSnrMin;
    if (s > kSnrMax) s = kSnrMax;
    return (uint8_t)((s - kSnrMin) * (kCwMax - kCwMin) / (kSnrMax - kSnrMin) + kCwMin);
}

// The ordinary relay delay. `rnd` is any random 32-bit value; the slot count is
// drawn from [0, 2^cw). Offset past the early window upstream reserves for
// ROUTER (2 * kCwMax slots), which this firmware never uses itself but other
// nodes on the mesh do.
inline uint32_t relayDelayMsec(float snr, uint32_t slotMs, uint32_t rnd) {
    const uint32_t slots = rnd % (1u << cwSize(snr));
    return (2u * kCwMax + slots) * slotMs;
}

// The longest an ordinary relay can wait for this SNR: where the late window
// begins. Upstream's getTxDelayMsecWeightedWorst().
inline uint32_t lateWindowMsec(float snr, uint32_t slotMs) {
    return (2u * kCwMax + (1u << cwSize(snr))) * slotMs;
}

// The early window upstream reserves for ROUTER, which CLIENT_BASE also uses
// for a favorite's packet heard straight from the favorite (upstream #12401):
// [0, 2 * cw) slots, cw being the window's power of two, not its size. A
// favorite that hears only the base needs that relay as its implicit ACK
// before its own retransmissions run out.
inline uint32_t earlyRelayDelayMsec(float snr, uint32_t slotMs, uint32_t rnd) {
    return (rnd % (2u * cwSize(snr))) * slotMs;
}

// A copy that came straight from its sender: hop_limit still equals hop_start,
// and the relay byte is not ours (our own relay echoed back keeps neither).
// Every relayer spends a hop on its first relay, so a relayed copy never
// passes. Legacy packets (hop_start 0) say nothing and do not either.
inline bool heardFromSender(uint8_t hopStart, uint8_t hopLimit, uint8_t relayNode, uint8_t ourRelayByte) {
    return hopStart > 0 && hopLimit == hopStart && relayNode != ourRelayByte;
}

// CLIENT_BASE fill-in serves direct RF *client* favorites (2.8.4,
// meshtastic/firmware#12761). Infrastructure is often favorited at zero hops
// for Zero-Cost Hops and relays on its own; a node heard via MQTT is not an RF
// neighbour at all, and MQTT keeps hop_limit == hop_start so it would pass as
// one.
inline bool favoriteNeedsFillIn(uint8_t role, bool viaMqtt, bool hasHops, uint8_t hops) {
    return !isRouterRole(role) && !viaMqtt && hasHops && hops == 0;
}

// CLIENT_BASE's early (ROUTER-window) relay for a favorite heard straight from
// it, withheld from infrastructure favorites so bases do not dogpile the
// router window (meshtastic/firmware#12761).
inline bool favoriteGetsEarlyRelay(uint8_t senderRole) { return !isRouterRole(senderRole); }

// Meshtastic portnums the duplicate threshold singles out.
static constexpr int32_t kPortTextMessage           = 1;
static constexpr int32_t kPortTextMessageCompressed = 7;

// Above any of these the mesh is too busy for extra repeats (upstream
// RepeatScalingModule's BUSY_* limits).
static constexpr float    kBusyChannelUtilPercent = 10.0f;
static constexpr float    kBusyAirUtilTxPercent   = 4.0f;
static constexpr uint16_t kBusyDirectActiveNodes  = 10;

inline bool meshTooBusy(float channelUtilPercent, float airUtilTxPercent, uint16_t directActiveNodes) {
    return channelUtilPercent > kBusyChannelUtilPercent || airUtilTxPercent > kBusyAirUtilTxPercent ||
           directActiveNodes > kBusyDirectActiveNodes;
}

// How many other nodes' copies of a queued relay must be heard before it is
// cancelled (upstream #10962, RepeatScalingModule::getDupeCancelThreshold).
// Chat has no broadcast ACK or retry, so text tolerates one duplicate. A packet
// we could not decode (`portnum` < 0) is judged by its plaintext header: only a
// flooded DM (unicast, no next hop) gets the extra tolerance. A busy mesh
// cancels on the first duplicate, as before.
inline uint8_t dupeCancelThreshold(int32_t portnum, bool isBroadcast, uint8_t nextHop, bool busy) {
    uint8_t threshold;
    if (portnum >= 0)
        threshold = (portnum == kPortTextMessage || portnum == kPortTextMessageCompressed) ? 2 : 1;
    else
        threshold = (!isBroadcast && nextHop == 0) ? 2 : 1;
    return (threshold > 1 && busy) ? 1 : threshold;
}

// What a relaying node does with a relay it has queued when it hears another
// node's copy of the same packet.
enum class DupeAction : uint8_t {
    Cancel,     // someone nearer the edge already carried it; stand down
    MoveLate,   // relay anyway, after every ordinary window has closed
    Keep,       // relay as scheduled
};

// `favoriteParty`: the packet is from, or (unicast) to, a node we favorited.
// `repeatedByOrigin`: the copy we heard still has hop_start == hop_limit, i.e.
// it is the original sender retransmitting (a lost ACK), not a relay -- which
// says nothing about whether anyone has carried it further.
// `favoriteMayHaveMissed`: a broadcast, and some favorited direct neighbour is
// not provably the node we just heard relay it (upstream #12180's
// favoriteMayHaveMissedBroadcast). A CLIENT_BASE then fills in late instead of
// standing down: the relayer may be out of that favorite's range.
// Cancel is not final: the caller still applies dupeCancelThreshold().
inline DupeAction onDuplicateHeard(uint8_t role, bool favoriteParty, bool repeatedByOrigin,
                                   bool favoriteMayHaveMissed = false) {
    if (repeatedByOrigin) return DupeAction::Keep;
    if (role == ROLE_ROUTER) return DupeAction::Keep;
    if (role == ROLE_ROUTER_LATE) return DupeAction::MoveLate;
    if (role == ROLE_CLIENT_BASE && (favoriteParty || favoriteMayHaveMissed)) return DupeAction::MoveLate;
    return DupeAction::Cancel;
}

// What we know of the node that relayed the copy we are about to relay,
// resolved from the one-byte relay_node field. `unique` is false when no node,
// or more than one, matches that byte: then nothing is known about it.
struct PrevRelay {
    bool    unique;
    bool    favorite;
    bool    hasRole;   // a NodeInfo from it has been heard this boot
    uint8_t role;
};

// Whether relaying spends a hop. False -- keep hop_limit -- only when we are a
// router-type node, this is not the packet's first hop, and the node it came
// through is a favorited router-type node we can name unambiguously. Anything
// less certain spends the hop: preserving one wrongly carries a packet further
// than its sender asked.
inline bool shouldDecrementHopLimit(uint8_t localRole, uint8_t hopStart, uint8_t hopLimit,
                                    const PrevRelay &prev) {
    if (hopStart <= hopLimit) return true;          // first hop always pays
    if (!isRouterRole(localRole)) return true;
    if (!prev.unique || !prev.favorite || !prev.hasRole) return true;
    return !isRouterRole(prev.role);
}

}  // namespace relay
