// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// What the core thread's own modules share (core_host.cpp, chat_store.cpp).
// Compiled with the firmware sources; the GTK side never includes it.
#include "core_host.h"

namespace corehost {

// core_host.cpp
void     push(CoreEvent ev);
NodeName nodeName(uint32_t id);

}  // namespace corehost

// chat_store.cpp: what the LVGL UI does with the texts the core receives, done
// for camillia-gtk, and the conversations put together for its chat view.
namespace chatstore {

void fileText(const core::TextMessage &m);
void fileRouting(const core::RoutingResult &r);
// Once per pass of the core's loop: pushes what changed since the last time.
void service(uint32_t nowMs);
void setView(const corehost::ConversationId &conv, bool visible);
void send(const corehost::SendRequest &req);
void deleteDirect(uint32_t nodeId);

}  // namespace chatstore
