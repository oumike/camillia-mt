// SPDX-License-Identifier: GPL-3.0-or-later
#include "notifier.h"

#include <ctype.h>
#include <errno.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>

#include <giomm/dbusconnection.h>
#include <giomm/notification.h>
#include <glibmm/fileutils.h>

#include <algorithm>
#include <utility>

#include "ui_util.h"

namespace {

// Where the package installs the desktop menu entry's icon
// (linux/CMakeLists.txt). wf-panel-pi loads an icon given by its path, and
// shows a stock one for a path it cannot load.
constexpr char kIconPath[] = "/usr/share/camillia/camillia.png";
// The most of a message a notification shows; wf-panel-pi wraps at 50.
constexpr size_t kBodyChars = 140;
// GLib's freedesktop backend can withdraw a notification only once the server
// has answered the Notify that sent it: a withdraw before then is lost. One
// sent less than this long ago is withdrawn again this much later.
constexpr unsigned kAnswerMs = 2000;

// A slot with no name is not listed (chatstore's channelList()).
std::string channelTitle(const std::string &name) {
    return name.empty() ? std::string("Camillia") : "#" + name;
}

}  // namespace

std::string Notifier::target(const corehost::ConversationId &conv) {
    char buf[16];
    if (conv.direct) snprintf(buf, sizeof(buf), "dm-%08x", (unsigned)conv.id);
    else snprintf(buf, sizeof(buf), "ch-%u", (unsigned)conv.id);
    return buf;
}

bool Notifier::parseTarget(const std::string &target, corehost::ConversationId &conv) {
    const bool direct = target.compare(0, 3, "dm-") == 0;
    if (!direct && target.compare(0, 3, "ch-") != 0) return false;
    const char *digits = target.c_str() + 3;
    if (!isxdigit((unsigned char)*digits)) return false;
    char *end = nullptr;
    errno = 0;
    const unsigned long id = strtoul(digits, &end, direct ? 16 : 10);
    if (*end || errno || id > 0xFFFFFFFFul) return false;
    conv.direct = direct;
    conv.id = (uint32_t)id;
    return true;
}

void Notifier::add(const corehost::TextReceived &t) {
    Note n;
    n.conv = {t.direct, t.direct ? t.from.id : (uint32_t)t.chanIdx};
    const std::string sender = ui::displayName(t.from);
    const std::string &text = t.decoded.empty() ? t.text : t.decoded;
    if (t.direct) {
        n.title = sender;
        n.body = t.reaction ? "Reacted " + text : text;
    } else {
        n.title = channelTitle(t.channel);
        n.body = sender + (t.reaction ? " reacted " : ": ") + text;
    }
    n.urgent = t.severity == corehost::kMecpMayday;
    queue(std::move(n));
}

void Notifier::add(const corehost::ChatServerBatch &b) {
    Note n;
    n.conv = {false, (uint32_t)b.chanIdx};
    n.title = channelTitle(b.channel);
    n.body = b.count == 1 ? std::string("1 missed message from the chat server")
                          : std::to_string(b.count) + " missed messages from the chat server";
    queue(std::move(n));
}

void Notifier::read(const corehost::ConversationId &conv) {
    prune([&conv](const Note &n) { return n.conv != conv; });
}

void Notifier::setChannels(const std::vector<corehost::ChannelInfo> &channels) {
    prune([&channels](const Note &n) {
        if (n.conv.direct) return true;
        for (const auto &c : channels) {
            if ((uint32_t)c.index == n.conv.id) return !c.muted;
        }
        return false;
    });
}

void Notifier::setDirects(const std::vector<corehost::DirectInfo> &directs) {
    prune([&directs](const Note &n) {
        if (!n.conv.direct) return true;
        for (const auto &d : directs) {
            if (d.node.id == n.conv.id) return true;
        }
        return false;
    });
}

void Notifier::withdrawAll() {
    m_pending.clear();
    if (auto app = Gio::Application::get_default()) {
        for (const Note &n : m_shown) app->withdraw_notification(n.id);
    }
    m_shown.clear();
}

// After the events in hand, so a burst sends each conversation's latest alone.
void Notifier::queue(Note n) {
    m_pending.erase(std::remove_if(m_pending.begin(), m_pending.end(),
                                   [&n](const Note &p) { return p.conv == n.conv && !p.urgent; }),
                    m_pending.end());
    m_pending.push_back(std::move(n));
    if (!m_flushQueued) {
        m_flushQueued = true;
        m_flush = Glib::signal_idle().connect([this] {
            flush();
            return false;
        });
    }
}

void Notifier::flush() {
    m_flushQueued = false;
    std::vector<Note> pending;
    pending.swap(m_pending);
    auto app = Gio::Application::get_default();
    // No session bus, no notification server: GLib would complain at each.
    if (!app || !app->get_dbus_connection()) return;
    if (!m_iconChecked) {
        m_iconChecked = true;
        if (Glib::file_test(kIconPath, Glib::FILE_TEST_IS_REGULAR)) m_icon = Gio::Icon::create(kIconPath);
    }
    for (Note &n : pending) {
        prune([&n](const Note &s) { return s.conv != n.conv || s.urgent; });
        n.id = target(n.conv) + "-" + std::to_string(++m_serial);
        auto notification = Gio::Notification::create(ui::validUtf8(n.title));
        notification->set_body(ui::preview(ui::validUtf8(n.body), kBodyChars));
        notification->set_priority(n.urgent ? Gio::NOTIFICATION_PRIORITY_URGENT : Gio::NOTIFICATION_PRIORITY_HIGH);
#if GLIB_CHECK_VERSION(2, 70, 0)
        g_notification_set_category(notification->gobj(), "im.received");
#endif
        if (m_icon) notification->set_icon(m_icon);
        notification->add_button("Open", std::string("app.") + kAction, Glib::ustring(target(n.conv)));
        app->send_notification(n.id, notification);
        n.sentUs = g_get_monotonic_time();
        m_shown.push_back(std::move(n));
    }
}

template <typename Keep>
void Notifier::prune(Keep keep) {
    m_pending.erase(std::remove_if(m_pending.begin(), m_pending.end(), [&keep](const Note &n) { return !keep(n); }),
                    m_pending.end());
    for (auto it = m_shown.begin(); it != m_shown.end();) {
        if (keep(*it)) {
            ++it;
        } else {
            withdraw(*it);
            it = m_shown.erase(it);
        }
    }
}

void Notifier::withdraw(const Note &n) {
    auto app = Gio::Application::get_default();
    if (!app) return;
    app->withdraw_notification(n.id);
    if (g_get_monotonic_time() - n.sentUs < (gint64)kAnswerMs * 1000) {
        Glib::signal_timeout().connect_once(
            [id = n.id] {
                if (auto again = Gio::Application::get_default()) again->withdraw_notification(id);
            },
            kAnswerMs);
    }
}
