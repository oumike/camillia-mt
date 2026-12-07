// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The mesh core on a thread of its own, for camillia-gtk (issue #180).
//
// The core and the firmware sources behind it are single-threaded and built
// against the Arduino shims (app/shim); the GTK side never calls them or reads
// their state. It starts the core here, takes what the core reports as
// CoreEvents, which own their data, and hands work to the core thread with
// post(). This header is the only one both sides include.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <variant>
#include <vector>

// By path, so the GTK sources need none of the firmware's include directories.
// It is Arduino-free.
#include "../../src/core/core_events.h"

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

// The boot has finished and the core is running.
struct Started {
    NodeName self;
    bool     radioReady = false;
};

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
    bool operator==(const ChannelInfo &o) const {
        return index == o.index && name == o.name && unread == o.unread && muted == o.muted;
    }
};

// The channels there are to chat on, in slot order. Sent once the core runs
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
    bool operator==(const NodeInfo &o) const {
        return name == o.name && favorite == o.favorite && ignored == o.ignored &&
               hasKey == o.hasKey && signer == o.signer && keyChanged == o.keyChanged &&
               role == o.role && licensed == o.licensed && heardMs == o.heardMs &&
               viaMqtt == o.viaMqtt && hops == o.hops && snr == o.snr && channel == o.channel &&
               hasPosition == o.hasPosition && latI == o.latI && lonI == o.lonI && alt == o.alt &&
               distanceM == o.distanceM && hasDevice == o.hasDevice && battery == o.battery &&
               voltage == o.voltage && chUtil == o.chUtil && airUtil == o.airUtil &&
               hasEnvironment == o.hasEnvironment && temperatureC == o.temperatureC &&
               humidityPct == o.humidityPct && pressureHpa == o.pressureHpa;
    }
    bool operator!=(const NodeInfo &o) const { return !(*this == o); }
};

// The nodes the core knows, in its order: the favourites, then the ones that
// have named themselves, then the latest heard (NodeDB::getByRank()). Sent
// once the core runs and then, at most once a second, when it changes.
struct NodesChanged {
    std::vector<NodeInfo> nodes;
    uint32_t nowMs = 0;        // the core's millis() as it was sent, for heardMs
    bool     imperial = false; // the display units setting: miles, feet, °F, inHg
};

// What came of a node action.
struct NodeActionResult {
    enum class Action { RequestInfo, RequestPosition, Ignore, OpenDirect };
    enum class Outcome {
        Done,
        Failed,    // the radio refused it
        NoRadio,   // the radio is not running
        Full,      // no room: the ignore list, or the conversations (Ignore, OpenDirect)
    };
    uint32_t node = 0;
    Action   action = Action::RequestInfo;
    Outcome  outcome = Outcome::Failed;
};

// One setting as the Preferences window lists it. The core thread owns the
// settings (settings_store.cpp): what each holds, what a change to it does and
// when it can be changed. The window shows them and asks for changes.
struct Setting {
    enum class Kind { Toggle, Choice, Text, Info, Action };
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
    std::string placeholder;                // Text: what empty means
    size_t      maxBytes = 0;               // Text: the most it holds; 0 = no limit
    bool        masked = false;             // Text: a password
    bool        restarts = false;           // a change restarts Camillia
    std::string warning;                    // shown, and agreed to, before a change
    bool        enabled = true;
    std::string disabledWhy;                // why not, when not enabled
    bool operator==(const Setting &o) const {
        return id == o.id && page == o.page && group == o.group && title == o.title &&
               subtitle == o.subtitle && kind == o.kind && on == o.on && options == o.options &&
               index == o.index && value == o.value && action == o.action &&
               placeholder == o.placeholder && maxBytes == o.maxBytes && masked == o.masked &&
               restarts == o.restarts && warning == o.warning && enabled == o.enabled &&
               disabledWhy == o.disabledWhy;
    }
    bool operator!=(const Setting &o) const { return !(*this == o); }
};

// The settings, in the order the window lists them. Sent once the core runs
// and then, at most once a second, when one of them changes.
struct SettingsChanged {
    std::vector<Setting> settings;
};

// A change to one setting: `on` for a toggle, `index` into its options for a
// choice, `text` for a text setting. An action's is its id alone.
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

using CoreEvent = std::variant<BootStep, Started, TextReceived, NodeChanged, ChannelsChanged,
                               DirectsChanged, ChatHistory, SendResult, NodesChanged,
                               NodeActionResult, SettingsChanged, SettingResult, ChatServerCheck>;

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

// The Nodes screen's actions (src/ui/17_nodes_actions.inc). Each shows in the
// next NodesChanged; the requests and Ignore are answered with a
// NodeActionResult.
void setFavorite(uint32_t nodeId, bool favorite);
void setIgnored(uint32_t nodeId, bool ignored);
// Asks the node for its NodeInfo, or for its position.
void requestNodeInfo(uint32_t nodeId);
void requestPosition(uint32_t nodeId);
// Forgets the node: it is listed again when it is next heard.
void removeNode(uint32_t nodeId);

// Answered with a SettingResult, unless the change restarts Camillia.
void setSetting(SettingChange change);

}  // namespace corehost
