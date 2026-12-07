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
    int      nodeCount = 0;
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
    int      nodeCount = 0;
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

using CoreEvent = std::variant<BootStep, Started, TextReceived, NodeChanged, ChannelsChanged,
                               DirectsChanged, ChatHistory, SendResult>;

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

}  // namespace corehost
