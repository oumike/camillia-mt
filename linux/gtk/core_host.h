// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The mesh core on a thread of its own, for camillia-gtk (issue #180).
//
// The core and the firmware sources behind it are single-threaded and built
// against the Arduino shims (app/shim); the GTK side never calls them or reads
// their state. It starts the core here, takes what the core reports as
// CoreEvents, which own their data, and hands work to the core thread with
// post(). This header is the only one both sides include.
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

using CoreEvent = std::variant<BootStep, Started, TextReceived, NodeChanged>;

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

}  // namespace corehost
