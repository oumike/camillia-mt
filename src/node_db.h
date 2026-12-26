#pragma once
// In-memory + persisted database of known mesh nodes and telemetry/position state.
#include <Arduino.h>
#include "mesh_proto.h"
#include "key_pin.h"
#include "node_name_cache.h"
#include "licensed_mode.h"

struct NodeEntry {
    uint32_t nodeId;          // 0 = empty slot
    char     longName[40];
    char     shortName[5];
    int32_t  latI, lonI;      // degrees * 1e7
    int32_t  alt;             // meters
    float    snr;
    float    battPct;
    float    voltage;
    float    chUtil;
    float    airUtil;
    float    temperatureC;
    float    humidityPct;
    float    pressureHpa;
    uint8_t  hops;            // hop_start - hop_limit of last packet; only meaningful when hasHops
    // Older firmware and MQTT-injected packets arrive with hop_start == 0, which
    // makes the subtraction above yield 0 — indistinguishable from a genuine
    // direct neighbor. Mirrors Meshtastic's has_hops_away: without it, "0 hops"
    // means either "next to us" or "no idea", and Discovery cannot tell them
    // apart. RAM only, like everything below it.
    bool     hasHops;
    uint32_t lastHeardMs;
    // Where this node stood in the recency-ordered id index loaded at boot
    // (0 = most recently heard before the reboot). RAM only, and read only
    // while lastHeardMs is still 0: it is what lets a full table evict the
    // nodes that were already stale before power-off rather than any loaded
    // node at random. See node_evict.h.
    uint16_t staleRank;
    bool     hasPosition;
    bool     hasTelemetry;
    bool     hasDeviceTelemetry;
    bool     hasEnvironmentTelemetry;
    bool     hasName;         // true once a real NODEINFO name has been received
    // The name came back from NodeNameCache on re-entry, not from a NodeInfo
    // heard for this record: the key, hardware model and role are still
    // missing, so the node is still worth asking for its NodeInfo. Cleared by
    // the next NodeInfo. RAM only (the blob flags byte is full), so after a
    // reboot such a node counts as named.
    bool     nameFromCache;
    bool     favorite;        // pinned by user; sorted to top in node and DM lists
    // Config.DeviceConfig.Role from the last NodeInfo heard this boot. RAM only:
    // a node can change role, and an unknown role is the safe reading for the
    // one thing that depends on it (hop preservation, see relay_policy.h).
    uint8_t  role;
    bool     hasRole;
    // User.is_licensed from the last NodeInfo heard this boot. licensedKnown is
    // set by any decoded NodeInfo; a record made from the name cache or from a
    // non-NodeInfo packet leaves it false, so its status reads as unknown. RAM
    // only, like role.
    bool     isLicensed;
    bool     licensedKnown;
    int      chanIdx;         // channel last heard on
    uint8_t  chanHash;        // raw on-air channel hash last heard from this node
    bool     hasChanHash;
    uint8_t  pubKey[32];      // Curve25519 public key from their NODEINFO (field 8)
    bool     hasPubKey;
    bool     pkiNoChannel;    // temporarily suppress PKI DM attempts after NO_CHANNEL(6)
    bool     legacyDmNoChannel; // peer returned NO_CHANNEL for channel-encrypted DM
    // How the most recent packet reached us. RAM only, like the two below: it
    // describes this boot's last sighting, and a value restored from NVS would
    // claim a transport that has not been used since.
    //
    // Note it is the LAST sighting, not "has ever been heard over MQTT". A node
    // that is genuinely on our mesh and also bridged will flip back to false
    // the moment we hear it on the radio again, which is the useful reading:
    // Discovery is asking what is reachable now, not what once was.
    bool     lastHeardViaMqtt;
    // Global channel (src/global_channel.h), RAM only: set when a packet from
    // this node arrives on Global and it has not been heard on our radio for
    // gch::kRadioGraceMs; cleared on any radio sighting. Set means a DM to it
    // goes PKI over the Global connection rather than LoRa.
    bool     lastHeardViaGlobal;
    uint32_t lastRadioHeardMs;  // millis() of the last on-air packet from it (0 = never)
    uint32_t lastSentInfoMs;  // millis() when we last sent our NODEINFO to this node (RAM only)
    uint32_t lastPosMs;       // millis() when we last processed a POSITION packet for this node (RAM only)
    uint32_t lastPersistMs;   // throttles NVS writes for hot update paths
    // Meshtastic 2.8 XEdDSA. Set once a packet from this node carries a
    // signature that verifies against the public key we hold for it (or a
    // signed first-contact NodeInfo checks out): "this node has proved it holds
    // the private key for the key we have". Cleared when that key is replaced.
    // Unlike the fields around it this one is saved (flags bit 7), as upstream
    // keeps its signer bit: it is our own check, not someone's say-so, and the
    // Balanced signature policy relies on it to spot a signer going unsigned.
    bool     xeddsaVerified;

    // ── Wardriving: where WE were when we heard this node ────────────────────
    // Most Meshtastic nodes never broadcast a POSITION packet, so latI/lonI stay
    // empty and the node is useless for mapping. This records our own GPS fix at
    // a sighting instead -- the same convention Wi-Fi wardriving uses for an
    // AP's logged position. It does not claim to be the node's real location.
    //
    // Which sighting wins: a direct one (hop count known and zero, so the RSSI
    // is the node's own transmitter rather than a relay's) beats a relayed one,
    // and between two of the same kind the stronger RSSI wins. Strongest-direct
    // is the best single estimate of where the node actually is; a relayed
    // sighting is kept only until a direct one turns up.
    //
    // Stamped only while wardriving is on (wardriveLogIsEnabled()) and our GPS
    // has a fix, and exported (/nodes.csv, the eviction archive) only while it
    // is on: this is the owner's own position history. Not saved to NVS: it
    // describes this session's drive, not a fact worth carrying across a
    // reboot. 12 bytes per entry, ~3 KB across MAX_NODES.
    int32_t  heardLatI, heardLonI;   // degrees * 1e7
    int16_t  heardRssi;              // dBm of the winning sighting
    bool     hasHeardPosition;
    bool     heardDirect;            // winning sighting was a direct (0-hop) packet
};

#if FEATURE_DISCOVERY
// ── Neighbor reports (topology, RAM only) ────────────────────────────────────
// One node's advertised list of *its* direct neighbors, from a NEIGHBORINFO_APP
// broadcast. This is the only source we have for links that do not touch us,
// and so for nodes we have heard *about* but never heard *from*.
//
// Held in a small side table rather than as fields on NodeEntry: only a handful
// of nodes ever broadcast NeighborInfo, while NodeEntry is allocated MAX_NODES
// (250) times over. Hanging a 10-entry neighbor list off every node record
// would cost ~14 KB of DRAM to hold data for a dozen of them, on boards where
// the heap is already tight enough that web config has an AP-mode lite page.
//
// Never persisted: the graph is stale the moment the mesh moves, and node
// records are already the NVS pressure point (see releaseNvsForSettings()).
struct NeighborReport {
    uint32_t nodeId;                     // reporter; 0 = empty slot
    uint32_t updatedMs;                  // millis() of the last report
    uint32_t intervalS;                  // reporter's advertised broadcast interval
    // How the report reached us: the via_mqtt flag of the packet that carried
    // it. The same reading NodeEntry::lastHeardViaMqtt holds, kept for the same
    // reason — a report that arrived over the broker describes links our radio
    // never heard, and while a preset scan has the radio parked elsewhere it
    // describes a different mesh entirely. Stored rather than dropped at ingest
    // because only Discovery reads these, and it is the thing that knows which
    // question is currently on screen.
    bool     viaMqtt;
    uint8_t  count;
    uint32_t ids[MESH_NEIGHBOR_MAX];
    // Quarter-dB, as Meshtastic puts SNR on the wire. Whole dB would lose a
    // quarter of the resolution the packet actually carried.
    int8_t   snrQ4[MESH_NEIGHBOR_MAX];
};

// Reporters tracked at once. Well past the number of nodes within earshot on a
// normal mesh, and the table evicts the stalest entry rather than dropping new
// reports, so an unusually busy one degrades instead of going blind.
static constexpr int MAX_NEIGHBOR_REPORTS = 24;
#endif  // FEATURE_DISCOVERY

class NodeDB {
public:
    void init();          // zeros RAM, then loads persisted nodes from NVS
    void clearPersisted(); // wipe "nodes" NVS namespace and clear runtime node cache
    // Drop every non-favorited node from RAM and NVS, keeping favorites intact
    // with their names, keys, positions and favorite flag. Returns how many were
    // removed. The counterpart to clearPersisted() for the common case: flush
    // months of stale mesh nodes without losing the handful that were pinned.
    int  clearNonFavorites();
    // Boot-time recovery for a saturated NVS: drops the persisted node cache
    // (RAM copy untouched) when free space has fallen below the reserve settings
    // need. Returns true if it freed space. Ordinary operation never needs this
    // — node persistence self-limits — but a device that filled its partition
    // under an older build cannot save settings until the space comes back.
    bool releaseNvsForSettings();
    void saveAll();        // rewrite all nodes to NVS (after partition erase)

    // Find or create the entry for nodeId. When the table is full this evicts
    // the least-recently-heard non-favorite to make room (see the archive note
    // below). Returns null only in the one case where there is genuinely no
    // room: every slot is favorited, and favorites are never evicted.
    NodeEntry *upsert(uint32_t nodeId);
    NodeEntry *find(uint32_t nodeId);

    // Forget one node: its RAM entry and its NVS blob. Returns false when the
    // table did not have it.
    //
    // Not an ignore, and deliberately not sticky: nothing here stops the node
    // coming straight back the next time a packet from it arrives, which is
    // what will happen if it is still on the mesh. It removes a record, not a
    // node — for "stop showing me this node", see IgnoreList.
    bool remove(uint32_t nodeId);

    // Sorted with favorites first, then by recency. The sort is memoized: it
    // runs on the first call after a ranking field changes and is skipped by
    // every call until the next change, so walking rank 0..count-1 costs one
    // sort for the whole pass rather than one per element.
    //
    // The table is still reordered under you, just at a predictable point — a
    // ranked walk that mutates ranking fields as it goes must call
    // markRankingDirty() and restart, or use at() instead (see below).
    NodeEntry *getByRank(int rank);

    // Force the next getByRank() to re-sort. Only needed when a ranking field
    // (favorite, hasName, lastHeardMs, nodeId) is written straight through a
    // pointer from find()/at()/getByRank() rather than via the update methods
    // below, which already mark themselves.
    void markRankingDirty() { _sortDirty = true; }

    // Direct slot access in storage order — no sort. Use for bulk scans that
    // may mutate entries: getByRank() would reorder the table mid-iteration
    // (favorites sort first), silently skipping nodes.
    NodeEntry *at(int idx);
    int        count() const { return _count; }

    void updateFromPacket(const MeshPacket &pkt);

#if FEATURE_DISCOVERY
    // Record a NEIGHBORINFO_APP report. reporterId is the packet sender; the
    // payload's own node_id wins when it is set, matching how Meshtastic
    // attributes a report that reached it through a relay. viaMqtt is the
    // carrying packet's via_mqtt flag, stored with the report so the reader can
    // tell a link we could have heard from one the broker told us about.
    void updateNeighbors(uint32_t reporterId, const NeighborInfoPayload &n,
                         bool viaMqtt);

    // Iteration over live reports. Expired ones are skipped, so the index space
    // is sparse: check for null rather than assuming a contiguous run.
    const NeighborReport *neighborReportAt(int idx) const;
    // Live reports right now. O(MAX_NEIGHBOR_REPORTS); not a cached counter.
    int neighborReportCount() const;

    // Forget every stored report. Returns how many were dropped. The graph
    // rebuilds itself from the next NeighborInfo broadcast each node makes, so
    // this costs nothing permanent — it just stops a stale picture of the mesh
    // from lingering for the hours a broadcast interval can run to.
    int clearNeighbors();
#endif

    // Names update as they arrive. The public key is pinned (see key_pin.h):
    // the first one is stored, and a different one later is held back as a
    // pending conflict for the user to accept or reject. Returns true when this
    // call recorded a new conflict, so the caller can warn once.
    bool updateUser(uint32_t nodeId, const UserInfo &u);

    // ── Key pinning ──────────────────────────────────────────────────────────
    // Offer a key from a remote source (RF or MQTT) without the rest of a
    // NodeInfo. signedByNewKey: the offering packet's signature verified under
    // the offered key. Returns true when a new conflict was recorded.
    bool offerKey(uint32_t nodeId, const uint8_t key[32], bool signedByNewKey);
    bool hasKeyConflict(uint32_t nodeId) const;
    // The offered key of a pending conflict. Optional extras: whether it came
    // signed by that key, and millis() of the latest offer.
    bool pendingKey(uint32_t nodeId, uint8_t out[32], bool *signedByNewKey = nullptr,
                    uint32_t *atMs = nullptr) const;
    int  keyConflictCount() const { return _keyPins.pendingCount(); }
    // Replace the pinned key with the pending one, exactly as a key change
    // always did (signer mark and PKI fallbacks reset), persist, and clear the
    // conflict. `expected` is the full key the user was shown: if the pending
    // key has changed since (a later offer replaced it), nothing changes and
    // false is returned. Also false when nothing is pending.
    bool acceptKeyChange(uint32_t nodeId, const uint8_t expected[32]);
    // Keep the pinned key, drop the pending one, and stay quiet about that same
    // key until reboot. Same `expected` rule and return as acceptKeyChange().
    bool rejectKeyChange(uint32_t nodeId, const uint8_t expected[32]);
    void updatePosition(uint32_t nodeId, const PositionInfo &p);
    void updateTelemetry(uint32_t nodeId, const TelemetryInfo &t);
    bool setFavorite(uint32_t nodeId, bool favorite);
    bool isFavorite(uint32_t nodeId) const;
    // Licensed-mode status of a peer: PEER_UNKNOWN for broadcast, a node not in
    // the table, or one whose NodeInfo has not been heard this boot.
    lic::PeerStatus licenseStatus(uint32_t nodeId) const;
    // The node a packet's one-byte relay_node names, among the nodes it could
    // plausibly be -- direct neighbours, favorites and router-type nodes, as
    // upstream's resolveLastByte(requireDirectNeighbor = false) -- never
    // `selfId` or an ignored node. With `freshDirectOnly`, only direct
    // neighbours heard within kRelayNeighbourFreshMs count (upstream's
    // requireDirectNeighbor). Null when none of them, or more than one, carries
    // that byte; `ambiguous`, when given, tells the two apart.
    static constexpr uint32_t kRelayNeighbourFreshMs = 7200UL * 1000UL;
    const NodeEntry *resolveRelayByte(uint8_t lastByte, uint32_t selfId, bool freshDirectOnly = false,
                                      bool *ambiguous = nullptr) const;
    // The node that relayed a copy we heard over the air, for hop
    // preservation (upstream #12514): a fresh direct neighbour with the byte is
    // the likeliest sender, so the wide scope is tried only when no direct
    // neighbour carries it. A byte two direct neighbours share stays unresolved.
    const NodeEntry *resolveRelayHop(uint8_t lastByte, uint32_t selfId) const;
    // CLIENT_BASE (upstream #12180, #12761): true when some favorited direct
    // RF client neighbour is not provably a node that relayed a copy we heard --
    // its byte is not among `relayBytes`, or the byte does not resolve to it
    // alone. Infrastructure and MQTT-heard favorites need no fill-in.
    bool favoriteNeighbourMayLack(const uint8_t *relayBytes, uint8_t count, uint32_t selfId) const;
    // Direct neighbours (hops 0, heard over LoRa) heard within `withinMs`.
    uint16_t countDirectNeighbours(uint32_t withinMs) const;
    // Record that this node has passed a signature check, and persist it: the
    // Balanced signature policy drops a later unsigned broadcast from a node
    // marked here, and that protection should not lapse with a reboot.
    void markSigner(uint32_t nodeId);

    // Write one node's current fields to NVS now. upsert() persists the *blank*
    // record it creates, so a caller that fills the entry in afterwards — the
    // archive restore path — needs this or the restored name, position and key
    // live only until the next reboot. False when the table does not have it.
    bool persist(uint32_t nodeId);

private:
    NodeEntry _nodes[MAX_NODES];
    int       _count = 0;
    // Set by anything that changes ranking order; cleared by _sort(). Starts
    // true so the first getByRank() after boot sorts the loaded table.
    bool      _sortDirty = true;
    KeyPinTable _keyPins;
    // Names of evicted nodes, restored when they are heard again (see
    // node_name_cache.h). Storage is allocated in init().
    NodeNameCache _names;
#if FEATURE_DISCOVERY
    NeighborReport _neighbors[MAX_NEIGHBOR_REPORTS] = {};
    // A report is dropped at 2x the reporter's own advertised interval, the
    // rule Meshtastic's cleanUpNeighbors() uses: one missed broadcast is a lost
    // packet, two is a node that is gone.
    static bool _neighborExpired(const NeighborReport &r, uint32_t nowMs);
#endif
    void      _sort();
    void      _save(uint32_t nodeId);   // write one node blob to NVS
    void      _saveIds();               // rewrite the nodeId index in NVS, most recent first
};

extern NodeDB Nodes;

// ── Evicted-node archive (FIFO to SD) ────────────────────────────────────────
// The node table is a fixed MAX_NODES ring: once full, upsert() evicts the
// least-recently-heard non-favorite to make room for a newly heard node (named
// or not: a name earns a node its place in the list, not in the table). Rather than
// losing that node, its full record is copied into a small RAM queue here and
// appended to a CSV on the SD card.
//
// Eviction happens on the packet path, and SD shares the SPI bus with the LoRa
// radio — so eviction only *queues*, and the actual file write is done by
// nodeArchiveFlush() from the main loop. Archiving is best-effort: with no SD
// card present the queue is discarded and counted in nodeArchiveDropped().
// Archiving is opt-in (RhinoConfig::nodeArchiveEnabled) and only possible on a
// board with an SD slot that currently has a card mounted, or on the
// CardputerZero, which keeps the file on its own disk (HAS_NODE_ARCHIVE).
// When it is off or unavailable the evicted node is simply dropped — the FIFO
// itself is unchanged, so newly heard and favorited nodes are still what the
// table keeps.
void     nodeArchiveFlush();      // call from the main loop; no-op when idle
int      nodeArchivePending();    // records queued, not yet written
uint32_t nodeArchiveWritten();    // lifetime records appended to the card
uint32_t nodeArchiveDropped();    // lifetime records lost (no card / write error)
void     nodeArchiveSetEnabled(bool enabled);
bool     nodeArchiveIsEnabled();
bool     nodeArchiveSlotExists();   // compile-time: board can keep the archive (HAS_NODE_ARCHIVE)
bool     nodeArchiveAvailable();    // slot exists AND archive file storage is mounted
const char *nodeArchiveFilePath();  // null when the board cannot keep the archive

// ── Node CSV schema ──────────────────────────────────────────────────────────
// Shared by the SD archive writer and the web CSV export so the two can never
// drift apart. nodeCsvHeader() is the node-field column list with no trailing
// newline; nodeCsvFormatEntry() writes one matching record (also no newline).
// Callers that need extra context columns (the archive prepends archivedEpoch,
// the export prepends source) add them in front of these.
const char *nodeCsvHeader();
void        nodeCsvFormatEntry(const NodeEntry &e, char *out, size_t outLen);

// Reader half of the schema above, kept beside the writer so the two cannot
// drift. Copies one CSV field starting at `p` into `out`, unwrapping the quoting
// nodeCsvQuote() applies (surrounding quotes stripped, doubled quotes collapsed
// to one). Returns a pointer to the first character of the next field, or null
// when `p` was the last field on the line. A null/empty `p` yields an empty
// field and null. Names routinely contain commas, so splitting on ',' without
// this shreds them.
const char *nodeCsvParseField(const char *p, char *out, size_t outLen);

// ── Archived-node index ──────────────────────────────────────────────────────
// A bounded, newest-first view of the eviction archive, for screens that want
// to show evicted nodes alongside live ones. Only the fields a list row and its
// filter need — a full NodeEntry is ~3x the size, and the file has no upper
// bound on how many records it holds.
struct ArchivedNode {
    uint32_t nodeId;
    char     shortName[5];
    char     longName[40];
    long     lastHeardEpoch;   // 0 = clock was unset when the node was last heard
    long     archivedEpoch;    // 0 = clock was unset when the record was written
};

// Index capacity. The archive file is unbounded, so this is what makes reading
// it affordable: the scan walks backwards from the end and stops here.
//
// Keyed on PSRAM, not on MAX_NODES, because external RAM is what decides how
// much of the archive can be held: at ~60 bytes an entry, 512 of them is ~30 KB,
// which is nothing in PSRAM and impossible without it. Every board but the
// Cardputer has it — and the Cardputer is also the one with the smallest node
// table and the least DRAM to spare, so the small window belongs exactly there.
//
// Sized to cover a whole realistic archive rather than a recent window, so the
// header count is a real total and the list shows every row behind it. The cap
// is a backstop against a pathological file, not the normal case.
//
// The CardputerZero defines no BOARD_HAS_PSRAM, but it is a Linux machine with
// ordinary RAM, so it gets the large index too.
#if (defined(BOARD_HAS_PSRAM) && BOARD_HAS_PSRAM) || defined(PLATFORM_LINUX)
#define NODE_ARCHIVE_INDEX_MAX 512
#else
#define NODE_ARCHIVE_INDEX_MAX 24
#endif

// Rebuild the index from the card. One bounded pass, reading the file backwards
// in fixed chunks so cost follows NODE_ARCHIVE_INDEX_MAX rather than file size.
// Because the file is append-ordered, backwards *is* newest-first, so the result
// needs no sort.
//
// Skips ids that are currently live in the table (a node that came back is not
// archived any more) and ids already indexed (first seen wins, which reading
// backwards makes "most recently archived wins") — so repeated evictions of the
// same node collapse to one entry.
//
// Returns false, leaving the index empty, when archiving is off, the board has
// no slot, no card is mounted, or the file does not exist. Callers treat that as
// "no archived nodes", not as an error. Does SD I/O: call it when a screen takes
// its snapshot, never on a refresh path -- SD shares the SPI bus with the radio.
bool nodeArchiveIndexBuild();
void nodeArchiveIndexClear();
int  nodeArchiveIndexCount();
// True when the index filled before the scan reached the start of the file, so
// there may be older records it does not list. Deliberately "may": counting them
// would need exactly the full read the cap exists to avoid, so callers can say
// "at least this many" and never a total.
bool nodeArchiveIndexTruncated();
const ArchivedNode *nodeArchiveIndexAt(int i);

// Re-parse one archived record into a full NodeEntry, for the moment a user
// opens or restores it. Searches newest-first and takes the first match, the
// same record the index describes. Does SD I/O; false when unavailable or not
// found. archivedEpochOut is optional.
bool nodeArchiveLoadFull(uint32_t nodeId, NodeEntry &out, long *archivedEpochOut = nullptr);

// Delete the archive file, drop the in-RAM index, and discard anything still
// queued for writing. Returns true when the archive is gone afterwards —
// including the case where there was no file to begin with — and false when the
// board has no slot, no card is mounted, or the remove failed.
//
// Discarding the queue is the part that is easy to miss: those records were
// evicted from the very table being wiped, and leaving them would have the next
// nodeArchiveFlush() recreate the file from nodes the user just deleted.
bool nodeArchiveClear();
