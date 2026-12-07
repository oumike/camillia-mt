// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's window. A placeholder until the screens come (issue #180):
// who this node is, whether its radio is up and how many nodes it knows, over
// a log of the text messages it hears.
#include <gtkmm/applicationwindow.h>
#include <gtkmm/box.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/textview.h>

#include <string>

#include "core_host.h"

class MainWindow : public Gtk::ApplicationWindow {
public:
    MainWindow();
    // An event from the core, on the GTK main thread.
    void apply(const corehost::CoreEvent &ev);

private:
    void showStatus();
    void appendLine(const std::string &line);

    Gtk::Box                       m_box{Gtk::ORIENTATION_VERTICAL};
    Gtk::Label                     m_status;
    Gtk::ScrolledWindow            m_scroll;
    Gtk::TextView                  m_log;
    Glib::RefPtr<Gtk::TextBuffer::Mark> m_logEnd;

    bool               m_started = false;
    corehost::NodeName m_self;
    bool               m_radioReady = false;
    int                m_nodeCount = 0;
};
