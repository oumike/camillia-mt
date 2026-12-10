// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's Weather: the current conditions where this node is, from the
// weather server, as the core's corehost::WeatherUpdate brings them. The LVGL
// Weather screen (src/ui/20_beacons_mqtt.inc). Opened, it shows the last
// reading while that is recent enough and fetches one otherwise; Refresh
// fetches. A reading stays shown, with its age, when a refresh fails.
#include <glib.h>
#include <glibmm/main.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/grid.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/separator.h>
#include <gtkmm/spinner.h>
#include <gtkmm/stack.h>
#include <gtkmm/window.h>

#include "core_host.h"

class WeatherWindow : public Gtk::Window {
public:
    explicit WeatherWindow(Gtk::Window &parent);
    ~WeatherWindow() override;

    // From the core; receivedAt is when it came, by g_get_monotonic_time().
    void setWeather(const corehost::WeatherUpdate &u, gint64 receivedAt);

private:
    enum Fact { kFeels, kHumidity, kWind, kGust, kFactCount };

    void showReading(const corehost::Weather &w);
    // Where the reading is for, and how old it is, as time passes.
    bool tick();
    bool onKey(GdkEventKey *e);
    void refresh();

    Gtk::HeaderBar m_header;
    Gtk::Button    m_refresh;
    Gtk::Stack     m_stack;
    // A reading: the sky and the temperature, then the rest of it.
    Gtk::ScrolledWindow m_scroll;
    Gtk::Box       m_page{Gtk::ORIENTATION_VERTICAL, 12};
    Gtk::Box       m_hero{Gtk::ORIENTATION_HORIZONTAL, 18};
    Gtk::Image     m_icon;
    Gtk::Box       m_heroText{Gtk::ORIENTATION_VERTICAL};
    Gtk::Label     m_temp;
    Gtk::Label     m_sky;
    Gtk::Separator m_rule{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Grid      m_facts;
    Gtk::Label     m_keys[kFactCount];
    Gtk::Label     m_values[kFactCount];
    Gtk::Box       m_status{Gtk::ORIENTATION_VERTICAL, 4};
    Gtk::Label     m_where;       // where it is for, and how old it is
    Gtk::Label     m_issue;       // why it was not refreshed
    Gtk::Label     m_issueText;   // and what to do about it; or that it is being
    // No reading yet: fetching one, or why there is none.
    Gtk::Box       m_empty{Gtk::ORIENTATION_VERTICAL, 12};
    Gtk::Spinner   m_spinner;
    Gtk::Label     m_emptyTitle;
    Gtk::Label     m_emptyText;
    double         m_lat = 0, m_lon = 0;
    gint64         m_fetchedMono = 0;   // when the reading came, by g_get_monotonic_time()
    bool           m_fetching = false;
    sigc::connection m_timer;
};
