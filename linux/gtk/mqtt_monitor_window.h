// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's MQTT Monitor: the channels heard on the broker under
// <root>/2/e/#, and how many messages each has had, as the core's
// corehost::MqttMonitorUpdate counts them. The LVGL MQTT Monitor screen
// (src/ui/20_beacons_mqtt.inc). It counts only while it is open, from nothing
// each time it opens and on Reset. Scan counts for a set time, saved to a
// file as it goes if asked; Send puts the five busiest channels on a channel
// of the mesh, once a minute at most.
#include <glib.h>
#include <glibmm/main.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/dialog.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/infobar.h>
#include <gtkmm/label.h>
#include <gtkmm/liststore.h>
#include <gtkmm/progressbar.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/separator.h>
#include <gtkmm/spinner.h>
#include <gtkmm/stack.h>
#include <gtkmm/treemodelsort.h>
#include <gtkmm/treeview.h>
#include <gtkmm/window.h>

#include <memory>
#include <string>
#include <vector>

#include "core_host.h"

class MqttMonitorWindow : public Gtk::Window {
public:
    explicit MqttMonitorWindow(Gtk::Window &parent);
    ~MqttMonitorWindow() override;

    // From the core; receivedAt is when it came, by g_get_monotonic_time().
    void setUpdate(const corehost::MqttMonitorUpdate &u, gint64 receivedAt);
    void showScanNote(const corehost::MqttScanNote &n);
    void showSendResult(const corehost::MqttSendResult &r);
    // The channels a summary can be sent on: the ones there are to chat on.
    void setChannels(const std::vector<corehost::ChannelInfo> &channels);
    // A note there was no room for here: the window is closed. `error`:
    // something went wrong.
    sigc::signal<void, const std::string &, bool> &signal_note() { return m_signalNote; }

private:
    struct Columns : Gtk::TreeModelColumnRecord {
        Gtk::TreeModelColumn<int>           order;        // first seen: the core's order
        Gtk::TreeModelColumn<Glib::ustring> seen;         // order, from 1
        Gtk::TreeModelColumn<Glib::ustring> channel;
        Gtk::TreeModelColumn<std::string>   channelKey;   // g_utf8_collate_key()
        Gtk::TreeModelColumn<Glib::ustring> count;
        Gtk::TreeModelColumn<guint>         countKey;
        Columns() {
            add(order);
            add(seen);
            add(channel);
            add(channelKey);
            add(count);
            add(countKey);
        }
    };

    void buildTable();
    int  sortDirection();
    // Nothing counted, as it opens.
    void clearCount();
    // The rows made to match the count, in place.
    void syncRows(const std::vector<corehost::MqttChannelCount> &channels);
    // The page for no rows: why nothing has come, or that nothing has yet.
    void showEmpty(const corehost::MqttMonitorUpdate &u);
    // How long it has counted, by this clock.
    uint32_t countedMs() const;
    // The time counted, the scan's progress and Send's wait, as time passes.
    bool tick();
    bool onKey(GdkEventKey *e);
    // A note over the table: one that went well goes by itself; an error stays
    // until closed.
    void showNotice(const std::string &text, bool error);
    // Why a summary cannot be sent now; empty when it can.
    std::string sendBlocked() const;
    void openScan();
    void openSend();
    void reset();

    Gtk::HeaderBar m_header;
    Gtk::Button    m_scan;
    Gtk::Button    m_send;
    Gtk::Button    m_reset;
    Gtk::Box       m_body{Gtk::ORIENTATION_VERTICAL};
    Gtk::InfoBar   m_notice;
    Gtk::Label     m_noticeText;
    sigc::connection m_noticeTimer;
    sigc::signal<void, const std::string &, bool> m_signalNote;
    Gtk::Stack     m_stack;   // the channels, or m_empty
    Gtk::ScrolledWindow m_scroll;
    Gtk::TreeView  m_tree;
    Columns        m_cols;
    Glib::RefPtr<Gtk::ListStore>     m_store;
    Glib::RefPtr<Gtk::TreeModelSort> m_sort;
    std::vector<Gtk::TreeIter> m_rows;   // m_store's, in the core's order
    // No channels yet: why, or that none has come.
    Gtk::Box       m_empty{Gtk::ORIENTATION_VERTICAL, 12};
    Gtk::Spinner   m_spinner;
    Gtk::Label     m_emptyTitle;
    Gtk::Label     m_emptyText;
    // Under them: why nothing more can come, the scan, and what was counted
    // in how long.
    Gtk::Separator m_rule;
    Gtk::Box       m_footer{Gtk::ORIENTATION_VERTICAL, 6};
    Gtk::Label     m_issue;
    Gtk::ProgressBar m_progress;
    Gtk::Label     m_status;

    std::unique_ptr<Gtk::Dialog> m_dialog;   // Scan's or Send's, while it is open

    corehost::MqttMonitorUpdate m_update;   // as last sent
    bool   m_haveUpdate = false;
    gint64 m_startedMono = 0;     // when the count started, by g_get_monotonic_time()
    gint64 m_sendReadyMono = 0;   // when a summary may be sent again, the same way
    std::vector<corehost::ChannelInfo> m_channels;
    // Kept for the session, as the LVGL screen keeps them: the scan's length,
    // 5 minutes until one is picked, whether it saves, and the channel a
    // summary went to.
    uint32_t m_scanWindowMs = 300000;
    bool     m_saveScan = false;
    int      m_sendChannel = -1;
    sigc::connection m_timer;
};
