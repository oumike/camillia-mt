// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's Beacons: the beacons heard from other meshes, a card each and
// the latest first, under what this node's own beacon is doing, from the
// core's corehost::BeaconsChanged. The LVGL Beacons screen
// (src/ui/20_beacons_mqtt.inc). A beacon is only read here, never applied;
// Clear forgets them.
#include <glib.h>
#include <glibmm/main.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/separator.h>
#include <gtkmm/window.h>

#include <memory>
#include <vector>

#include "core_host.h"

class BeaconCard;

class BeaconsWindow : public Gtk::Window {
public:
    explicit BeaconsWindow(Gtk::Window &parent);
    ~BeaconsWindow() override;

    // From the core; receivedAt is when it came, by g_get_monotonic_time().
    void setBeacons(const corehost::BeaconsChanged &ev, gint64 receivedAt);

private:
    void showOwn();
    // The cards' ages and the own beacon's countdown, as time passes.
    bool tick();
    bool onKey(GdkEventKey *e);

    Gtk::HeaderBar      m_header;
    Gtk::Button         m_clear;
    Gtk::Box            m_box{Gtk::ORIENTATION_VERTICAL};
    Gtk::Label          m_own;
    Gtk::Separator      m_separator{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::ScrolledWindow m_scroll;
    Gtk::ListBox        m_list;
    Gtk::Box            m_empty{Gtk::ORIENTATION_VERTICAL, 12};
    Gtk::Label          m_emptyTitle;
    Gtk::Label          m_emptyText;
    std::vector<std::unique_ptr<BeaconCard>> m_cards;   // the list's rows, owned here
    corehost::BeaconsChanged m_beacons;                  // as last sent
    gint64              m_dueMono = 0;   // when the own beacon's next try is: Waiting, HeldAirtime
    sigc::connection    m_timer;
};
