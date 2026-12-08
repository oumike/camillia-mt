// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's desktop notifications (GNotification): the messages that
// alert, said while the window is not active.
//
// A conversation shows its latest message, the one before withdrawn; a MAYDAY
// stays, urgent, until read. Each goes once its conversation is read, gone or
// muted. Open, its one button, shows the conversation; there is no default
// action, which wf-panel-pi, the CardputerZero's notification server, would
// draw as a button with no label.
//
// Each notification goes out under an id of its own. Sent again under one
// already used, GLib's freedesktop backend asks the server to replace that
// notification, which wf-panel-pi does by its text alone, and up to 1.36
// crashes on while the one replaced is still waiting to be shown
// (raspberrypi-ui/wf-panel-pi#55).
#include <giomm/application.h>
#include <giomm/icon.h>
#include <glibmm/main.h>

#include <cstdint>
#include <string>
#include <vector>

#include "core_host.h"

class Notifier {
public:
    ~Notifier() { m_flush.disconnect(); }

    // The app's action that Open activates, with target() of the conversation.
    static constexpr const char *kAction = "show-conversation";
    // "ch-3", "dm-1a2b3c4d".
    static std::string target(const corehost::ConversationId &conv);
    static bool parseTarget(const std::string &target, corehost::ConversationId &conv);

    // What arrived, shown once the events in hand have been applied: the
    // latest of each conversation.
    void add(const corehost::TextReceived &t);
    void add(const corehost::ChatServerBatch &b);
    // The conversation is being read.
    void read(const corehost::ConversationId &conv);
    // The conversations there are now: those gone, and muted channels, lose
    // theirs.
    void setChannels(const std::vector<corehost::ChannelInfo> &channels);
    void setDirects(const std::vector<corehost::DirectInfo> &directs);
    // As the app ends: none would open anything once it has.
    void withdrawAll();

private:
    struct Note {
        corehost::ConversationId conv;
        std::string title;
        std::string body;
        bool        urgent = false;   // a MAYDAY: kept until read
        std::string id;               // the one it was sent under
        gint64      sentUs = 0;       // when, g_get_monotonic_time()
    };
    void queue(Note n);
    void flush();
    // Withdraws what `keep` refuses, sent and still to be sent.
    template <typename Keep>
    void prune(Keep keep);
    void withdraw(const Note &n);

    std::vector<Note> m_pending;   // to be sent at the next idle
    std::vector<Note> m_shown;     // sent and not withdrawn
    sigc::connection  m_flush;
    bool              m_flushQueued = false;
    uint32_t          m_serial = 0;
    bool              m_iconChecked = false;
    Glib::RefPtr<Gio::Icon> m_icon;   // Camillia's, where the package installs it
};
