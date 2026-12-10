// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's window, after a boot screen while the core starts: Home
// (HomeView), the LVGL Home dashboard; Chats, the channels and the
// conversations with nodes down the side and the conversation picked beside
// them; and Nodes (NodeView), switched between in the header bar. Beside them
// there, New Conversation (NodePicker) and the
// menu that checks the chat server, announces this node, sends MECP messages
// and starts the MECP beacon (MecpDialog), and opens Live Feed
// (LiveFeedWindow), SNR / RSSI and Channel Use (ChartWindow), Discovery
// (DiscoveryWindow), Node Map (MapWindow), Beacons (BeaconsWindow), Weather
// (WeatherWindow), MQTT Monitor (MqttMonitorWindow) and Preferences
// (PrefsWindow). A bar says while the beacon runs. A node's menu, in Nodes,
// opens Locate (MapWindow), Line of Sight (LosWindow) and Remote Admin
// (AdminWindow).
#include <giomm/simpleaction.h>
#include <glibmm/main.h>
#include <gtkmm/applicationwindow.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/gesturemultipress.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/infobar.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/menu.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/paned.h>
#include <gtkmm/popover.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/spinner.h>
#include <gtkmm/stack.h>
#include <gtkmm/stackswitcher.h>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "admin_window.h"
#include "beacons_window.h"
#include "chart_window.h"
#include "chat_view.h"
#include "core_host.h"
#include "discovery_window.h"
#include "home_view.h"
#include "live_feed_window.h"
#include "los_window.h"
#include "map_window.h"
#include "mecp_dialog.h"
#include "mqtt_monitor_window.h"
#include "node_picker.h"
#include "node_view.h"
#include "notifier.h"
#include "prefs_window.h"
#include "setup_dialog.h"
#include "weather_window.h"

class ConversationRow;

class MainWindow : public Gtk::ApplicationWindow {
public:
    MainWindow();
    ~MainWindow() override;
    // An event from the core, on the GTK main thread.
    void apply(const corehost::CoreEvent &ev);
    // A conversation, brought up from a notification's Open.
    void openConversation(const corehost::ConversationId &conv);
    // As the app ends.
    void withdrawNotifications();

private:
    bool chatsShown();
    void viewChanged();
    // The conversation as being read, or not, to the core and the notifications.
    void sendView();
    void showTitle();
    void showSubtitle();
    void showAttention();
    bool onKey(GdkEventKey *e);
    // The sidebar made to match m_channels and m_directs.
    void syncSidebar();
    void selectConversation(const corehost::ConversationId &conv, const std::string &name);
    void showConversation(const corehost::ConversationId &conv);
    void popupConversationMenu(ConversationRow &row, const GdkEvent *trigger);
    void confirmDeleteDirect(uint32_t nodeId, const std::string &name);
    void showNewConversation();
    void showPreferences();
    void showLiveFeed();
    void showChart(ChartWindow::Kind kind);
    void showDiscovery();
    void showNodeMap();
    void showBeacons();
    void showWeather();
    void showLocate(uint32_t nodeId, const std::string &name);
    // Made when first opened, with the nodes as they are.
    MapWindow &mapWindow();
    void showLineOfSight(uint32_t nodeId, const std::string &name);
    void showAdmin(const corehost::AdminUpdate &u);
    void showMqttMonitor();
    void showChatServerCheck(const corehost::ChatServerCheck &r);
    void announce();
    void showMecp();
    void showMecpForm(const corehost::MecpForm &form);
    void showMecpResult(const corehost::MecpResult &r);
    void showMecpBeacon(const corehost::MecpBeacon &b);
    void confirmStopBeacon();
    // "#Name", as the chat writes a channel.
    std::string channelTag(int slot) const;
    // The nodes advertising a new key, to the conversations, and a note of any
    // that has just come.
    void noteKeyChanges(const std::vector<corehost::NodeInfo> &nodes);
    // A note under the header bar, over both views: information goes by
    // itself; a warning or an error stays until closed.
    void showNotice(const std::string &text, Gtk::MessageType type);
    // The conversations to the header bar's button, or back beside the chat.
    void setNarrow(bool narrow);

    Gtk::HeaderBar m_header;
    Gtk::Button    m_newButton;   // New Conversation
    Gtk::StackSwitcher m_switcher;
    Gtk::MenuButton m_menuButton;
    Gtk::MenuButton m_sideButton;   // the conversations, while narrow
    Gtk::Popover   m_sidePopover;
    Glib::RefPtr<Gio::SimpleAction> m_newAction;     // win.new-conversation, once the core runs
    Glib::RefPtr<Gio::SimpleAction> m_prefsAction;   // win.preferences, once there are settings
    Glib::RefPtr<Gio::SimpleAction> m_liveAction;    // win.live-feed, once the core runs
    Glib::RefPtr<Gio::SimpleAction> m_signalAction;  // win.signal-chart, once the core runs
    Glib::RefPtr<Gio::SimpleAction> m_channelAction; // win.channel-chart, once the core runs
    Glib::RefPtr<Gio::SimpleAction> m_discoveryAction; // win.discovery, once the core runs
    Glib::RefPtr<Gio::SimpleAction> m_mapAction;     // win.node-map, once the core runs
    Glib::RefPtr<Gio::SimpleAction> m_beaconsAction; // win.beacons, once there are beacons
    Glib::RefPtr<Gio::SimpleAction> m_weatherAction; // win.weather, once the core runs
    Glib::RefPtr<Gio::SimpleAction> m_mqttAction;    // win.mqtt-monitor, once the core runs
    Gtk::Stack     m_stack;
    Gtk::Box       m_boot{Gtk::ORIENTATION_VERTICAL, 12};
    Gtk::Spinner   m_spinner;
    Gtk::Label     m_bootTitle;
    Gtk::Label     m_bootStep;
    Gtk::Box       m_main{Gtk::ORIENTATION_VERTICAL};   // m_beaconBar and m_notice over m_views
    Gtk::InfoBar   m_beaconBar;    // while the MECP beacon runs
    Gtk::Label     m_beaconText;
    Gtk::InfoBar   m_notice;
    Gtk::Label     m_noticeText;
    sigc::connection m_noticeTimer;
    Gtk::Stack     m_views;   // Home, Chats (m_paned) and Nodes
    Gtk::Paned     m_paned{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::ScrolledWindow m_sideScroll;
    Gtk::ListBox   m_sidebar;
    Glib::RefPtr<Gtk::GestureMultiPress> m_sidePress;
    Glib::RefPtr<Gtk::GestureMultiPress> m_sideClick;   // a conversation picked in the narrow popover
    std::unique_ptr<Gtk::Menu> m_sideMenu;
    std::unique_ptr<Gtk::MessageDialog> m_confirm;
    std::unique_ptr<NodePicker> m_picker;   // made each time it is opened
    ChatView       m_chat;
    NodeView       m_nodes;
    HomeView       m_home;

    bool               m_started = false;
    bool               m_narrow = false;   // m_sideScroll in m_sidePopover, not m_paned
    bool               m_narrowPending = false;
    int                m_sidePosition = 220;
    bool               m_chatsSeen = false;
    bool               m_nodesSeen = false;
    corehost::NodeName m_self;
    bool               m_radioReady = false;
    int                m_nodeCount = -1;   // the Nodes table's: -1 until the first list
    corehost::NodesChanged m_lastNodes;   // as last sent
    std::map<uint32_t, corehost::PublicKey> m_keyOffers;   // the new keys waiting, by node
    gint64             m_keyNoteAt = 0;    // the last note of one, by g_get_monotonic_time()
    gint64             m_announcedAt = 0;  // the last Announce sent, the same way
    bool               m_keyNoteShown = false;   // m_notice is that note
    corehost::ConversationId m_conv;
    bool                     m_haveConv = false;
    std::string              m_convTitle;   // the header bar's, in Chats
    std::vector<corehost::ChannelInfo> m_channels;   // as last sent
    std::vector<corehost::DirectInfo>  m_directs;    // as last sent
    bool m_updatingSidebar = false;
    // The sidebar's rows, owned here like ChatView's.
    std::vector<std::unique_ptr<ConversationRow>> m_rows;
    std::vector<corehost::Setting> m_settings;   // as last sent
    corehost::ChannelSettingsChanged m_channelSettings;   // as last sent
    std::unique_ptr<PrefsWindow>   m_prefs;      // made when first opened
    std::unique_ptr<LiveFeedWindow> m_liveWin;   // made when first opened
    std::unique_ptr<ChartWindow>   m_signalWin;  // SNR / RSSI, made when first opened
    std::unique_ptr<ChartWindow>   m_channelWin; // Channel Use, the same
    std::unique_ptr<DiscoveryWindow> m_discoveryWin;   // made when first opened
    std::unique_ptr<MapWindow>     m_mapWin;     // Locate and Node Map, made when first opened
    corehost::BeaconsChanged       m_beacons;    // as last sent
    gint64                         m_beaconsAt = 0;   // when, by g_get_monotonic_time()
    std::unique_ptr<BeaconsWindow> m_beaconsWin; // made when first opened
    std::unique_ptr<WeatherWindow> m_weatherWin; // made when first opened
    std::unique_ptr<LosWindow>     m_losWin;     // made when first opened
    std::unique_ptr<AdminWindow>   m_adminWin;   // made when the core first opens it
    std::unique_ptr<MqttMonitorWindow> m_mqttWin;   // made when first opened
    std::unique_ptr<MecpDialog>    m_mecpDialog; // made each time it is opened
    corehost::MecpBeacon           m_mecpBeacon; // as last sent
    std::unique_ptr<SetupDialog>   m_setup;      // while the node is not set up
    Notifier m_notifier;
};
