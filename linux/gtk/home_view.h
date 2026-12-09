// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's Home view, the LVGL Home dashboard (src/ui/05_sleep_lock.inc,
// src/ui/19_charts_home.inc) on one page: the date, GPS, the network and the
// battery across the top, the wordmark, this node and the time beside the
// weather, the channel use and signal charts, the nodes heard last and longest
// ago, and the messages not read yet. Each card opens what it sums up. While
// it is mapped the core sends what it shows of this node and the weather
// (corehost::openHome) and the charts' samples (corehost::openCharts).
#include <cairomm/context.h>
#include <glibmm/main.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/listboxrow.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/separator.h>

#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "chart_window.h"
#include "core_host.h"

class HomeView : public Gtk::ScrolledWindow {
public:
    HomeView();
    ~HomeView() override;

    void setSelf(const corehost::NodeName &self);
    // receivedAt: g_get_monotonic_time() as it came, for the weather's age.
    void setStatus(const corehost::HomeStatus &s, gint64 receivedAt);
    void setCharts(const corehost::ChartsUpdate &u);
    // receivedAt: the same, for the nodes' ages.
    void setNodes(const corehost::NodesChanged &l, gint64 receivedAt);
    void setChannels(const std::vector<corehost::ChannelInfo> &channels);
    void setDirects(const std::vector<corehost::DirectInfo> &directs);
    // A message that came while its conversation was not being read: listed
    // until the conversation is.
    void addMessage(const corehost::TextReceived &t);

    sigc::signal<void, ChartWindow::Kind> &signal_chart() { return m_chartSignal; }
    sigc::signal<void> &signal_nodes() { return m_nodesSignal; }
    sigc::signal<void> &signal_weather() { return m_weatherSignal; }
    sigc::signal<void, corehost::ConversationId> &signal_conversation() { return m_conversationSignal; }

protected:
    void on_map() override;
    void on_unmap() override;

private:
    // A node card's row: the node's name and how long ago it was heard.
    using NodeRow = std::pair<std::string, std::string>;
    // A node heard: what to call it, and the core's millis() when.
    struct Heard {
        std::string name;
        uint32_t    heardMs = 0;
    };
    struct Message {
        corehost::ConversationId conv;
        uint32_t                 epoch = 0;
        std::string              where;   // "#Name", or "DM"
        std::string              sender;
        std::string              text;
    };

    void setLive(bool live);
    bool tick();
    void showClock();
    void showStatus();
    void showWeatherAge();
    void showNodes();
    void showMessages();
    bool unread(const corehost::ConversationId &conv) const;
    // Drops the channels' messages, or the conversations with nodes', that
    // have been read since: the core says of each in its own event.
    void prune(bool direct);
    std::string clockText(time_t when) const;
    void measure();
    bool drawChart(const Cairo::RefPtr<Cairo::Context> &cr, Gtk::DrawingArea &area, ChartWindow::Kind kind);
    bool drawNodes(const Cairo::RefPtr<Cairo::Context> &cr, Gtk::DrawingArea &area, const std::vector<NodeRow> &rows);
    static bool drawCamellia(const Cairo::RefPtr<Cairo::Context> &cr, Gtk::DrawingArea &area);

    Gtk::Box   m_page{Gtk::ORIENTATION_VERTICAL, 12};
    // The status band.
    Gtk::Box   m_band{Gtk::ORIENTATION_HORIZONTAL, 8};
    Gtk::Label m_date;
    Gtk::Box   m_gps{Gtk::ORIENTATION_HORIZONTAL, 2};
    Gtk::Image m_gpsIcon;
    Gtk::Label m_sats;
    Gtk::Image m_network;
    Gtk::Label m_battery;
    // The wordmark, a camellia either side.
    Gtk::Box         m_wordmark{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::DrawingArea m_flowers[2];
    Gtk::Label       m_title;
    Gtk::Separator   m_rule;
    // The hero: this node and the time, and the weather.
    Gtk::Box   m_hero{Gtk::ORIENTATION_HORIZONTAL, 12};
    Gtk::Box   m_nodeCell{Gtk::ORIENTATION_HORIZONTAL, 10};
    Gtk::Box   m_nodeReading{Gtk::ORIENTATION_VERTICAL};
    Gtk::Label m_name;
    Gtk::Label m_clock;
    Gtk::Label m_nodeDetail;
    Gtk::Box   m_wxCell;   // while there is a reading
    Gtk::Button m_wxButton;
    Gtk::Box   m_wxInner{Gtk::ORIENTATION_HORIZONTAL, 10};
    Gtk::Box   m_wxReading{Gtk::ORIENTATION_VERTICAL};
    Gtk::Box   m_wxSkyRow{Gtk::ORIENTATION_HORIZONTAL, 6};
    Gtk::Image m_wxIcon;
    Gtk::Label m_wxSky;
    Gtk::Label m_wxTemp;
    Gtk::Label m_wxDetail;
    // The charts.
    Gtk::Box         m_charts{Gtk::ORIENTATION_HORIZONTAL, 12};
    Gtk::Button      m_chartCards[2];   // Channel use, then SNR / RSSI
    Gtk::Label       m_chartValues[2];
    Gtk::DrawingArea m_chartAreas[2];
    // The nodes.
    Gtk::Box         m_nodeCards{Gtk::ORIENTATION_HORIZONTAL, 12};
    Gtk::Button      m_nodeButtons[2];   // Recently heard, then Longest silent
    Gtk::DrawingArea m_nodeAreas[2];
    // The messages.
    Gtk::Box     m_messageCard{Gtk::ORIENTATION_VERTICAL, 4};
    Gtk::ListBox m_messageList;
    Gtk::Label   m_noMessages;

    bool             m_live = false;
    sigc::connection m_timer;
    corehost::NodeName  m_self;
    bool                m_haveStatus = false;
    corehost::HomeStatus m_status;
    gint64              m_statusAt = 0;
    corehost::ChartsUpdate m_samples;
    std::vector<Heard>  m_heard;
    uint32_t            m_nodesNowMs = 0;
    gint64              m_nodesAt = 0;
    std::vector<NodeRow> m_nodeRows[2];   // as drawn
    std::vector<corehost::ChannelInfo> m_channels;
    std::vector<corehost::DirectInfo>  m_directs;
    std::deque<Message> m_messages;   // newest first
    struct ShownRow {
        Glib::ustring            markup;
        corehost::ConversationId conv;
        bool operator==(const ShownRow &o) const { return markup == o.markup && conv == o.conv; }
    };
    std::vector<ShownRow> m_shownRows;   // the message list's, in order
    // Its rows, owned here: gtkmm 3 does not delete a managed child that is
    // removed.
    std::vector<std::unique_ptr<Gtk::ListBoxRow>> m_rowWidgets;

    sigc::signal<void, ChartWindow::Kind> m_chartSignal;
    sigc::signal<void> m_nodesSignal;
    sigc::signal<void> m_weatherSignal;
    sigc::signal<void, corehost::ConversationId> m_conversationSignal;
};
