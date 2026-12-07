// SPDX-License-Identifier: GPL-3.0-or-later
#include "main_window.h"

#include <glib.h>
#include <stdio.h>
#include <time.h>

#include <string>
#include <variant>

namespace {

constexpr int kMaxLogLines = 500;

// Names and texts come off the air as they were sent; GTK takes only valid
// UTF-8.
Glib::ustring validUtf8(const std::string &s) {
    if (g_utf8_validate(s.data(), (gssize)s.size(), nullptr)) return s;
    gchar *fixed = g_utf8_make_valid(s.data(), (gssize)s.size());
    Glib::ustring out(fixed);
    g_free(fixed);
    return out;
}

std::string displayName(const corehost::NodeName &n) {
    char id[12];
    snprintf(id, sizeof id, "!%08x", (unsigned)n.id);
    if (n.longName.empty()) return id;
    if (n.shortName.empty()) return n.longName;
    return n.longName + " (" + n.shortName + ")";
}

std::string formatText(const corehost::TextReceived &t) {
    time_t when = t.epoch ? (time_t)t.epoch : time(nullptr);
    struct tm tm;
    localtime_r(&when, &tm);
    char hhmm[8];
    strftime(hhmm, sizeof hhmm, "%H:%M", &tm);

    std::string where;
    if (t.direct) {
        where = "DM";
    } else {
        where = "#" + (t.channel.empty() ? std::to_string(t.chanIdx) : t.channel);
    }
    std::string via;
    if (t.via == core::Transport::Mqtt) via = " (MQTT)";
    else if (t.via == core::Transport::ChatServer) via = " (chat server)";
    return std::string(hhmm) + "  " + where + "  " + displayName(t.from) + via + ": " + t.text;
}

}  // namespace

MainWindow::MainWindow() {
    set_title("Camillia");
    set_default_size(800, 480);

    m_status.set_xalign(0.0f);
    m_status.set_margin_start(12);
    m_status.set_margin_end(12);
    m_status.set_margin_top(8);
    m_status.set_margin_bottom(8);
    m_status.set_text("Starting");

    m_log.set_editable(false);
    m_log.set_cursor_visible(false);
    m_log.set_wrap_mode(Gtk::WRAP_WORD_CHAR);
    m_log.set_left_margin(12);
    m_log.set_right_margin(12);
    auto buf = m_log.get_buffer();
    m_logEnd = buf->create_mark(buf->end(), false);
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.add(m_log);

    m_box.pack_start(m_status, Gtk::PACK_SHRINK);
    m_box.pack_start(m_scroll, Gtk::PACK_EXPAND_WIDGET);
    add(m_box);
    show_all_children();
}

void MainWindow::apply(const corehost::CoreEvent &ev) {
    if (const auto *b = std::get_if<corehost::BootStep>(&ev)) {
        m_status.set_text(validUtf8("Starting: " + b->text));
    } else if (const auto *s = std::get_if<corehost::Started>(&ev)) {
        m_started = true;
        m_self = s->self;
        m_radioReady = s->radioReady;
        m_nodeCount = s->nodeCount;
        showStatus();
    } else if (const auto *t = std::get_if<corehost::TextReceived>(&ev)) {
        appendLine(formatText(*t));
    } else if (const auto *n = std::get_if<corehost::NodeChanged>(&ev)) {
        m_nodeCount = n->nodeCount;
        if (m_started) showStatus();
    }
}

void MainWindow::showStatus() {
    m_status.set_text(validUtf8(displayName(m_self) + "  ·  " +
                                (m_radioReady ? "radio ready" : "radio did not start") + "  ·  " +
                                std::to_string(m_nodeCount) + (m_nodeCount == 1 ? " node" : " nodes")));
}

void MainWindow::appendLine(const std::string &line) {
    auto buf = m_log.get_buffer();
    buf->insert(buf->end(), validUtf8(line + "\n"));
    // The buffer ends with an empty line after the last "\n".
    const int excess = buf->get_line_count() - 1 - kMaxLogLines;
    if (excess > 0) buf->erase(buf->begin(), buf->get_iter_at_line(excess));
    m_log.scroll_to(m_logEnd);
}
