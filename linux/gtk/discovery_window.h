// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's Discovery: who the radio has heard since the last Clear, by
// how far away they are, and the nodes it has only heard about, from the
// neighbor reports others send, as the core's corehost::DiscoveryUpdate groups
// them: the LVGL Tools screen (src/ui/20_beacons_mqtt.inc). Sweep asks the
// mesh who is there and listens for a set time; Scan does that on another
// preset, the radio retuned there until it ends, and the window stays in front
// until then. Either can be saved to a file as it goes; Save writes one now.
#include <glib.h>
#include <glibmm/main.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/dialog.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/infobar.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/progressbar.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/separator.h>
#include <gtkmm/window.h>

#include <memory>
#include <string>
#include <vector>

#include "core_host.h"

class DiscoveryWindow : public Gtk::Window {
public:
    explicit DiscoveryWindow(Gtk::Window &parent);
    ~DiscoveryWindow() override;

    // From the core; receivedAt is when it came, by g_get_monotonic_time().
    void setUpdate(const corehost::DiscoveryUpdate &u, gint64 receivedAt);
    void showNote(const corehost::DiscoveryNote &n);
    // The core's yes to a run: how long, and for a scan, where.
    void mayRun(const corehost::DiscoveryMayRun &m);
    // A note there was no room for here: the window is closed. `error`:
    // something went wrong.
    sigc::signal<void, const std::string &, bool> &signal_note() { return m_signalNote; }

private:
    // A row of a group: a node, or with id 0 the group's "None".
    struct RowText {
        uint32_t    id = 0;
        std::string name;
        std::string nameTip;
        std::string detail;
        std::string detailTip;
    };
    struct Group {
        std::string          heading;
        std::vector<RowText> rows;
    };
    // A row's widgets, in m_groups, and where it is.
    struct RowWidgets {
        Gtk::ListBoxRow *row = nullptr;
        Gtk::Label      *name = nullptr;
        Gtk::Label      *detail = nullptr;
        size_t           group = 0;
        uint32_t         id = 0;
    };

    static std::vector<Group> groupsFor(const corehost::DiscoveryUpdate &u);
    static void fillRow(const RowWidgets &w, const RowText &t);
    // Nothing listed: as it opens, until the core answers, which it is about
    // to.
    void clearView();
    // The rows' texts changed in place while the groups list the same nodes;
    // otherwise the groups made again, the focus kept on the node it was on
    // and the page where it was scrolled to.
    void showGroups(std::vector<Group> groups);
    void removeGroups();
    // Up or Down past a group's first or last row: on into the next group's
    // list, as if the groups were one list; at either end, the page's end
    // brought into view.
    bool onListEdge(Gtk::ListBox &list, Gtk::DirectionType direction);
    void syncButtons();
    // The run's progress, as time passes.
    bool tick();
    bool onKey(GdkEventKey *e);
    // A note over the groups: one that went well goes by itself; an error
    // stays until closed. Closed, the main window's.
    void showNotice(const std::string &text, bool error);
    // Asks the core whether a run may start now: mayRun() if so, a note if
    // not.
    void ask(bool scan);
    void openSweep();
    void openScan();
    void stopOrClear();
    void save();

    Gtk::HeaderBar m_header;
    Gtk::Button    m_sweep;
    Gtk::Button    m_scan;
    Gtk::Button    m_save;
    Gtk::Button    m_clear;   // Cancel while a run is going
    Gtk::Box       m_body{Gtk::ORIENTATION_VERTICAL};
    Gtk::InfoBar   m_notice;
    Gtk::Label     m_noticeText;
    sigc::connection m_noticeTimer;
    sigc::signal<void, const std::string &, bool> m_signalNote;
    Gtk::ScrolledWindow m_scroll;
    Gtk::Box       m_page{Gtk::ORIENTATION_VERTICAL};
    Gtk::Label     m_scanNote;   // the groups are a scan's
    std::unique_ptr<Gtk::Box> m_groups;   // made again when they list other nodes
    std::vector<Group>        m_shown;    // what m_groups shows
    std::vector<RowWidgets>   m_rows;     // its rows, in order
    std::vector<Gtk::ListBox *> m_lists;  // its groups' lists, in order
    // Under them: the run, and the wardrive log.
    Gtk::Separator m_rule;
    Gtk::Box       m_footer{Gtk::ORIENTATION_VERTICAL, 6};
    Gtk::ProgressBar m_progress;
    Gtk::Label     m_wardrive;

    std::unique_ptr<Gtk::Dialog> m_dialog;   // Sweep's or Scan's, while it is open

    corehost::DiscoveryUpdate m_update;   // as last sent
    bool   m_haveUpdate = false;
    gint64 m_startedMono = 0;   // when the run started, by g_get_monotonic_time()
    // Kept for the session, as the LVGL screen keeps them: each run's length,
    // a minute for a sweep and 5 for a scan until one is picked, whether
    // either saves, and the preset last scanned.
    uint32_t m_sweepMs = 60000;
    uint32_t m_scanMs = 300000;
    bool     m_saveRun = false;
    int      m_scanPreset = -1;
    sigc::connection m_timer;
};
