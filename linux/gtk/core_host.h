// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The mesh core on a thread of its own, for camillia-gtk (issue #180).
//
// The core and the firmware sources behind it are single-threaded and built
// against the Arduino shims (app/shim); the GTK side never calls them or reads
// their state. It starts the core here, takes what the core reports as
// CoreEvents, which own their data, and hands work to the core thread with
// post(). This header, with live_line.h, is the only one both sides include.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

// By path, so the GTK sources need none of the firmware's include directories.
// It is Arduino-free, as is live_line.h, the Live feed's lines read out.
#include "../../src/core/core_events.h"
#include "live_line.h"

namespace corehost {

struct NodeName {
    uint32_t    id = 0;
    std::string longName;     // empty until the node's NodeInfo has been heard
    std::string shortName;
    bool operator==(const NodeName &o) const {
        return id == o.id && longName == o.longName && shortName == o.shortName;
    }
};

// A boot stage starting (core::BootStatus).
struct BootStep {
    std::string text;
};

// What the LVGL apps' first-boot setup asks (src/ui/23_ota_onboarding.inc),
// with what it offers first: the node's names, its region and its role, or a
// saved config to take them all from.
struct SetupOffer {
    struct Region {
        std::string code;
        bool        hamBand = false;   // amateur: licensed mode only, and its own gear
    };
    struct Role {
        uint8_t     value = 0;
        std::string label;
    };
    std::vector<Region> regions;
    int                 region = 0;
    std::vector<Role>   roles;
    int                 role = 0;
    size_t              longMaxBytes = 0;
    size_t              shortMaxBytes = 0;
    std::string         shortFallback;  // an empty short name's when the long one has no ASCII to make it from
    std::string         configFolder;   // where Camillia keeps its config files
    std::string         savedConfig;    // the one setup offers to import; empty: none
};

// The boot has finished and the core is running.
struct Started {
    NodeName self;
    bool     radioReady = false;
    // Set while nothing has set the node up (s_firstBoot), as on a fresh
    // install: it announces nothing until setUp() or importSetup() has.
    std::optional<SetupOffer> setup;
};

// The setup's answers.
struct SetupAnswer {
    std::string longName;
    std::string shortName;   // empty: made from the long name
    std::string region;
    uint8_t     role = 0;
};

// Why setUp() or importSetup() did not restart Camillia.
struct SetupResult {
    std::string error;
};

// An MECP message's severity that a notification keeps until read
// (mecp::SEV_MAYDAY).
constexpr int kMecpMayday = 0;

// core::Listener::onTextMessage.
struct TextReceived {
    uint32_t        packetId = 0;
    NodeName        from;
    uint32_t        to = 0;
    int             chanIdx = 0;
    std::string     channel;   // the channel slot's name; empty for a DM
    bool            direct = false;
    core::Transport via = core::Transport::Radio;
    uint32_t        epoch = 0; // wall-clock seconds; 0 = unknown
    std::string     text;
    std::string     decoded;         // an MECP message's readable form; else empty
    int             severity = -1;   // an MECP message's severity (mecp::Severity)
    bool            reaction = false;   // a tapback: the text is its emoji
    // What the LVGL apps alert for: a DM, or a message on a channel not muted,
    // that the chat server did not bring (ChatServerBatch is the alert then).
    bool            alert = false;
    bool            notify = false;     // alert, and desktop notifications are on
};

// core::Listener::onChatServerBatch: the chat server brought `count` messages
// on a channel, each a TextReceived already.
struct ChatServerBatch {
    int         chanIdx = 0;
    std::string channel;          // the channel slot's name
    int         count = 0;
    bool        alert = false;    // the channel is not muted
    bool        notify = false;   // alert, and desktop notifications are on
};

// core::Listener::onNodeUpdated.
struct NodeChanged {
    NodeName node;
};

// A channel slot, or the conversation with one node.
struct ConversationId {
    bool     direct = false;
    uint32_t id = 0;   // the channel slot, or the node's id
    bool operator==(const ConversationId &o) const { return direct == o.direct && id == o.id; }
    bool operator!=(const ConversationId &o) const { return !(*this == o); }
};

// The tapbacks on a message with one emoji.
struct Reaction {
    std::string              emoji;
    std::vector<std::string> who;    // the senders' names, in order
    bool                     mine = false;
};

// One message of a conversation, put back together from the lines the stores
// keep it as (chat_store.cpp).
struct ChatMessage {
    uint32_t        packetId = 0;   // 0: a notice, or a line filed without one
    NodeName        sender;         // id 0: not known (a notice, an old line)
    std::string     label;          // the name it was filed under: the fallback
    bool            mine = false;
    bool            notice = false; // the app's own line ("! TX failed"), no sender
    bool            alert = false;  // a notice filed in red
    uint32_t        epoch = 0;      // wall-clock seconds; 0 = unknown
    std::string     clock;          // "14:32", as the core formats times; may be empty
    core::Transport via = core::Transport::Radio;
    core::AckState  ack = core::AckState::None;
    uint32_t        replyId = 0;    // the message it answers
    std::string     text;           // as sent
    std::string     decoded;        // an MECP message's readable form; else empty
    int             severity = -1;  // an MECP message's severity (mecp::Severity)
    bool            fresh = false;  // not seen yet
    std::vector<Reaction> reactions;
};

// What a conversation holds, oldest first. Sent when the view moves to it and
// again whenever it changes.
struct ChatHistory {
    ConversationId           conv;
    std::vector<ChatMessage> messages;
};

struct ChannelInfo {
    int         index = 0;
    std::string name;
    int         unread = 0;   // messages not seen yet
    bool        muted = false;
    bool        global = false;   // the internet-only Global channel: no radio
    bool operator==(const ChannelInfo &o) const {
        return index == o.index && name == o.name && unread == o.unread && muted == o.muted &&
               global == o.global;
    }
};

// The channels there are to chat on: Global first when it is on, then the
// mesh slots in order. Sent once the core runs
// and whenever one of them changes.
struct ChannelsChanged {
    std::vector<ChannelInfo> channels;
};

// The conversation with one node.
struct DirectInfo {
    NodeName    node;
    std::string label;          // the short name it was filed under; may be empty
    int         unread = 0;     // messages not seen yet
    bool        favorite = false;
    bool operator==(const DirectInfo &o) const {
        return node == o.node && label == o.label && unread == o.unread && favorite == o.favorite;
    }
};

// The conversations with nodes: the favourites', then the latest first. Sent
// once the core runs and whenever one of them changes.
struct DirectsChanged {
    std::vector<DirectInfo> directs;
};

// The most a text message holds, in bytes (MESH_TEXT_MAX_LEN).
constexpr size_t kMaxTextBytes = 200;

struct SendRequest {
    uint32_t       id = 0;          // echoed in its SendResult
    ConversationId conv;
    std::string    text;
    uint32_t       replyId = 0;     // the message it answers
    uint32_t       emoji = 0;       // non-zero, with replyId: a tapback
    bool           maydayConfirmed = false;
};

struct SendResult {
    enum class Outcome {
        Sent,
        Failed,          // not sent: the radio refused it, or nothing to send
        NoRadio,         // the radio is not running
        TooLong,         // over MESH_TEXT_MAX_LEN bytes
        ConfirmMayday,   // an MECP MAYDAY: send it again, confirmed
        NoKey,           // a DM to a node whose key has not been heard; it was asked for it
    };
    uint32_t       id = 0;
    ConversationId conv;
    Outcome        outcome = Outcome::Failed;
};

// A node's public key: Curve25519, as Meshtastic sends it.
using PublicKey = std::array<uint8_t, 32>;

// A node of the node list (node_db.h, NodeEntry), as far as the core knows it.
// What it has heard since it started is lost when it stops: when it last heard
// the node, how, from how far, and the node's role.
struct NodeInfo {
    NodeName name;
    bool     favorite = false;
    bool     ignored = false;
    bool     hasKey = false;       // its public key has been heard
    bool     signer = false;       // a signature it sent checked out against that key
    bool     keyChanged = false;   // a different key has come since, not yet accepted
    PublicKey key{};               // its key, when hasKey: the one messages to it use
    PublicKey newKey{};            // the different key, when keyChanged
    // The new key came signed with itself: its sender holds it, which does not
    // say who the sender is.
    bool     newKeySigned = false;
    int      role = -1;            // Config.DeviceConfig.Role; -1 = not heard
    int      licensed = -1;        // a licensed operator: 1 yes, 0 no, -1 not known
    uint32_t heardMs = 0;          // the core's millis() when last heard; 0 = not yet
    bool     viaMqtt = false;      // last heard over MQTT
    int      hops = -1;            // hops away when last heard; -1 = not known
    float    snr = 0;              // dB, when last heard
    int      channel = -1;         // the channel slot it was last heard on
    bool     hasPosition = false;
    int32_t  latI = 0, lonI = 0;   // degrees × 1e7
    int32_t  alt = 0;              // metres
    float    distanceM = -1;       // from here, when both positions are known; else -1
    bool     hasDevice = false;    // device telemetry: the four below
    float    battery = 0;          // percent; over 100: powered
    float    voltage = 0;
    float    chUtil = 0;           // percent of the channel in use
    float    airUtil = 0;          // percent of the hour it transmitted
    bool     hasEnvironment = false;   // environment telemetry: the three below
    float    temperatureC = 0;
    float    humidityPct = 0;
    float    pressureHpa = 0;
    // On the admin peer list, and not refusing this node: openAdmin() takes it.
    bool     adminPeer = false;
    bool operator==(const NodeInfo &o) const {
        return name == o.name && favorite == o.favorite && ignored == o.ignored &&
               hasKey == o.hasKey && signer == o.signer && keyChanged == o.keyChanged &&
               key == o.key && newKey == o.newKey && newKeySigned == o.newKeySigned &&
               role == o.role && licensed == o.licensed && heardMs == o.heardMs &&
               viaMqtt == o.viaMqtt && hops == o.hops && snr == o.snr && channel == o.channel &&
               hasPosition == o.hasPosition && latI == o.latI && lonI == o.lonI && alt == o.alt &&
               distanceM == o.distanceM && hasDevice == o.hasDevice && battery == o.battery &&
               voltage == o.voltage && chUtil == o.chUtil && airUtil == o.airUtil &&
               hasEnvironment == o.hasEnvironment && temperatureC == o.temperatureC &&
               humidityPct == o.humidityPct && pressureHpa == o.pressureHpa && adminPeer == o.adminPeer;
    }
    bool operator!=(const NodeInfo &o) const { return !(*this == o); }
};

// A node of the archive (node_db.h, ArchivedNode): one dropped from a full node
// list while Archive Dropped Nodes was on, as the archive's index lists it.
struct ArchivedNodeInfo {
    NodeName    name;               // empty names: it had none
    uint32_t    heardEpoch = 0;     // when it was last heard, wall-clock seconds; 0 = not known
    std::string heardClock;         // that time as the core formats times
    uint32_t    archivedEpoch = 0;  // when it was archived; 0 = not known
    std::string archivedClock;
    bool operator==(const ArchivedNodeInfo &o) const {
        return name == o.name && heardEpoch == o.heardEpoch && heardClock == o.heardClock &&
               archivedEpoch == o.archivedEpoch && archivedClock == o.archivedClock;
    }
};

// The nodes the core knows, in its order: the favourites, then the ones that
// have named themselves, then the latest heard (NodeDB::getByRank()). Sent
// once the core runs and then, at most once a second, when it changes.
struct NodesChanged {
    std::vector<NodeInfo> nodes;
    // While Show Archived Nodes is on: the archived nodes not on the list, the
    // latest archived first, as the Nodes screen lists them after the others.
    std::vector<ArchivedNodeInfo> archived;
    uint32_t nowMs = 0;        // the core's millis() as it was sent, for heardMs
    bool     imperial = false; // the display units setting: miles, feet, °F, inHg
    // Where this node is, as Line of Sight takes it: the GPS fix, else the
    // fixed position. A move of 10 m or less is not sent.
    bool     selfHasPosition = false;
    int32_t  selfLatI = 0, selfLonI = 0;   // degrees × 1e7
};

// What the archive kept of a node besides its names (nodeArchiveLoadFull()):
// the answer to loadArchived().
struct ArchivedDetail {
    uint32_t id = 0;
    bool     found = false;        // false: its record could not be read
    bool     hasPosition = false;
    int32_t  latI = 0, lonI = 0;   // degrees × 1e7
    int32_t  alt = 0;              // metres
    bool     hasKey = false;       // its public key was kept with it
};

// How a message got here, as Message Actions' Message Info tells it
// (src/ui/27_rx_relay.inc): the answer to requestMessageInfo(), a line each.
struct MessageInfo {
    uint32_t                 from = 0;
    uint32_t                 packetId = 0;
    std::vector<std::string> lines;
};

// What came of a node action.
struct NodeActionResult {
    enum class Action { RequestInfo, RequestPosition, Ignore, OpenDirect, AcceptKey, RejectKey, Share, Restore };
    enum class Outcome {
        Done,
        // The radio refused it; AcceptKey, RejectKey: no new key waits any
        // more; Restore: its archived record could not be read.
        Failed,
        NoRadio,   // the radio is not running
        // No room: the ignore list, the conversations, or the node list, every
        // node on it a favorite (Ignore, OpenDirect, Restore).
        Full,
        Stale,     // AcceptKey, RejectKey: another new key has come since the one shown
        TooSoon,   // Share: another node was shared in the last 5 seconds
    };
    uint32_t node = 0;
    Action   action = Action::RequestInfo;
    Outcome  outcome = Outcome::Failed;
    uint32_t seconds = 0;   // TooSoon: until another can be, rounded up
};

// A node of a traceroute's path, and how the hop into it from the node before
// was heard: nothing, for the first.
struct TraceHop {
    NodeName node;            // id 0xFFFFFFFF: a node that passed it on without naming itself
    bool     viaMqtt = false;
    bool     hasSnr = false;  // the reply measured the hop
    float    snr = 0;         // dB
};

// How a traceroute (traceroute()) is going: sent at each step, until it ends.
struct TraceUpdate {
    enum class Stage {
        NoRadio,    // not sent: the radio is not running
        Failed,     // not sent: the radio refused it
        Sent,       // waiting for it to be acknowledged
        Acked,      // `by` acknowledged it: waiting for the reply
        Refused,    // `by` reported that it could not be delivered
        Replied,    // `by` replied, with the path both ways
        TimedOut,   // no reply came
    };
    uint32_t              token = 0;       // traceroute()'s
    Stage                 stage = Stage::Failed;
    NodeName              by;
    std::string           error;           // Refused: the routing error, as "NO_ROUTE (1)"
    bool                  acked = false;   // TimedOut: it was acknowledged
    uint32_t              seconds = 0;     // Replied, TimedOut: since it was sent
    // Replied: this node to the node traced, and back when the reply says how;
    // each empty when it has no hop.
    std::vector<TraceHop> towards;
    std::vector<TraceHop> back;
};

// One setting as the Preferences window lists it. The core thread owns the
// settings (settings_store.cpp): what each holds, what a change to it does and
// when it can be changed. The window shows them and asks for changes.
struct Setting {
    enum class Kind { Toggle, Choice, Text, Info, Action };
    // What an Action's button opens, in place of acting: an editor of the
    // window's own, which makes its change itself. ClearData: what to clear,
    // for clearData(). ExportConfig and ImportConfig: a file to save to or
    // read from, whose path the change then carries. CommunityPreset: the
    // community presets, from openCommunityPresets().
    enum class Opens { Nothing, Channel, ClearData, ExportConfig, ImportConfig, CommunityPreset };
    int         id = 0;
    std::string page;        // the window's page it is on
    std::string group;       // the heading it is under on that page
    std::string title;
    std::string subtitle;    // what it does; may be empty
    Kind        kind = Kind::Info;
    bool        on = false;                 // Toggle
    std::vector<std::string> options;       // Choice
    int         index = -1;                 // Choice: the option in force; -1: none, see value
    std::string value;                      // Text, Info, Action, and a Choice's when index is -1
    std::string action;                     // Action: what its button says
    Opens       opens = Opens::Nothing;     // Action
    int         slot = -1;                  // Opens::Channel: the channel slot
    std::string folder;                     // Opens a file: where Camillia keeps its own config files
    std::string placeholder;                // Text: what empty means
    size_t      maxBytes = 0;               // Text: the most it holds; 0 = no limit
    bool        masked = false;             // Text: a password
    bool        restarts = false;           // a change restarts Camillia
    std::string warning;                    // shown, and agreed to, before a change
    bool        enabled = true;
    std::string disabledWhy;                // why not, when not enabled
    bool        shown = true;               // false: out of sight until it applies
    bool operator==(const Setting &o) const {
        return id == o.id && page == o.page && group == o.group && title == o.title &&
               subtitle == o.subtitle && kind == o.kind && on == o.on && options == o.options &&
               index == o.index && value == o.value && action == o.action && opens == o.opens &&
               slot == o.slot && folder == o.folder && placeholder == o.placeholder &&
               maxBytes == o.maxBytes && masked == o.masked &&
               restarts == o.restarts && warning == o.warning && enabled == o.enabled &&
               disabledWhy == o.disabledWhy && shown == o.shown;
    }
    bool operator!=(const Setting &o) const { return !(*this == o); }
};

// The settings, in the order the window lists them. Sent once the core runs
// and then, at most once a second, when one of them changes.
struct SettingsChanged {
    std::vector<Setting> settings;
};

// A change to one setting: `on` for a toggle, `index` into its options for a
// choice, `text` for a text setting. An action's is its id alone, but for one
// that opens a file: the file's path, in `text`.
struct SettingChange {
    int         id = 0;
    bool        on = false;
    int         index = -1;
    std::string text;
};

// What came of a SettingChange: made, after the SettingsChanged that shows it,
// or refused, and why. A change that restarts Camillia has none.
struct SettingResult {
    int         id = 0;
    std::string error;   // empty: made
};

// The most a channel name holds, in bytes: Meshtastic's limit.
constexpr size_t kChannelNameMaxBytes = 11;

// A channel slot as the channel editor shows it, and saves it.
struct ChannelSetting {
    int         slot = 0;
    std::string name;             // empty: an unused slot, or slot 0 named for the modem preset
    bool        enabled = true;   // not DISABLED; slot 0 always is
    std::string key;              // the PSK in base64: "AA==" none, "AQ==" the default key
    bool        aead = false;     // authenticated encryption (Meshtastic 2.8.1)
    bool        shareLocation = false;
    int         hopLimit = -1;    // 0 to 7; -1: the device's
    bool        uplink = false;   // the channel's traffic to the MQTT broker
    bool        downlink = false; // the broker's traffic for it onto LoRa
    bool operator==(const ChannelSetting &o) const {
        return slot == o.slot && name == o.name && enabled == o.enabled && key == o.key && aead == o.aead &&
               shareLocation == o.shareLocation && hopLimit == o.hopLimit && uplink == o.uplink &&
               downlink == o.downlink;
    }
    bool operator!=(const ChannelSetting &o) const { return !(*this == o); }
};

// A channel key's base64, as the channel editor and the core read it: the
// standard or the URL-safe alphabet, padded or not, spaces and line breaks
// ignored, and at most 32 bytes. False, with out empty, for anything else. An
// empty text is no key.
inline bool decodeChannelKey(const std::string &text, std::vector<uint8_t> &out) {
    constexpr size_t kMaxBytes = 32;
    out.clear();
    uint32_t acc = 0;
    int      bits = 0;
    size_t   digits = 0, pad = 0;
    for (const char c : text) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '=') {
            pad++;
            continue;
        }
        int v = -1;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        if (v < 0 || pad > 0) {   // not base64, or more after the padding
            out.clear();
            return false;
        }
        digits++;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((uint8_t)(acc >> bits));
        }
    }
    // A lone last digit holds no byte, and padding fills out the last four.
    if (digits % 4 == 1 || pad > 2 || (pad > 0 && (digits + pad) % 4 != 0) || out.size() > kMaxBytes) {
        out.clear();
        return false;
    }
    return true;
}

// What a key is, as the LVGL channel editor names it (chanEncLabel() in
// src/ui/10_cfg_channels.inc): one of the four it makes, or a key from a
// config file or web config, which can be any length.
inline std::string channelKeyLabel(const std::vector<uint8_t> &key) {
    if (key.empty() || (key.size() == 1 && key[0] == 0x00)) return "None";
    if (key.size() == 1) return key[0] == 0x01 ? "Default key" : "Default key +" + std::to_string(key[0]);
    if (key.size() == 16) return "AES-128";
    if (key.size() == 32) return "AES-256";
    return "Custom key (" + std::to_string(key.size()) + " bytes)";
}

// The channel slots, for the channel editor, and what it needs to know of the
// rest of the settings. Sent once the core runs and whenever one changes.
struct ChannelSettingsChanged {
    std::vector<ChannelSetting> channels;   // every slot, in order
    int         hopLimit = 0;               // the device's: a channel's by default
    std::string primaryName;                // what slot 0 is called when its name is blank
    bool        nameSetsFrequency = false;  // slot 0's name picks the radio's frequency slot
    bool        sharingLocation = false;    // Share Location, which a channel's sharing needs
    bool        mqtt = false;               // the MQTT bridge, which uplink and downlink need
    bool        licensed = false;           // channels carry no key
    bool operator==(const ChannelSettingsChanged &o) const {
        return channels == o.channels && hopLimit == o.hopLimit && primaryName == o.primaryName &&
               nameSetsFrequency == o.nameSetsFrequency && sharingLocation == o.sharingLocation &&
               mqtt == o.mqtt && licensed == o.licensed;
    }
    bool operator!=(const ChannelSettingsChanged &o) const { return !(*this == o); }
};

// What came of saveChannel(): saved, after the ChannelSettingsChanged that
// shows it, or refused, and why.
struct ChannelResult {
    int         slot = 0;
    std::string error;   // empty: saved
};

// What clearData() clears: the LVGL Config screen's Clear Messages/Nodes
// options. Favorites and the archive go only with the nodes.
struct ClearData {
    bool messages = false;    // every channel's and every direct conversation's
    bool nodes = false;       // the node list, but for its favorites
    bool favorites = false;   // the favorites too
    bool archive = false;     // the archive of dropped nodes too
};

// What came of checkChatServer(). What it brings arrives in the conversations
// like any other message.
struct ChatServerCheck {
    enum class Outcome {
        Checking,    // the server was asked for what was missed
        Searching,   // there is none yet: one is being looked for
        Busy,        // a check is under way already
        Recently,    // one was made in the last few minutes
        Off,         // the Chat Server setting is off
        Licensed,    // the chat server is off while licensed
        NoRadio,     // the radio is not running
    };
    Outcome  outcome = Outcome::Busy;
    NodeName server;   // Checking: the server asked
};

// What a change that restarted Camillia left to be said once it is back (an
// import's or a community preset's outcome), following Started, once; or a
// request from the web config that was not carried out.
struct Notice {
    std::string text;
    bool        warning = false;   // something went less than right: shown until closed
};

// A beacon from another mesh (src/core/beacon_offers.h): a node there retuned
// to this node's preset long enough to say what its own mesh is. Only shown;
// nothing acts on one.
struct HeardBeacon {
    NodeName    sender;
    std::string message;              // a line its sender wrote; may be empty
    bool        hasChannel = false;   // it offers a channel
    std::string channel;              // that channel's name; may be empty
    bool        channelKey = false;   // the channel's key came with it
    bool        aead = false;         // the channel uses AEAD (Meshtastic 2.8.1)
    std::string preset;               // the preset it offers, as on the air ("LongFast"); empty: none
    std::string region;               // the region it offers; empty: none
    bool        hasSlot = false;
    uint32_t    slot = 0;             // the frequency slot it offers, from 1
    float       snr = 0;
    float       rssi = 0;
    int         hops = -1;            // the hops it came over; -1: not known
    int         count = 0;            // how many times it has been heard
    uint32_t    heardMs = 0;          // the core's millis() when it last was
    uint32_t    gapMs = 0;            // how far apart it has come, on average; 0 until twice
    bool operator==(const HeardBeacon &o) const {
        return sender == o.sender && message == o.message && hasChannel == o.hasChannel &&
               channel == o.channel && channelKey == o.channelKey && aead == o.aead && preset == o.preset &&
               region == o.region && hasSlot == o.hasSlot && slot == o.slot && snr == o.snr && rssi == o.rssi &&
               hops == o.hops && count == o.count && heardMs == o.heardMs && gapMs == o.gapMs;
    }
    bool operator!=(const HeardBeacon &o) const { return !(*this == o); }
};

// This node's own beacon (src/core/beacon_broadcast.h).
struct OwnBeacon {
    enum class State {
        Off,           // Broadcast is off
        Licensed,      // off while licensed
        NoRadio,       // not sent: the radio is not running
        Hidden,        // not sent while the role is Client (hidden)
        Waiting,       // sent in nextInMs
        HeldScan,      // held while a Discovery scan has the radio
        HeldAirtime,   // held: this node has had its share of airtime; tried again in nextInMs
        HeldPreset,    // the target preset is not available in the region
    };
    State       state = State::Off;
    uint32_t    nextInMs = 0;    // Waiting, HeldAirtime: from BeaconsChanged::nowMs; 0: now
    uint32_t    lastEpoch = 0;   // when it was last sent, wall-clock seconds; 0: never, or not known
    std::string lastClock;       // that time as the core writes times
    std::string target;          // the target preset's channel ("LongFast")
    std::string region;          // the region in force
    bool operator==(const OwnBeacon &o) const {
        return state == o.state && nextInMs == o.nextInMs && lastEpoch == o.lastEpoch &&
               lastClock == o.lastClock && target == o.target && region == o.region;
    }
    bool operator!=(const OwnBeacon &o) const { return !(*this == o); }
};

// The beacons heard, and this node's own. Sent once the core runs and then, at
// most once a second, when they change; not as time passes.
struct BeaconsChanged {
    bool                     listening = false;   // the Listen setting: beacons are listed
    std::vector<HeardBeacon> heard;               // the latest first
    OwnBeacon                own;
    uint32_t                 nowMs = 0;           // the core's millis() as it was sent
};

// The current conditions where this node is (src/weather.h), from the weather
// server: a proxy that someone runs for it (docs/WEATHER.md). Every number is
// whole and in the units asked for, which follow the Units setting.
struct Weather {
    int         temp = 0;
    int         feels = 0;
    int         humidity = 0;    // percent
    int         wind = 0;
    int         gust = 0;
    int         windFrom = 0;    // the bearing it blows from, in degrees
    int         code = 0;        // the WMO weather code, 0-99
    bool        day = true;      // the sun is up there
    std::string tempUnit;        // "C" or "F"
    std::string windUnit;        // "km/h" or "mph"
    std::string sky;             // "Partly cloudy"
    std::string place;           // "Golden, CO"; empty when the server could not say
    double      lat = 0;         // the position asked about, rounded to 2 decimal places
    double      lon = 0;
    uint32_t    fetchedMs = 0;   // the core's millis() when it came
    bool operator==(const Weather &o) const {
        return temp == o.temp && feels == o.feels && humidity == o.humidity && wind == o.wind && gust == o.gust &&
               windFrom == o.windFrom && code == o.code && day == o.day && tempUnit == o.tempUnit &&
               windUnit == o.windUnit && sky == o.sky && place == o.place && lat == o.lat && lon == o.lon &&
               fetchedMs == o.fetchedMs;
    }
    bool operator!=(const Weather &o) const { return !(*this == o); }
};

// A weather fetch, and the reading there is: the Weather screen's
// (src/ui/20_beacons_mqtt.inc).
struct WeatherUpdate {
    enum class State {
        Fetching,
        Fetched,       // reading is the one just fetched, or one recent enough
        NoServer,      // no weather server is set
        BadServer,     // its address is not http://, or has no host
        NoNetwork,
        NoPosition,    // no GPS fix and no fixed position
        Unresolved,    // its name does not resolve, or did not lately
        Unreachable,   // nothing answered there
        ServerError,   // it answered with httpStatus
        BadReply,      // something answered, but not with a reading
    };
    State                  state = State::Fetching;
    int                    httpStatus = 0;   // ServerError
    std::optional<Weather> reading;          // otherwise, the last one fetched, if any
    uint32_t               nowMs = 0;        // the core's millis() as it was sent
};

// The terrain between this node and another (src/los.h), from the elevation
// server, against a straight line between their antennas: kLosSamples heights
// evenly along the way, the earth's bulge added.
struct LosProfile {
    enum class Verdict {
        Clear,      // the line clears the terrain, and 60% of its Fresnel zone
        Marginal,   // it clears the terrain, but not the Fresnel zone
        Blocked,    // the terrain rises above it
    };
    Verdict            verdict = Verdict::Clear;
    double             distanceM = 0;
    double             bearingDeg = 0;     // from this node, clockwise from north
    std::string        compass;            // that, as a point of the compass: "NE"
    double             minClearM = 0;      // the line's least height over the terrain; below 0, its depth under it
    double             worstAlongM = 0;    // how far from this node that is
    int                worstIndex = -1;    // the height there, in terrainM
    double             fresnelM = 0;       // the first Fresnel zone's radius where it is cut into most
    double             freqMhz = 0;        // the radio's, which the zone's size follows
    float              antennaSelfM = 0;   // the antennas, above the ground
    float              antennaPeerM = 0;
    double             selfM = 0;          // the same, above sea level: the line's ends
    double             peerM = 0;
    std::vector<float> terrainM;           // above sea level
};

// How the line of sight to a node is going: the Nodes screen's LOS
// (src/ui/16_node_locate.inc).
struct LosUpdate {
    enum class State {
        Fetching,
        Done,             // profile
        NoNode,           // the node is not on the node list
        NoPeerPosition,   // the node has not sent its position
        NoPosition,       // this node has no GPS fix and no fixed position
        SamePlace,        // the two are at the same position
        NoServer,         // no elevation server is set
        BadServer,        // its address is not http://, or has no host
        NoNetwork,
        Unreachable,      // nothing answered there, or the connection broke
        TimedOut,         // it did not answer in 20 seconds
        ServerError,      // it answered with code, an HTTP status
        BadReply,         // something answered, but not with elevations
        TooSparse,        // the elevations had too many gaps for this path
        Failed,           // the fetch could not run: code says why
    };
    uint32_t                  token = 0;   // lineOfSight()'s
    uint32_t                  nodeId = 0;
    State                     state = State::Fetching;
    int                       code = 0;
    std::optional<LosProfile> profile;
    bool                      imperial = false;   // the Units setting: miles and feet
};

// The most a count in the MQTT monitor reaches (kMqttMonitorCountMax): one
// there reads "at least this many".
constexpr uint32_t kMqttCountMax = 999999;

// A channel the MQTT monitor has seen traffic on: the <channel> of
// <root>/2/e/<channel>/<gateway>, its gateways merged.
struct MqttChannelCount {
    std::string channel;
    uint32_t    count = 0;   // up to kMqttCountMax
    bool operator==(const MqttChannelCount &o) const { return channel == o.channel && count == o.count; }
    bool operator!=(const MqttChannelCount &o) const { return !(*this == o); }
};

// What the MQTT monitor has counted under <root>/2/e/#, the LVGL MQTT Monitor
// screen's (src/ui/20_beacons_mqtt.inc), and its scan. Sent while it is open,
// twice a second at most, when something other than the time has changed.
struct MqttMonitorUpdate {
    // Why nothing can arrive, in the order it would have to be fixed. No "Wi-Fi
    // is off": Camillia keeps it on here, where the network is the system's.
    enum class Blocked {
        None,
        NoMemory,     // the channel table could not be had: nothing is counted
        BridgeOff,    // the MQTT Bridge setting is off
        NoNetwork,
        Connecting,   // no session with the broker yet
    };
    Blocked     blocked = Blocked::None;
    std::string root;     // the root topic
    std::string server;   // the broker
    std::vector<MqttChannelCount> channels;   // in the order first seen; 32 at most
    uint32_t    total = 0;       // every message counted, the channels past the list's included
    uint32_t    offList = 0;     // the messages on channels past the list's 32
    uint32_t    startedMs = 0;   // the core's millis() when the count started over
    bool        scanning = false;
    uint32_t    scanWindowMs = 0;   // scanning: how long it runs, from startedMs
    bool        saving = false;     // scanning, and writing it to savePath as it goes
    std::string savePath;
    std::string saveDir;            // where a scan is saved to
    // How long until another summary may be sent; 0: now. Not compared, as
    // nowMs is not: both move with time alone.
    uint32_t    sendWaitMs = 0;
    uint32_t    nowMs = 0;          // the core's millis() as it was sent
    bool operator==(const MqttMonitorUpdate &o) const {
        return blocked == o.blocked && root == o.root && server == o.server && channels == o.channels &&
               total == o.total && offList == o.offList && startedMs == o.startedMs && scanning == o.scanning &&
               scanWindowMs == o.scanWindowMs && saving == o.saving && savePath == o.savePath &&
               saveDir == o.saveDir;
    }
    bool operator!=(const MqttMonitorUpdate &o) const { return !(*this == o); }
};

// A scan's end, with its file's last write, or a file that could not be
// begun: the LVGL screen's notices.
struct MqttScanNote {
    enum class Kind {
        Done,        // it ran its time; the count goes on
        Stopped,     // ended early: by a reset, another scan, or the monitor closing
        NotSaving,   // it started, but its file could not be: it runs unsaved
    };
    enum class SaveError { None, NoStorage, NoFreeName, CannotWrite };
    Kind        kind = Kind::Done;
    uint32_t    windowMs = 0;   // how long it was to run
    // Its file, written a last time as the scan ended; empty when it was not
    // saved, or no name was free for it.
    std::string path;
    SaveError   error = SaveError::None;   // why the file could not be written
};

// A summary's send: sendMqttSummary()'s answer.
struct MqttSendResult {
    enum class Outcome {
        Sent,
        Failed,    // the radio refused it, or the text is not one to send
        NoRadio,   // the radio is not running
        Wait,      // one was sent in the last minute
    };
    Outcome  outcome = Outcome::Failed;
    int      channel = 0;   // the slot it was for
    uint32_t waitS = 0;     // Wait: the seconds left
};

// The Live feed: what the core logs of the traffic it sends and hears, and
// its notes, as the LVGL Live screen shows them (src/ui/18_live_tools_mecp.inc).
// Sent while it is open, when it has changed: ten times a second at most.
struct LiveFeedUpdate {
    // A new one when the feed has been emptied: a message's seq is the same
    // message only within one.
    uint32_t generation = 0;
    // Newest first. The core holds the last 50 lines, as wrapped for the LVGL
    // screen: the oldest message may have lost its last lines.
    std::vector<liveline::Message> messages;
};

// How many samples a chart holds: the newest, of each measure.
constexpr int kChartSamples = 60;

// The charts, the LVGL Tools screen's SNR/RSSI and ChUtil
// (src/ui/19_charts_home.inc): the samples since Camillia started, the last
// kChartSamples of each, oldest first. SNR and RSSI are one each for every
// packet heard; channel use and air time one each for every device telemetry
// report heard, as the node reporting measured them. Sent while a chart window
// is open, when a sample has come: four times a second at most.
struct ChartsUpdate {
    std::vector<float> snr;       // dB
    std::vector<float> rssi;      // dBm
    std::vector<float> chUtil;    // percent of the channel in use
    std::vector<float> airUtil;   // percent of the hour it transmitted
};

// A node Discovery lists.
struct DiscoveryNode {
    NodeName name;
    // dB: as this node heard it, for one heard directly; as `via` heard it, for
    // one only heard about. 0 in the other groups, which show none.
    float    snr = 0;
    NodeName via;   // heard about: the node whose neighbor report named it
    bool operator==(const DiscoveryNode &o) const { return name == o.name && snr == o.snr && via == o.via; }
    bool operator!=(const DiscoveryNode &o) const { return !(*this == o); }
};

// A preset a scan can retune to (src/mesh_channel_plan.h).
struct DiscoveryPreset {
    uint8_t     index = 0;
    std::string name;          // "Medium Fast"
    std::string channelName;   // its primary channel's name on the air: "MediumFast"
    uint8_t     sf = 0;
    float       bwKHz = 0;
    bool operator==(const DiscoveryPreset &o) const {
        return index == o.index && name == o.name && channelName == o.channelName && sf == o.sf &&
               bwKHz == o.bwKHz;
    }
};

// Discovery, the LVGL Tools screen's (src/ui/20_beacons_mqtt.inc): who this
// node has heard since the last Clear, by how far away they are, and the nodes
// it has only heard about, from the neighbor reports others send. After a
// preset scan, only what the radio heard on the scanned preset, until the next
// Clear or sweep. Sent while it is open, twice a second at most, when
// something other than the time has changed.
struct DiscoveryUpdate {
    std::vector<DiscoveryNode> direct;   // heard with no hop taken, at the SNR heard
    std::array<std::vector<DiscoveryNode>, 7> hops;   // [n - 1]: n hops away
    std::vector<DiscoveryNode> unknown;      // heard from, but the packet did not say how far
    std::vector<DiscoveryNode> heardAbout;   // in a neighbor report, but never heard from
    // Last heard through the MQTT bridge, which says nothing of what the radio
    // reaches. Only with the bridge on, and never after a scan.
    std::vector<DiscoveryNode> viaMqtt;
    bool        mqtt = false;   // the MQTT Bridge is on
    int         nodes = 0;      // on the node list, whenever heard
    int         reports = 0;    // the neighbor reports the groups are made from
    bool        scanView = false;   // the groups are a preset scan's: scanPreset's
    std::string scanPreset;
    // The wardrive log, while it is on.
    bool        wardrive = false;
    enum class Gps { Off, NoFix, Fix };
    Gps         gps = Gps::Off;
    unsigned    sats = 0;
    bool        logFull = false;
    uint32_t    logNodes = 0;
    uint32_t    logLines = 0;
    // What is running: a sweep, or a sweep on another preset, which has the
    // radio there until it ends.
    enum class Run { None, Sweep, Scan };
    Run         run = Run::None;
    std::string runPreset;      // Scan: its preset's name
    uint32_t    startedMs = 0;  // the core's millis() as it started
    uint32_t    windowMs = 0;   // how long it listens
    bool        saving = false; // written to savePath as it goes
    std::string savePath;
    // The presets a scan can retune to: those this radio and region allow,
    // but the one this node is on.
    std::vector<DiscoveryPreset> presets;
    std::string ownPreset;      // the preset this node is on; empty: its own modem settings
    std::string saveDir;        // where Save and a run's file go
    // Not compared: it moves with time alone.
    uint32_t    nowMs = 0;      // the core's millis() as it was sent
    bool operator==(const DiscoveryUpdate &o) const {
        return direct == o.direct && hops == o.hops && unknown == o.unknown && heardAbout == o.heardAbout &&
               viaMqtt == o.viaMqtt && mqtt == o.mqtt && nodes == o.nodes && reports == o.reports &&
               scanView == o.scanView && scanPreset == o.scanPreset && wardrive == o.wardrive && gps == o.gps &&
               sats == o.sats && logFull == o.logFull && logNodes == o.logNodes && logLines == o.logLines &&
               run == o.run && runPreset == o.runPreset && startedMs == o.startedMs && windowMs == o.windowMs &&
               saving == o.saving && savePath == o.savePath && presets == o.presets && ownPreset == o.ownPreset &&
               saveDir == o.saveDir;
    }
    bool operator!=(const DiscoveryUpdate &o) const { return !(*this == o); }
};

// What Discovery did, or why it would not: the LVGL screen's status line.
struct DiscoveryNote {
    std::string text;
    // A file it went to, said after text: "Saved to ~/…", or that it could not
    // be written.
    enum class File { None, Saved, NotWritten };
    File        file = File::None;
    std::string path;
    bool        error = false;   // something went wrong: shown until closed
};

// askDiscoveryRun()'s answer when a run may start: the window asks how long.
struct DiscoveryMayRun {
    bool scan = false;
};

// An MECP code, as the MECP form lists it (src/mecp.h).
struct MecpCode {
    std::string code;    // "M01"
    std::string label;   // "Injury"
};

// An MECP category and its codes, in the protocol's order.
struct MecpCategory {
    char                  letter = 0;   // 'M'
    std::string           name;         // "Medical"
    std::vector<MecpCode> codes;
};

// The MECP beacon, as the LVGL Tools screen's MECP form runs it
// (src/ui/18_live_tools_mecp.inc): a MAYDAY, B01, or for a drill a routine
// D01 B01, with this node's position and the time, sent at once and then every
// 5 minutes, every 15 after 6 hours and every 30 after a day. A drill stops
// itself five minutes after its third; stopping sends B03 (a drill D03 B03).
// Sent when it starts, sends and stops, and with each MecpForm.
struct MecpBeacon {
    bool        on = false;
    bool        drill = false;
    int         channel = 0;          // the slot it sends on
    unsigned    sends = 0;            // the B01s it has tried, a refused one too
    unsigned    sent = 0;             // those of them that went
    bool        lastFailed = false;   // the last of them did not go
    std::string nextClock;            // on: when the next goes (a drill's third: when it ends), as the
                                      // chat writes a time; "" while the clock is not set
    bool        endFailed = false;    // off: its B03 did not go
};

// What the MECP form offers, in the language the core runs in, and what it
// was last sent with: openMecp()'s answer.
struct MecpForm {
    std::vector<std::string>  severities;   // by mecp::Severity: MAYDAY first, Routine last
    std::vector<MecpCategory> categories;
    bool                      attach = true;   // the position and time, as last chosen
    int                       channel = 0;     // the slot last sent on; at first the primary
    bool                      hasPosition = false;   // there is a position to attach
    bool                      hasTime = false;       // the clock is set
    MecpBeacon                beacon;
};

// An MECP message from the form.
struct MecpMessage {
    int                      severity = 3;   // mecp::Severity: 0 MAYDAY to 3 Routine
    std::vector<std::string> codes;          // "M01", in order; one at least
    uint32_t                 pax = 0;        // the person count; 0: none
    bool                     attach = true;  // this node's position and the time, those known
    std::string              note;           // cut to fit
    int                      channel = 0;    // the slot it goes on
};

// What came of sendMecp(), or why startMecpBeacon() did not start one. A
// message that went shows in its channel's next ChatHistory.
struct MecpResult {
    enum class Outcome {
        Sent,
        Failed,    // the radio refused it
        NoRadio,   // the radio is not running
        Invalid,   // it could not be built
    };
    Outcome outcome = Outcome::Failed;
    bool    beacon = false;   // startMecpBeacon()'s
    int     channel = 0;
};

// A community setup from the web flasher's list (src/community_presets.h)
// that this device can take.
struct CommunityPresetOffer {
    int         index = -1;   // for applyCommunityPreset()
    std::string label;
    std::string area;         // the heading it is listed under
    std::string detail;       // its region, radio, channels and MQTT, in a line
    std::string summary;      // what applying it changes, and the community's notes
    std::string url;          // the community's own page; may be empty
};

// What openCommunityPresets() found, in the order to list them.
struct CommunityPresets {
    std::vector<CommunityPresetOffer> presets;
    std::string why;   // set when there are none to offer
};

// Why applyCommunityPreset() did not apply one, nothing changed.
struct CommunityPresetResult {
    std::string error;
};

// A line of the remote admin terminal (src/admin_client.h, Line).
struct AdminLine {
    enum class Kind {
        Echo,    // what was typed
        Info,    // progress
        Ok,
        Error,   // a failure, NAKs among them
        Plain,   // a command's output
    };
    Kind        kind = Kind::Plain;
    std::string text;
};

// The remote admin session (src/admin_client.h), the one the web config's
// terminal shares: openAdmin()'s answer, then each change to it, the web
// config's included.
struct AdminUpdate {
    enum class Transport { Auto, Rf, Mqtt };
    NodeName  node;
    bool      open = false;      // off: ended, by an exit or by the node refusing us
    bool      busy = false;      // a command waits for its answer
    bool      confirm = false;   // a destructive command waits for "confirm"
    Transport transport = Transport::Auto;
    std::vector<AdminLine> lines;    // oldest first: the last 40
    bool      opened = false;    // openAdmin()'s answer: to be shown
    bool      exited = false;    // ended by an exit sent with sendAdmin()
    std::vector<std::string> help;   // the commands, in openAdmin()'s answer
};

// A tile of the map (src/map_tiles.h): OpenStreetMap's z/x/y, 256 pixels
// square.
struct MapTileKey {
    int     zoom = 0;
    int32_t x = 0, y = 0;
    bool operator==(const MapTileKey &o) const { return zoom == o.zoom && x == o.x && y == o.y; }
    bool operator<(const MapTileKey &o) const {
        return zoom != o.zoom ? zoom < o.zoom : x != o.x ? x < o.x : y < o.y;
    }
};

// A tile mapTiles() was asked for.
struct MapTile {
    enum class Outcome {
        Loaded,      // png
        NoNetwork,   // not in the cache, and no network to fetch it: fetched once there is one
        Failed,      // the map server did not give it
    };
    uint32_t    token = 0;   // mapTiles()'s
    MapTileKey  key;
    Outcome     outcome = Outcome::Loaded;
    std::string png;         // 256 × 256
};

// What the Home view shows of this node beside the nodes, the charts and the
// messages: the LVGL Home dashboard's status band and hero
// (src/ui/05_sleep_lock.inc). Sent while it is open, the first at once, then
// when it changes; nowMs alone changing is no change.
struct HomeStatus {
    enum class Gps {
        Off,     // switched off, or there is none
        NoFix,
        Fix,
    };
    bool        clock12 = false;   // the Clock Format setting: "2:32 PM", else "14:32"
    std::string role;              // this node's role, as Preferences names it
    std::string version;           // Camillia's: "v6.16.0"
    Gps         gps = Gps::Off;
    int         sats = 0;          // satellites in view, while it is on
    bool        network = false;   // connected
    bool        battery = false;   // there is one, and batteryText is its charge
    std::string batteryText;       // "87%", or "3.92V", as the Battery Display setting has it
    // The last weather reading while it is under 2 hours old
    // (kWeatherGlanceMaxAgeMs), as the LVGL dashboard shows it.
    std::optional<Weather> weather;
    uint32_t    nowMs = 0;         // the core's millis() as it was sent, for weather->fetchedMs
    bool operator==(const HomeStatus &o) const {
        return clock12 == o.clock12 && role == o.role && version == o.version && gps == o.gps &&
               sats == o.sats && network == o.network && battery == o.battery &&
               batteryText == o.batteryText && weather == o.weather;
    }
    bool operator!=(const HomeStatus &o) const { return !(*this == o); }
};

// Camillia's theme, as the LVGL apps take it from the settings
// (applyUiThemePalette(), src/ui/02_theme_alerts.inc): the four colours it is
// built from, rgb565, and whether it is a light one. Sent once the core runs,
// then whenever the settings change it, from Preferences, web config or an
// imported config.
struct ThemeChanged {
    uint16_t bgMain = 0;
    uint16_t panelBg = 0;
    uint16_t panelAlt = 0;
    uint16_t accent = 0;
    bool     light = false;
    bool operator==(const ThemeChanged &o) const {
        return bgMain == o.bgMain && panelBg == o.panelBg && panelAlt == o.panelAlt && accent == o.accent &&
               light == o.light;
    }
    bool operator!=(const ThemeChanged &o) const { return !(*this == o); }
};

using CoreEvent = std::variant<BootStep, Started, TextReceived, ChatServerBatch, NodeChanged,
                               ChannelsChanged, DirectsChanged, ChatHistory, SendResult, NodesChanged,
                               ArchivedDetail, NodeActionResult, TraceUpdate, SettingsChanged, SettingResult,
                               ChatServerCheck, ChannelSettingsChanged, ChannelResult, Notice, BeaconsChanged,
                               SetupResult, WeatherUpdate, LosUpdate, MqttMonitorUpdate, MqttScanNote, MqttSendResult,
                               LiveFeedUpdate, ChartsUpdate, DiscoveryUpdate, DiscoveryNote, DiscoveryMayRun,
                               MecpForm, MecpBeacon, MecpResult, CommunityPresets, CommunityPresetResult,
                               AdminUpdate, MapTile, HomeStatus, ThemeChanged, MessageInfo>;

// Boots the core on its own thread and runs it until the process ends. wake is
// called from the core thread when events are waiting; it must be thread-safe
// (a Glib::Dispatcher's emit()). Call once.
void start(std::function<void()> wake);
// The events queued since the last call, oldest first.
std::vector<CoreEvent> takeEvents();
// Runs fn on the core thread, between two passes of core::service(), once the
// boot has finished.
void post(std::function<void()> fn);
// Saves what is pending and ends the process, from the core thread.
void quit();

// The conversation the window shows, and whether it can be seen: the window is
// active. Its ChatHistory follows, and while it can be seen what arrives in it
// is not counted unread.
void setView(ConversationId conv, bool visible);
// Answered with a SendResult; the message itself shows in the conversation's
// next ChatHistory.
void send(SendRequest req);
// Deletes the conversation with a node, its saved history with it.
void deleteDirect(uint32_t nodeId);
// Starts the conversation with a node if there is none. Answered with a
// NodeActionResult, after the DirectsChanged that lists it.
void openDirect(uint32_t nodeId);
// Asks the chat server for the messages missed here, or looks for one when
// none has been found: the Tools screen's Chat Server
// (src/ui/18_live_tools_mecp.inc). Answered with a ChatServerCheck.
void checkChatServer();
// The Tools screen's Announce: this node's info and position, and its
// telemetry, sent now rather than on their schedules. Not answered: they go
// as soon as the radio may send, between the core's other transmissions.
void announce();

// The Nodes screen's actions (src/ui/17_nodes_actions.inc). Each shows in the
// next NodesChanged; the requests and Ignore are answered with a
// NodeActionResult.
void setFavorite(uint32_t nodeId, bool favorite);
void setIgnored(uint32_t nodeId, bool ignored);
// Asks the node for its NodeInfo, or for its position.
void requestNodeInfo(uint32_t nodeId);
void requestPosition(uint32_t nodeId);
// How the message got here: over LoRa or MQTT, who relayed it, its signal.
// Answered with a MessageInfo.
void requestMessageInfo(uint32_t from, uint32_t packetId);
// Asks the node for the path to it and back, on the primary channel. Answered
// with TraceUpdates bearing the token it returns, until one started since
// takes its place.
uint32_t traceroute(uint32_t nodeId);
// Sends the node's NodeInfo once, as the node and zero-hop, so the nodes in
// range learn it: the Nodes screen's Share. One every 5 seconds.
void shareNode(uint32_t nodeId);
// Forgets the node: it is listed again when it is next heard.
void removeNode(uint32_t nodeId);
// An archived node's record, read again from the archive for its details.
// Answered with an ArchivedDetail.
void loadArchived(uint32_t nodeId);
// Puts an archived node back on the node list as it was archived, its
// position and key with it (src/ui/21_dm.inc). Answered with a
// NodeActionResult, after the NodesChanged that lists it. On a full list the
// node heard longest ago that is not a favorite is dropped to make room, as
// for a node newly heard.
void restoreNode(uint32_t nodeId);
// The key review's answers (src/ui/21_dm.inc) to a node's new key
// (NodeInfo::keyChanged): Accept makes it the node's key; Reject keeps the old
// one, and that new key is not raised again until Camillia restarts. `key` is
// the new key as shown: if another has come since, nothing is done. Answered
// with a NodeActionResult.
void acceptKey(uint32_t nodeId, const PublicKey &key);
void rejectKey(uint32_t nodeId, const PublicKey &key);

// Answered with a SettingResult, unless the change restarts Camillia.
void setSetting(SettingChange change);
// The channel editor's save (src/ui/10_cfg_channels.inc), with what only web
// config sets there: whether the channel is on, and its MQTT traffic.
// Answered with a ChannelResult.
void saveChannel(ChannelSetting channel);
// Clears it, then restarts Camillia; with nothing ticked, does nothing.
void clearData(ClearData what);

// Started::setup's ways out, onboardingFinalize() and onboardingAcceptImport()
// (src/ui/23_ota_onboarding.inc): the answers saved, or the file's settings,
// channels and keys taken instead, then Camillia restarted, set up. Answered
// with a SetupResult only when it could not be done.
void setUp(SetupAnswer answer);
void importSetup(std::string path);

// Forgets the beacons heard, as the Beacons screen's Clear does
// (src/ui/20_beacons_mqtt.inc): listed again only when they come again. Shows
// in the next BeaconsChanged.
void clearBeacons();

// The weather where this node is, as the Weather screen gets it on opening
// (force false): the last reading while it is recent enough, under 10 minutes
// old and for the same place, units and server, otherwise a fetch. Refresh
// (force true) fetches all the same. Answered with a WeatherUpdate, and while
// it fetches, another when the fetch ends.
void fetchWeather(bool force);

// The line of sight to a node, as the Nodes screen's LOS works it out: the
// terrain between the two, from the elevation server, against a line between
// antennas 2 m up at each end. Answered with LosUpdates bearing the token it
// returns, Fetching and then the outcome, until one asked for since takes its
// place. One fetch runs at a time: one for another path waits for it, and
// what it brings is dropped.
uint32_t lineOfSight(uint32_t nodeId);
// Nothing more is sent for the token, its fetch let run.
void cancelLineOfSight(uint32_t token);

// A map's tiles, as the Nodes screen's Locate gets them
// (src/ui/16_node_locate.inc): each from the tile cache, else from the map
// server while there is a network, and then kept in the cache. Answered with
// a MapTile for each, bearing the token it returns, until one asked for since
// takes its place: the cached ones as they are read, the rest as they are
// fetched, one at a time, in the order given.
uint32_t mapTiles(std::vector<MapTileKey> tiles);
// Nothing more is sent for the token, a fetch running let run.
void cancelMapTiles(uint32_t token);

// The MQTT monitor, as the LVGL screen runs it: counting from when it opens
// until it closes, and from nothing again on a reset. Closing it, or a reset,
// ends a scan running, after its file's last write. Answered with
// MqttMonitorUpdates while it is open, and an MqttScanNote when a scan ends.
void openMqttMonitor();
void closeMqttMonitor();
void resetMqttMonitor();
// A reset, then a scan of windowMs: when it is over, the count goes on, and an
// MqttScanNote says so. With save, it is written as it goes to a new file in
// MqttMonitorUpdate::saveDir. Nothing is done while the monitor is closed.
void startMqttScan(uint32_t windowMs, bool save);
// Sends text, the monitor's summary, on the channel slot: one a minute.
// Answered with an MqttSendResult; the message shows in the channel's next
// ChatHistory.
void sendMqttSummary(int channel, std::string text);

// The Live feed. Answered with LiveFeedUpdates while it is open, the first at
// once.
void openLiveFeed();
void closeLiveFeed();
// Empties it, as the Live screen's Clear does; what is logged after shows in
// the next LiveFeedUpdate.
void clearLiveFeed();

// The charts, for each window that shows them: answered with ChartsUpdates,
// the first at once, until each openCharts() has had its closeCharts().
void openCharts();
void closeCharts();

// The Home view: answered with HomeStatus while it is open, the first at once.
// While it is, the weather is fetched as the LVGL Home dashboard fetches it:
// once a minute it looks, and fetches when the last reading is 10 minutes old,
// or for other units, another server or another place, while there is a
// network and a position. Such a fetch tells the Weather window of a reading
// it brings, and of nothing else: it is not the window's to fail.
void openHome();
void closeHome();

// Discovery, as the LVGL Tools screen runs it (src/ui/20_beacons_mqtt.inc).
// Answered with DiscoveryUpdates while it is open, the first at once, and a
// DiscoveryNote for what a call did or why it was refused. Closing it brings
// the radio home from a scan; a sweep runs on.
void openDiscovery();
void closeDiscovery();
// Whether a sweep, or a scan, may start now: answered with a DiscoveryMayRun,
// or a DiscoveryNote saying why not.
void askDiscoveryRun(bool scan);
// One NodeInfo request to the mesh, up to 3 hops, then windowMs of listening;
// one a minute. With save, written as it goes to a new file in
// DiscoveryUpdate::saveDir.
void startDiscoverySweep(uint32_t windowMs, bool save);
// The same on another preset: the radio retunes there, its list cleared, and
// comes home when the window closes, the run is cancelled or Discovery closes.
// The groups then stay the scan's until a Clear or sweep.
void startPresetScan(uint8_t preset, uint32_t windowMs, bool save);
// Cancels a run, keeping what it heard; with none running, clears the groups,
// to fill again from what is heard from now on.
void stopOrClearDiscovery();
// The groups and the neighbor reports, to a new file in
// DiscoveryUpdate::saveDir.
void saveDiscovery();

// The LVGL Tools screen's MECP form (src/ui/18_live_tools_mecp.inc): what it
// offers. Answered with an MecpForm.
void openMecp();
// Answered with an MecpResult. Nothing is asked here: the form asks before a
// MAYDAY.
void sendMecp(MecpMessage msg);
// The beacon on a channel slot, unless one is on; the form asks before a
// MAYDAY's. Answered with an MecpBeacon, or an MecpResult saying why it did
// not start.
void startMecpBeacon(bool drill, int channel);
// Ends it, sending its B03. Answered with an MecpBeacon.
void stopMecpBeacon();

// The LVGL Config screen's Community Preset: the web flasher's community
// setups this device can take. Answered with CommunityPresets.
void openCommunityPresets();
// One of them (CommunityPresetOffer::index): its region, radio, channels and
// MQTT replace these, messages and non-favorite nodes are cleared, and
// Camillia restarts, to say so (Notice). Nothing is asked here: the window
// asks first. Answered only when it is not applied, with a
// CommunityPresetResult.
void applyCommunityPreset(int index);

// The LVGL Nodes screen's Admin (src/ui/27_rx_relay.inc): the remote admin
// terminal on a node of the admin peer list (NodeInfo::adminPeer), in the one
// session, which the web config's terminal shares. One open on the node goes
// on as it was; one on another node ends. Answered with an AdminUpdate, or a
// Notice when the node is not one to administer.
void openAdmin(uint32_t nodeId);
// A line typed into the terminal, for the session open. Answered with
// AdminUpdates.
void sendAdmin(std::string line);

}  // namespace corehost
