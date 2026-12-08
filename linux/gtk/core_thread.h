// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// What the core thread's own modules share (core_host.cpp, chat_store.cpp,
// node_store.cpp, settings_store.cpp, beacon_store.cpp). Compiled with the
// firmware sources; the GTK side never includes it.
#include "core_host.h"

struct NodeEntry;

namespace corehost {

// core_host.cpp
void     push(CoreEvent ev);
NodeName nodeName(uint32_t id);
NodeName nodeName(const NodeEntry &e);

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
void openDirect(uint32_t nodeId);
void checkChatServer();
// An MECP message read out, as the LVGL apps draw it (issue #158): false, and
// nothing set, when the text is not one.
bool readMecp(const char *text, std::string &decoded, int &severity);

}  // namespace chatstore

// node_store.cpp: the node list for camillia-gtk's Nodes view, and what the
// view does with a node.
namespace nodestore {

// Once per pass of the core's loop, like chatstore::service().
void service(uint32_t nowMs);
void setFavorite(uint32_t nodeId, bool favorite);
void setIgnored(uint32_t nodeId, bool ignored);
void requestNodeInfo(uint32_t nodeId);
void requestPosition(uint32_t nodeId);
void removeNode(uint32_t nodeId);

}  // namespace nodestore

// settings_store.cpp: the settings for camillia-gtk's Preferences window, and
// what a change to each does.
namespace settingsstore {

// Once per pass of the core's loop, like chatstore::service().
void service(uint32_t nowMs);
// Once the core has started: what a change that restarted Camillia left to be
// said, as a corehost::Notice.
void started();
void set(const corehost::SettingChange &change);
void saveChannel(const corehost::ChannelSetting &channel);
void clearData(const corehost::ClearData &what);
// Whether messages that alert are to be desktop notifications: camillia-gtk's
// own setting, kept apart from the config the LVGL apps share.
bool notificationsOn();

}  // namespace settingsstore

// beacon_store.cpp: the mesh beacons for camillia-gtk's Beacons window.
namespace beaconstore {

// Once per pass of the core's loop, like chatstore::service().
void service(uint32_t nowMs);
void clear();

}  // namespace beaconstore
