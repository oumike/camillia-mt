// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's Line of Sight: whether the terrain between this node and
// another stands in the way of a line between their antennas, from the
// elevation server, as the core's corehost::LosUpdate brings it. The Nodes
// screen's LOS (src/ui/16_node_locate.inc): the verdict, the path drawn side
// on, and where it is tightest. Opened from a node's menu, it fetches; Refresh
// fetches again.
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/grid.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/spinner.h>
#include <gtkmm/stack.h>
#include <gtkmm/window.h>

#include <optional>
#include <string>

#include "core_host.h"

class LosWindow : public Gtk::Window {
public:
    explicit LosWindow(Gtk::Window &parent);

    // The line of sight to a node, fetched; name: the node's, as shown.
    void open(uint32_t nodeId, const std::string &name);
    // From the core.
    void setUpdate(const corehost::LosUpdate &u);

private:
    enum Fact { kDistance, kBearing, kAntennas, kFrequency, kFactCount };

    void fetch();
    void showProfile();
    void showEmpty(const std::string &title, const std::string &text, bool waiting);
    // A profile, and "Refreshing" under it, can need more height than the
    // window opened with.
    void growToFit();
    bool onDraw(const Cairo::RefPtr<Cairo::Context> &cr);
    bool onKey(GdkEventKey *e);
    std::string distanceText(double metres) const;
    std::string heightText(double metres) const;

    Gtk::HeaderBar m_header;
    Gtk::Button    m_refresh;
    Gtk::Stack     m_stack;
    // A profile: the verdict, the path, and the rest of it.
    Gtk::ScrolledWindow m_scroll;
    Gtk::Box       m_page{Gtk::ORIENTATION_VERTICAL, 12};
    Gtk::Label     m_verdict;   // markup
    Gtk::Label     m_detail;
    Gtk::DrawingArea m_plot;
    Gtk::Grid      m_facts;
    Gtk::Label     m_keys[kFactCount];
    Gtk::Label     m_values[kFactCount];
    Gtk::Label     m_refreshing;
    // No profile: fetching one, or why there is none.
    Gtk::Box       m_empty{Gtk::ORIENTATION_VERTICAL, 12};
    Gtk::Spinner   m_spinner;
    Gtk::Label     m_emptyTitle;
    Gtk::Label     m_emptyText;

    uint32_t    m_nodeId = 0;
    std::string m_name;
    uint32_t    m_token = 0;   // lineOfSight()'s, answered here; 0 while hidden
    bool        m_fetching = false;
    bool        m_imperial = false;
    std::optional<corehost::LosProfile> m_profile;   // m_nodeId's, shown
};
