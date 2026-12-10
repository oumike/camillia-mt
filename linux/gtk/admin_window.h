// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's Remote Admin: a terminal on a node that takes administration
// from this one, by PKI admin messages, as the device's is
// (src/ui/27_rx_relay.inc). Its session is the core's (admin_store.cpp), which
// the web config's terminal shares, so each shows what was typed in the other.
// Opened from a node's menu, in Nodes, on a node on the admin peer list.
// Closed, it is only hidden: the session goes on, and its key with it, until
// `exit` ends it.
#include <gtkmm/box.h>
#include <gtkmm/entry.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/spinner.h>
#include <gtkmm/textview.h>
#include <gtkmm/togglebutton.h>
#include <gtkmm/window.h>

#include <map>
#include <string>
#include <vector>

#include "core_host.h"

class AdminWindow : public Gtk::Window {
public:
    explicit AdminWindow(Gtk::Window &parent);

    // From the core: shown when it answers an opening (u.opened), hidden when
    // an exit typed here has ended the session (u.exited).
    void setUpdate(const corehost::AdminUpdate &u);

private:
    void send();
    // Through the lines typed: +1 an older one, -1 a newer one.
    void recall(int delta);
    void showHelp(bool show);
    void paint();
    // The hanging indent of a line starting with `lead` spaces.
    Glib::RefPtr<Gtk::TextTag> indentTag(int lead);
    // The transcript's font: its characters' width, which the indents are in.
    void measure();
    bool onKey(GdkEventKey *e);

    Gtk::HeaderBar      m_header;
    Gtk::Spinner        m_spinner;
    Gtk::ToggleButton   m_helpButton;
    Gtk::Box            m_body{Gtk::ORIENTATION_HORIZONTAL, 0};
    Gtk::Box            m_terminal{Gtk::ORIENTATION_VERTICAL, 6};
    Gtk::ScrolledWindow m_scroll;
    Gtk::TextView       m_log;
    Glib::RefPtr<Gtk::TextTag>  m_tags[5];   // a corehost::AdminLine::Kind's colour
    std::map<int, Glib::RefPtr<Gtk::TextTag>> m_indentTags;   // by leading spaces
    Glib::RefPtr<Gtk::TextMark> m_end;
    Gtk::Entry          m_entry;
    // The commands, beside the transcript.
    Gtk::Box            m_helpPanel{Gtk::ORIENTATION_VERTICAL, 6};
    Gtk::Label          m_helpTitle;
    Gtk::ScrolledWindow m_helpScroll;
    Gtk::Label          m_help;
    int                 m_helpGrew = 0;   // what showing it added to the window's width

    int  m_charWidth = 8;
    int  m_lineHeight = 16;
    bool m_open = false;
    std::vector<corehost::AdminLine> m_lines;   // as painted
    std::vector<std::string> m_history;         // newest first
    int         m_historyPos = -1;              // -1: the line being typed
    std::string m_draft;                        // that line, while recall() shows another
};
