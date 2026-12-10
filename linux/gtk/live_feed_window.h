// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's Live feed: what the core logs of the traffic it sends and
// hears, and its notes, the newest first, from the core's
// corehost::LiveFeedUpdate. The LVGL Live screen (src/ui/14_live.inc,
// src/ui/18_live_tools_mecp.inc): each line in words and in its kind's
// colours, on the screen's dark canvas whatever the theme; a filter to one
// kind of traffic, and MQTT's left out if asked, both put back as it closes;
// and Clear, which empties the feed.
#include <giomm/simpleaction.h>
#include <giomm/simpleactiongroup.h>
#include <glibmm/main.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/window.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>

#include "core_host.h"

class LiveRow;

class LiveFeedWindow : public Gtk::Window {
public:
    explicit LiveFeedWindow(Gtk::Window &parent);
    ~LiveFeedWindow() override;

    // From the core, while it is open.
    void setUpdate(const corehost::LiveFeedUpdate &u);

private:
    void pickFilter(const Glib::ustring &key);
    void toggleMqtt();
    // The filter's effect: the rows shown, the subtitle and the empty text,
    // and the view back at the top, as the LVGL screen goes there.
    void filterChanged();
    bool shows(const LiveRow &row) const;
    void clear();
    void showEmpty();
    void dropRows();
    // Where the reader is, kept as lines come in above: the row at the top of
    // the view, unless that is the top of the feed, which follows the newest.
    void notePlace();
    void keepPlace();
    Glib::RefPtr<Gtk::CssProvider> rowCss(const liveline::Message &m, liveline::Class kind);
    bool onKey(GdkEventKey *e);

    Gtk::HeaderBar      m_header;
    Gtk::MenuButton     m_filterButton;
    Gtk::Box            m_filterLabel{Gtk::ORIENTATION_HORIZONTAL, 4};
    Gtk::Label          m_filterText;
    Gtk::Image          m_filterArrow;
    Gtk::Button         m_clear;
    Gtk::ScrolledWindow m_scroll;
    Gtk::ListBox        m_list;
    Gtk::Box            m_empty{Gtk::ORIENTATION_VERTICAL, 6};
    Gtk::Label          m_emptyTitle;
    Gtk::Label          m_emptyText;
    Glib::RefPtr<Gio::SimpleActionGroup> m_actions;
    Glib::RefPtr<Gio::SimpleAction>      m_filterAction;   // live.filter: the kind shown
    Glib::RefPtr<Gio::SimpleAction>      m_mqttAction;     // live.mqtt: MQTT's traffic shown
    liveline::Filter    m_filter = liveline::Filter::All;
    bool                m_noMqtt = false;
    bool                m_cleared = false;   // "Live feed cleared", for a moment after Clear
    sigc::connection    m_clearedTimer;
    bool                m_haveGeneration = false;
    uint32_t            m_generation = 0;
    bool                m_anchored = false;   // a place to keep: m_anchorSeq's row, m_anchorOffset into it
    int                 m_anchorSeq = 0;
    double              m_anchorOffset = 0;
    // One a colour pair, shared by the rows in it.
    std::map<std::string, Glib::RefPtr<Gtk::CssProvider>> m_css;
    // The list's rows, by liveline::Message::seq, owned here.
    std::map<int, std::unique_ptr<LiveRow>> m_rows;
};
