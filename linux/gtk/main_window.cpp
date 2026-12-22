// SPDX-License-Identifier: GPL-3.0-or-later
#include "main_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <giomm/menu.h>
#include <giomm/themedicon.h>
#include <glibmm/markup.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/image.h>
#include <gtkmm/menuitem.h>

#include <algorithm>
#include <variant>

#include "ui_util.h"

namespace {

constexpr int kDefaultWidth = 960;
constexpr int kDefaultHeight = 640;
constexpr int kSidebarWidth = 220;
constexpr int kSidebarMinWidth = 140;
// Below this the window's width goes to the chat, the conversations to a
// button and the view names to icons; back above kWideWidth, so that a drag
// across neither flickers. Both above the wide header bar's least width.
constexpr int kNarrowWidth = 640;
constexpr int kWideWidth = 680;
constexpr unsigned kNoticeSeconds = 6;   // how long a note that went well stays, as in NodeView
// At most one note of a new key this often, as the LVGL UI's toast: whoever
// can spoof a node can send a stream of keys.
constexpr gint64 kKeyNoteSeconds = 30;
// Announce at most this often, as the Tools screen's (kToolAnnounceCooldownMs).
constexpr gint64 kAnnounceSeconds = 30;
constexpr unsigned kDrillSends = 3;   // a beacon drill's, as the core's (kMecpDrillSends)

}  // namespace

// A conversation in the sidebar: a channel, "# name", or a node, its short
// name on a chip in its colour. Bold, with a count, while it has new messages.
class ConversationRow : public Gtk::ListBoxRow {
public:
    explicit ConversationRow(const corehost::ConversationId &id) : conv(id) {
        get_style_context()->add_class("cam-conv-row");
        if (conv.direct) {
            m_lead.get_style_context()->add_class("cam-chip");
            // The light theme's shades: white reads on every one, on either theme.
            auto css = Gtk::CssProvider::create();
            try {
                css->load_from_data("label { background-color: " + ui::nameColor(conv.id, false) + "; }");
            } catch (const Glib::Error &) {
            }
            m_lead.get_style_context()->add_provider(css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            m_mark.set_from_icon_name("starred-symbolic", Gtk::ICON_SIZE_MENU);
            m_mark.set_tooltip_text("Favorite");
        } else {
            m_lead.set_text("#");
            m_lead.get_style_context()->add_class("cam-hash");
            m_mark.set_from_icon_name("audio-volume-muted-symbolic", Gtk::ICON_SIZE_MENU);
            m_mark.set_tooltip_text("Muted");
        }
        m_lead.set_valign(Gtk::ALIGN_CENTER);
        m_name.set_xalign(0.0f);
        m_name.set_ellipsize(Pango::ELLIPSIZE_END);
        m_mark.get_style_context()->add_class("cam-dim");
        m_mark.set_no_show_all(true);
        m_badge.get_style_context()->add_class("cam-badge");
        m_badge.set_valign(Gtk::ALIGN_CENTER);
        m_badge.set_no_show_all(true);
        m_box.pack_start(m_lead, false, false);
        m_box.pack_start(m_name, true, true);
        m_box.pack_start(m_mark, false, false);
        m_box.pack_start(m_badge, false, false);
        add(m_box);
    }

    void setChannel(const corehost::ChannelInfo &c, int order) {
        rank = order;
        title = c.name;
        showState(c.unread, c.muted, c.muted);
    }

    void setDirect(const corehost::DirectInfo &d, int order) {
        rank = order;
        title = ui::displayName(d.node, d.label);
        m_lead.set_text(ui::validUtf8(ui::chipText(d.node, d.label)));
        std::string tip = title;
        if (!d.node.shortName.empty() && d.node.shortName != title) tip += " (" + d.node.shortName + ")";
        set_tooltip_text(ui::validUtf8(tip + "\n" + ui::nodeIdText(d.node.id)));
        showState(d.unread, false, d.favorite);
    }

    const corehost::ConversationId conv;
    std::string title;   // what it is called
    int         rank = 0;   // its place in its section

private:
    void showState(int unread, bool muted, bool mark) {
        const Glib::ustring name = ui::validUtf8(title);
        if (unread > 0 && !muted) m_name.set_markup("<b>" + Glib::Markup::escape_text(name) + "</b>");
        else m_name.set_text(name);
        m_mark.set_visible(mark);
        m_badge.set_text(unread > 99 ? "99+" : std::to_string(unread));
        m_badge.set_visible(unread > 0);
        auto badge = m_badge.get_style_context();
        if (muted) badge->add_class("cam-muted");
        else badge->remove_class("cam-muted");
    }

    Gtk::Box   m_box{Gtk::ORIENTATION_HORIZONTAL, 6};
    Gtk::Label m_lead;    // "#", or the node's chip
    Gtk::Label m_name;
    Gtk::Image m_mark;    // muted, or a favourite
    Gtk::Label m_badge;
};

MainWindow::MainWindow() {
    set_title("Camillia");
    m_header.set_show_close_button(true);
    m_header.set_title("Camillia");
    set_titlebar(m_header);

    m_spinner.set_size_request(32, 32);
    m_spinner.start();
    m_bootTitle.set_text("Starting Camillia");
    m_bootTitle.get_style_context()->add_class("cam-boot-title");
    m_bootStep.get_style_context()->add_class("cam-dim");
    m_boot.set_halign(Gtk::ALIGN_CENTER);
    m_boot.set_valign(Gtk::ALIGN_CENTER);
    m_boot.pack_start(m_spinner, false, false);
    m_boot.pack_start(m_bootTitle, false, false);
    m_boot.pack_start(m_bootStep, false, false);

    m_sidebar.set_selection_mode(Gtk::SELECTION_BROWSE);
    // Channels first, then the conversations with nodes, each in the core's
    // order.
    m_sidebar.set_sort_func([](Gtk::ListBoxRow *a, Gtk::ListBoxRow *b) {
        const auto *ra = dynamic_cast<ConversationRow *>(a);
        const auto *rb = dynamic_cast<ConversationRow *>(b);
        if (!ra || !rb) return 0;
        if (ra->conv.direct != rb->conv.direct) return ra->conv.direct ? 1 : -1;
        return ra->rank < rb->rank ? -1 : ra->rank > rb->rank ? 1 : 0;
    });
    m_sidebar.set_header_func([](Gtk::ListBoxRow *row, Gtk::ListBoxRow *before) {
        const auto *r = dynamic_cast<ConversationRow *>(row);
        const auto *b = dynamic_cast<ConversationRow *>(before);
        if (!r) return;
        if (b && b->conv.direct == r->conv.direct) {
            if (row->get_header()) gtk_list_box_row_set_header(row->gobj(), nullptr);
            return;
        }
        const Glib::ustring text = r->conv.direct ? "Direct messages" : "Channels";
        if (const auto *now = dynamic_cast<Gtk::Label *>(row->get_header()); now && now->get_text() == text) return;
        auto *title = Gtk::manage(new Gtk::Label(text));
        title->set_xalign(0.0f);
        title->get_style_context()->add_class("cam-section");
        title->show();
        row->set_header(*title);
    });
    m_sidebar.signal_row_selected().connect([this](Gtk::ListBoxRow *row) {
        auto *conv = dynamic_cast<ConversationRow *>(row);
        if (m_updatingSidebar || !conv) return;
        selectConversation(conv->conv, conv->title);
    });
    // A click or Enter, not the arrow keys, which leave the focus to go on.
    m_sidebar.signal_row_activated().connect([this](Gtk::ListBoxRow *) {
        if (m_narrow) {
            m_sidePopover.popdown();
            m_views.set_visible_child(m_paned);
        }
        m_chat.focusComposer();
    });
    // In the narrow window's popover a click picks the row but need not
    // activate it: on to the chat either way, once the list has picked it.
    m_sideClick = Gtk::GestureMultiPress::create(m_sidebar);
    m_sideClick->set_button(GDK_BUTTON_PRIMARY);
    m_sideClick->set_propagation_phase(Gtk::PHASE_CAPTURE);
    m_sideClick->signal_released().connect([this](int, double, double y) {
        if (!m_narrow || !dynamic_cast<ConversationRow *>(m_sidebar.get_row_at_y((int)y))) return;
        Glib::signal_idle().connect_once([this] {
            if (!m_narrow || !m_sidebar.get_selected_row()) return;
            m_sidePopover.popdown();
            m_views.set_visible_child(m_paned);
            m_chat.focusComposer();
        });
    });
    // A conversation's menu, without picking it.
    m_sidePress = Gtk::GestureMultiPress::create(m_sidebar);
    m_sidePress->set_button(GDK_BUTTON_SECONDARY);
    m_sidePress->set_propagation_phase(Gtk::PHASE_CAPTURE);
    m_sidePress->signal_pressed().connect([this](int, double, double y) {
        auto *row = dynamic_cast<ConversationRow *>(m_sidebar.get_row_at_y((int)y));
        if (!row || !row->conv.direct) return;
        const GdkEvent *trigger = m_sidePress->get_last_event(m_sidePress->get_current_sequence());
        m_sidePress->set_state(Gtk::EVENT_SEQUENCE_CLAIMED);
        popupConversationMenu(*row, trigger);
    });
    m_sideScroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_sideScroll.set_size_request(kSidebarMinWidth, -1);
    m_sideScroll.get_style_context()->add_class("sidebar");
    m_sideScroll.get_style_context()->add_class("cam-sidebar");
    m_sideScroll.add(m_sidebar);

    m_paned.pack1(m_sideScroll, false, false);
    m_paned.pack2(m_chat, true, false);
    m_paned.set_position(kSidebarWidth);

    // A switcher, not a sidebar entry: the node table wants the window's width.
    m_views.add(m_home, "home", "Home");
    m_views.add(m_paned, "chats", "Chats");
    m_views.add(m_nodes, "nodes", "Nodes");
    m_views.property_visible_child().signal_changed().connect(sigc::mem_fun(*this, &MainWindow::viewChanged));
    // Home's cards open what they sum up.
    m_home.signal_chart().connect(sigc::mem_fun(*this, &MainWindow::showChart));
    m_home.signal_nodes().connect([this] { m_views.set_visible_child(m_nodes); });
    m_home.signal_weather().connect(sigc::mem_fun(*this, &MainWindow::showWeather));
    m_home.signal_conversation().connect(sigc::mem_fun(*this, &MainWindow::showConversation));
    // A key's review stays with the conversation it was opened from, and what
    // came of it is said here.
    m_chat.signal_review_key().connect(sigc::mem_fun(m_nodes, &NodeView::reviewKey));
    m_chat.setNodeItems([this](Gtk::Menu &menu, uint32_t node, bool inDirect) {
        m_nodes.appendMessageItems(menu, node, inDirect);
    });
    m_nodes.signal_note().connect([this](const std::string &text, bool error) {
        showNotice(text, error ? Gtk::MESSAGE_ERROR : Gtk::MESSAGE_INFO);
    });
    m_nodes.signal_locate().connect(sigc::mem_fun(*this, &MainWindow::showLocate));
    m_nodes.signal_line_of_sight().connect(sigc::mem_fun(*this, &MainWindow::showLineOfSight));
    // The DM screen's New DM (src/ui/21_dm.inc), over either view. Adwaita's
    // icon; a theme without it has one of the others.
    const Glib::RefPtr<Gio::Icon> newIcon = Gio::ThemedIcon::create(
        std::vector<Glib::ustring>{"chat-message-new-symbolic", "mail-message-new-symbolic", "list-add-symbolic"});
    m_newButton.set_image(*Gtk::manage(new Gtk::Image(newIcon, Gtk::ICON_SIZE_BUTTON)));
    m_newButton.set_tooltip_text("New Conversation (Ctrl+N)");
    // gtkmm 3's Button is no Actionable.
    gtk_actionable_set_action_name(GTK_ACTIONABLE(m_newButton.gobj()), "win.new-conversation");
    m_newButton.set_no_show_all(true);   // once the core runs
    // The conversations, while the window is too narrow to show them.
    // "#", as the chat writes a channel: no icon theme has one.
    m_sideButton.set_label("#");
    m_sideButton.get_style_context()->add_class("cam-hash-button");
    m_sideButton.set_size_request(36, -1);   // the icon buttons' width
    m_sideButton.set_tooltip_text("Conversations");
    m_sideButton.set_popover(m_sidePopover);
    m_sideButton.set_no_show_all(true);   // once the core runs, and only while narrow
    m_sidePopover.set_border_width(0);
    m_header.pack_start(m_sideButton);
    m_switcher.set_stack(m_views);
    // Each view its own rounded button, not one linked bar.
    m_switcher.get_style_context()->remove_class("linked");
    m_switcher.set_spacing(6);
    m_switcher.set_no_show_all(true);   // once the core runs
    m_header.pack_start(m_switcher);
    m_header.pack_start(m_newButton);
    signal_size_allocate().connect([this](Gtk::Allocation &a) {
        const bool narrow = m_narrow ? a.get_width() < kWideWidth : a.get_width() < kNarrowWidth;
        if (narrow == m_narrow || m_narrowPending) return;
        // Not while GTK is sizing the window.
        m_narrowPending = true;
        Glib::signal_idle().connect_once([this] {
            m_narrowPending = false;
            const int width = get_allocated_width();
            setNarrow(m_narrow ? width < kWideWidth : width < kNarrowWidth);
        });
    });

    auto menu = Gio::Menu::create();
    // What sends, then what opens a window.
    auto send = Gio::Menu::create();
    send->append("_Check Chat Server", "win.check-chat-server");
    send->append("_Announce", "win.announce");
    send->append("M_ECP…", "win.mecp");
    menu->append_section(send);
    auto tools = Gio::Menu::create();
    tools->append("_Live Feed", "win.live-feed");
    tools->append("_SNR / RSSI", "win.signal-chart");
    tools->append("Channel _Use", "win.channel-chart");
    tools->append("_Discovery", "win.discovery");
    tools->append("_Node Map", "win.node-map");
    tools->append("_Beacons", "win.beacons");
    tools->append("_Weather", "win.weather");
    tools->append("_MQTT Monitor", "win.mqtt-monitor");
    menu->append_section(tools);
    auto prefs = Gio::Menu::create();
    prefs->append("_Preferences", "win.preferences");
    menu->append_section(prefs);
    m_menuButton.set_menu_model(menu);
    m_menuButton.set_image_from_icon_name("open-menu-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_menuButton.set_tooltip_text("Menu");
    m_menuButton.set_no_show_all(true);   // once the core runs
    m_header.pack_end(m_menuButton);
    add_action("check-chat-server", [] { corehost::checkChatServer(); });
    add_action("announce", sigc::mem_fun(*this, &MainWindow::announce));
    add_action("mecp", sigc::mem_fun(*this, &MainWindow::showMecp));
    m_newAction = add_action("new-conversation", sigc::mem_fun(*this, &MainWindow::showNewConversation));
    m_newAction->set_enabled(false);
    m_prefsAction = add_action("preferences", sigc::mem_fun(*this, &MainWindow::showPreferences));
    m_prefsAction->set_enabled(false);
    m_liveAction = add_action("live-feed", sigc::mem_fun(*this, &MainWindow::showLiveFeed));
    m_liveAction->set_enabled(false);
    m_signalAction = add_action("signal-chart", [this] { showChart(ChartWindow::Kind::Signal); });
    m_signalAction->set_enabled(false);
    m_channelAction = add_action("channel-chart", [this] { showChart(ChartWindow::Kind::Channel); });
    m_channelAction->set_enabled(false);
    m_discoveryAction = add_action("discovery", sigc::mem_fun(*this, &MainWindow::showDiscovery));
    m_discoveryAction->set_enabled(false);
    m_mapAction = add_action("node-map", sigc::mem_fun(*this, &MainWindow::showNodeMap));
    m_mapAction->set_enabled(false);
    m_beaconsAction = add_action("beacons", sigc::mem_fun(*this, &MainWindow::showBeacons));
    m_beaconsAction->set_enabled(false);
    m_weatherAction = add_action("weather", sigc::mem_fun(*this, &MainWindow::showWeather));
    m_weatherAction->set_enabled(false);
    m_mqttAction = add_action("mqtt-monitor", sigc::mem_fun(*this, &MainWindow::showMqttMonitor));
    m_mqttAction->set_enabled(false);

    m_notice.set_show_close_button(true);
    m_noticeText.set_xalign(0.0f);
    m_noticeText.set_line_wrap(true);
    m_noticeText.show();
    if (auto *area = dynamic_cast<Gtk::Container *>(m_notice.get_content_area())) area->add(m_noticeText);
    m_notice.signal_response().connect([this](int) {
        m_notice.hide();
        m_keyNoteShown = false;
    });
    m_notice.set_no_show_all(true);
    // The LVGL Tools screen's beacon runs out of sight; here a bar says so
    // while it runs, with its Stop.
    m_beaconText.set_xalign(0.0f);
    m_beaconText.set_line_wrap(true);
    m_beaconText.show();
    if (auto *area = dynamic_cast<Gtk::Container *>(m_beaconBar.get_content_area())) area->add(m_beaconText);
    m_beaconBar.add_button("_Stop", Gtk::RESPONSE_REJECT);
    m_beaconBar.signal_response().connect([this](int response) {
        if (response == Gtk::RESPONSE_REJECT) confirmStopBeacon();
    });
    m_beaconBar.set_no_show_all(true);
    m_main.pack_start(m_beaconBar, false, false);
    m_main.pack_start(m_notice, false, false);
    m_main.pack_start(m_views, true, true);

    m_stack.set_transition_type(Gtk::STACK_TRANSITION_TYPE_CROSSFADE);
    m_stack.add(m_boot, "boot");
    m_stack.add(m_main, "main");
    add(m_stack);

    // Not active: what comes is not being read, so it stays new and asks for
    // attention.
    property_is_active().signal_changed().connect([this] {
        if (is_active()) set_urgency_hint(false);
        sendView();
    });
    // Hidden only on quitting. Preferences, Live Feed, the charts, Discovery,
    // the map, Beacons, Weather, Line of Sight, Remote Admin, MQTT Monitor,
    // MECP and setup close with it: Preferences so a typed change is made, as closing it makes it,
    // Discovery so a scan brings the radio home and MQTT Monitor so a scan's
    // file has its last count. The MECP beacon ends with Camillia, its cancel
    // unsent.
    signal_hide().connect([this] {
        if (m_prefs) m_prefs->hide();
        if (m_liveWin) m_liveWin->hide();
        if (m_signalWin) m_signalWin->hide();
        if (m_channelWin) m_channelWin->hide();
        if (m_discoveryWin) m_discoveryWin->hide();
        if (m_mapWin) m_mapWin->hide();
        if (m_beaconsWin) m_beaconsWin->hide();
        if (m_weatherWin) m_weatherWin->hide();
        if (m_losWin) m_losWin->hide();
        if (m_adminWin) m_adminWin->hide();
        if (m_mqttWin) m_mqttWin->hide();
        if (m_mecpDialog) m_mecpDialog->hide();
        if (m_setup) m_setup->hide();
    });
    // Before the widgets: Ctrl+1 from the composer too.
    signal_key_press_event().connect(sigc::mem_fun(*this, &MainWindow::onKey), false);

    int width = kDefaultWidth, height = kDefaultHeight;
    if (auto display = Gdk::Display::get_default()) {
        auto monitor = display->get_primary_monitor();
        if (!monitor && display->get_n_monitors() > 0) monitor = display->get_monitor(0);
        if (monitor) {
            Gdk::Rectangle area;
            monitor->get_workarea(area);
            // The default size is the content's: the header bar comes on top.
            // A hidden widget measures nothing, so it is shown first.
            int headerMin = 0, headerNat = 0;
            m_header.show();
            m_header.get_preferred_height(headerMin, headerNat);
            width = std::min(width, area.get_width() * 9 / 10);
            height = std::min(height, area.get_height() * 9 / 10 - headerNat);
        }
    }
    set_default_size(width, height);
    show_all_children();
}

MainWindow::~MainWindow() {
    m_noticeTimer.disconnect();
    m_rows.clear();
}

void MainWindow::apply(const corehost::CoreEvent &ev) {
    if (const auto *b = std::get_if<corehost::BootStep>(&ev)) {
        m_bootStep.set_text(ui::validUtf8(b->text));
    } else if (const auto *s = std::get_if<corehost::Started>(&ev)) {
        m_started = true;
        m_self = s->self;
        m_radioReady = s->radioReady;
        m_chat.setRadioReady(m_radioReady);
        showSubtitle();
        m_spinner.stop();
        m_newButton.show();
        m_newAction->set_enabled(true);
        m_liveAction->set_enabled(true);
        m_signalAction->set_enabled(true);
        m_channelAction->set_enabled(true);
        m_discoveryAction->set_enabled(true);
        m_mapAction->set_enabled(true);
        m_weatherAction->set_enabled(true);
        m_mqttAction->set_enabled(true);
        m_switcher.show();
        m_menuButton.show();
        m_sideButton.set_visible(m_narrow);
        // Home first, as the LVGL apps start on it.
        m_home.setSelf(m_self);
        m_views.set_visible_child(m_home);
        m_stack.set_visible_child(m_main);
        // Over the main view, as main_lvgl.cpp opens onboarding over the home
        // screen.
        if (s->setup) {
            m_setup = std::make_unique<SetupDialog>(*this, *s->setup, [this] {
                if (auto app = get_application()) app->activate_action("quit");
            });
            // In the app, so Ctrl+Q works there (showPreferences()).
            m_setup->set_application(get_application());
            m_setup->present();
        }
    } else if (const auto *r = std::get_if<corehost::SetupResult>(&ev)) {
        if (m_setup) m_setup->failed(r->error);
    } else if (const auto *c = std::get_if<corehost::ChannelsChanged>(&ev)) {
        m_channels = c->channels;
        m_nodes.setChannels(m_channels);
        m_home.setChannels(m_channels);
        m_notifier.setChannels(m_channels);
        if (m_mqttWin) m_mqttWin->setChannels(m_channels);
        syncSidebar();
        showAttention();
    } else if (const auto *d = std::get_if<corehost::DirectsChanged>(&ev)) {
        m_directs = d->directs;
        m_home.setDirects(m_directs);
        m_notifier.setDirects(m_directs);
        syncSidebar();
        showAttention();
    } else if (const auto *h = std::get_if<corehost::ChatHistory>(&ev)) {
        m_chat.setHistory(*h, is_active() && chatsShown());
    } else if (const auto *r = std::get_if<corehost::SendResult>(&ev)) {
        m_chat.setSendResult(*r);
    } else if (const auto *t = std::get_if<corehost::TextReceived>(&ev)) {
        if (!is_active() && t->alert) set_urgency_hint(true);
        if (!is_active() && t->notify) m_notifier.add(*t);
        // For Home, unless it is in the conversation being read, which the
        // core does not count unread.
        const corehost::ConversationId conv{t->direct, t->direct ? t->from.id : (uint32_t)t->chanIdx};
        const bool reading = is_active() && chatsShown() && m_haveConv && m_conv == conv;
        if (!t->reaction && !reading && t->from.id != m_self.id) m_home.addMessage(*t);
    } else if (const auto *b = std::get_if<corehost::ChatServerBatch>(&ev)) {
        if (!is_active() && b->alert) set_urgency_hint(true);
        if (!is_active() && b->notify) m_notifier.add(*b);
    } else if (const auto *n = std::get_if<corehost::NodeChanged>(&ev)) {
        if (n->node.id == m_self.id) {
            m_self = n->node;
            m_home.setSelf(m_self);
            if (m_started) showSubtitle();
        }
    } else if (const auto *l = std::get_if<corehost::NodesChanged>(&ev)) {
        // First: a review that a newer key closes says so, over this note.
        noteKeyChanges(l->nodes);
        m_nodes.setNodes(*l);
        m_home.setNodes(*l, g_get_monotonic_time());
        m_lastNodes = *l;
        if (m_picker) m_picker->setNodes(m_lastNodes.nodes);
        if (m_mapWin) m_mapWin->setNodes(m_lastNodes);
        // The nodes in the Nodes table, so a delete shows here too.
        m_nodeCount = (int)l->nodes.size();
        if (m_started) showSubtitle();
    } else if (const auto *mi = std::get_if<corehost::MessageInfo>(&ev)) {
        m_chat.showMessageInfo(*mi);
    } else if (const auto *d = std::get_if<corehost::ArchivedDetail>(&ev)) {
        m_nodes.setArchivedDetail(*d);
    } else if (const auto *r = std::get_if<corehost::NodeActionResult>(&ev)) {
        using Result = corehost::NodeActionResult;
        if (r->action == Result::Action::OpenDirect && r->outcome == Result::Outcome::Done) {
            showConversation({true, r->node});
        } else {
            m_nodes.showResult(*r);
        }
    } else if (const auto *t = std::get_if<corehost::TraceUpdate>(&ev)) {
        m_nodes.showTrace(*t);
    } else if (const auto *c = std::get_if<corehost::SettingsChanged>(&ev)) {
        m_settings = c->settings;
        m_prefsAction->set_enabled(true);
        if (m_prefs) m_prefs->setSettings(m_settings);
    } else if (const auto *r = std::get_if<corehost::SettingResult>(&ev)) {
        if (m_prefs) m_prefs->showResult(*r);
    } else if (const auto *c = std::get_if<corehost::ChannelSettingsChanged>(&ev)) {
        m_channelSettings = *c;
        if (m_prefs) m_prefs->setChannels(m_channelSettings);
    } else if (const auto *r = std::get_if<corehost::ChannelResult>(&ev)) {
        if (m_prefs) m_prefs->showChannelResult(*r);
    } else if (const auto *p = std::get_if<corehost::CommunityPresets>(&ev)) {
        if (m_prefs) m_prefs->showCommunityPresets(*p);
    } else if (const auto *r = std::get_if<corehost::CommunityPresetResult>(&ev)) {
        if (m_prefs) m_prefs->showCommunityPresetResult(*r);
    } else if (const auto *r = std::get_if<corehost::ChatServerCheck>(&ev)) {
        showChatServerCheck(*r);
    } else if (const auto *n = std::get_if<corehost::Notice>(&ev)) {
        showNotice(n->text, n->warning ? Gtk::MESSAGE_WARNING : Gtk::MESSAGE_INFO);
    } else if (const auto *bc = std::get_if<corehost::BeaconsChanged>(&ev)) {
        m_beacons = *bc;
        m_beaconsAt = g_get_monotonic_time();
        m_beaconsAction->set_enabled(true);
        if (m_beaconsWin) m_beaconsWin->setBeacons(m_beacons, m_beaconsAt);
    } else if (const auto *w = std::get_if<corehost::WeatherUpdate>(&ev)) {
        if (m_weatherWin) m_weatherWin->setWeather(*w, g_get_monotonic_time());
    } else if (const auto *l = std::get_if<corehost::LosUpdate>(&ev)) {
        if (m_losWin) m_losWin->setUpdate(*l);
    } else if (const auto *t = std::get_if<corehost::MapTile>(&ev)) {
        if (m_mapWin) m_mapWin->setTile(*t);
    } else if (const auto *a = std::get_if<corehost::AdminUpdate>(&ev)) {
        showAdmin(*a);
    } else if (const auto *u = std::get_if<corehost::MqttMonitorUpdate>(&ev)) {
        if (m_mqttWin) m_mqttWin->setUpdate(*u, g_get_monotonic_time());
    } else if (const auto *n = std::get_if<corehost::MqttScanNote>(&ev)) {
        // Here when the monitor is closed: its file's last write.
        if (m_mqttWin) m_mqttWin->showScanNote(*n);
    } else if (const auto *r = std::get_if<corehost::MqttSendResult>(&ev)) {
        if (m_mqttWin) m_mqttWin->showSendResult(*r);
    } else if (const auto *l = std::get_if<corehost::LiveFeedUpdate>(&ev)) {
        if (m_liveWin) m_liveWin->setUpdate(*l);
    } else if (const auto *c = std::get_if<corehost::ChartsUpdate>(&ev)) {
        // All, open or not: one opening is told again.
        m_home.setCharts(*c);
        if (m_signalWin) m_signalWin->setUpdate(*c);
        if (m_channelWin) m_channelWin->setUpdate(*c);
    } else if (const auto *d = std::get_if<corehost::DiscoveryUpdate>(&ev)) {
        if (m_discoveryWin) m_discoveryWin->setUpdate(*d, g_get_monotonic_time());
    } else if (const auto *n = std::get_if<corehost::DiscoveryNote>(&ev)) {
        // Here when Discovery is closed: how a scan it ended, or a sweep that
        // ran on, left its file.
        if (m_discoveryWin) m_discoveryWin->showNote(*n);
    } else if (const auto *m = std::get_if<corehost::DiscoveryMayRun>(&ev)) {
        if (m_discoveryWin) m_discoveryWin->mayRun(*m);
    } else if (const auto *f = std::get_if<corehost::MecpForm>(&ev)) {
        showMecpForm(*f);
    } else if (const auto *r = std::get_if<corehost::MecpResult>(&ev)) {
        showMecpResult(*r);
    } else if (const auto *b = std::get_if<corehost::MecpBeacon>(&ev)) {
        showMecpBeacon(*b);
    } else if (const auto *h = std::get_if<corehost::HomeStatus>(&ev)) {
        m_home.setStatus(*h, g_get_monotonic_time());
    } else if (const auto *t = std::get_if<corehost::ThemeChanged>(&ev)) {
        ui::applyTheme(*t);
    }
}

void MainWindow::setNarrow(bool narrow) {
    if (narrow == m_narrow) return;
    m_narrow = narrow;
    if (narrow) {
        m_sidePosition = m_paned.get_position();
        m_paned.remove(m_sideScroll);
        m_sideScroll.set_size_request(260, 360);
        m_sidePopover.add(m_sideScroll);
        m_sideScroll.show();
    } else {
        m_sidePopover.popdown();
        m_sidePopover.remove();
        m_sideScroll.set_size_request(kSidebarMinWidth, -1);
        m_paned.pack1(m_sideScroll, false, false);
        m_paned.set_position(m_sidePosition);
        m_sideScroll.show();
    }
    m_sideButton.set_visible(narrow && m_started);
    m_nodes.setNarrow(narrow);
    // The first the icon theme has of each; none, and the view keeps its name.
    const auto icon = [](std::initializer_list<const char *> names) -> const char * {
        auto theme = Gtk::IconTheme::get_default();
        for (const char *name : names)
            if (theme && theme->has_icon(name)) return name;
        return nullptr;
    };
    const std::pair<Gtk::Widget *, const char *> views[] = {
        {&m_home, narrow ? icon({"go-home-symbolic", "user-home-symbolic"}) : nullptr},
        {&m_paned, narrow ? icon({"user-available-symbolic", "mail-unread-symbolic"})
                          : nullptr},
        {&m_nodes, narrow ? icon({"avatar-default-symbolic", "system-users-symbolic"})
                          : nullptr},
    };
    for (const auto &[view, name] : views)
        gtk_container_child_set(GTK_CONTAINER(m_views.gobj()), view->gobj(), "icon-name", name, nullptr);
}

void MainWindow::showChatServerCheck(const corehost::ChatServerCheck &r) {
    using Outcome = corehost::ChatServerCheck::Outcome;
    switch (r.outcome) {
    case Outcome::Checking:
        showNotice(r.server.id ? "Asked the chat server, " + ui::displayName(r.server) + ", for missed messages."
                               : std::string("Asked the chat server for missed messages."),
                   Gtk::MESSAGE_INFO);
        break;
    case Outcome::Searching:
        showNotice("No chat server has been found yet: looking for one.", Gtk::MESSAGE_INFO);
        break;
    case Outcome::Busy:
        showNotice("The chat server is being checked already.", Gtk::MESSAGE_INFO);
        break;
    case Outcome::Recently:
        showNotice("The chat server was checked in the last few minutes: try again later.", Gtk::MESSAGE_ERROR);
        break;
    case Outcome::Off:
        showNotice("Chat Server is off: turn it on in Preferences, under Mesh Services.", Gtk::MESSAGE_ERROR);
        break;
    case Outcome::Licensed:
        showNotice("The chat server is off while licensed.", Gtk::MESSAGE_ERROR);
        break;
    case Outcome::NoRadio:
        showNotice("Not checked: the radio is not running.", Gtk::MESSAGE_ERROR);
        break;
    }
}

// The Tools screen's Announce (src/ui/18_live_tools_mecp.inc), which asks
// first because it sits among tools that only open a screen; here, as Check
// Chat Server, it is a menu item that says what it sends. With no radio it
// would wait for one until Camillia quit, so it is not sent at all.
void MainWindow::announce() {
    if (!m_radioReady) {
        showNotice("Not announced: the radio is not running.", Gtk::MESSAGE_ERROR);
        return;
    }
    // Rounded up, so a press with a moment left is not told 0.
    const gint64 left = m_announcedAt ? m_announcedAt + kAnnounceSeconds * G_USEC_PER_SEC - g_get_monotonic_time() : 0;
    if (left > 0) {
        const gint64 seconds = (left + G_USEC_PER_SEC - 1) / G_USEC_PER_SEC;
        showNotice("Just announced: try again in " + std::to_string(seconds)
                       + (seconds == 1 ? " second." : " seconds."),
                   Gtk::MESSAGE_ERROR);
        return;
    }
    m_announcedAt = g_get_monotonic_time();
    corehost::announce();
    showNotice("This node's info and telemetry are queued to send.", Gtk::MESSAGE_INFO);
}

// The Tools screen's MECP (src/ui/18_live_tools_mecp.inc), opened with what
// the core has for it. With no radio nothing it sends would go, so it does not
// open.
void MainWindow::showMecp() {
    if (!m_radioReady) {
        showNotice("MECP is not available: the radio is not running.", Gtk::MESSAGE_ERROR);
        return;
    }
    if (m_mecpDialog && m_mecpDialog->get_visible()) {
        m_mecpDialog->present();
        return;
    }
    corehost::openMecp();
}

// A new one each time, as the LVGL form starts afresh: the channels and the
// position as they are now.
void MainWindow::showMecpForm(const corehost::MecpForm &form) {
    if (m_mecpDialog && m_mecpDialog->get_visible()) {
        m_mecpDialog->present();
        return;
    }
    // MECP goes on the radio: Global is not one of its channels.
    std::vector<corehost::ChannelInfo> mesh;
    for (const corehost::ChannelInfo &c : m_channels)
        if (!c.global) mesh.push_back(c);
    m_mecpDialog = std::make_unique<MecpDialog>(*this, form, mesh);
    m_mecpDialog->present();
}

// As the LVGL form, a message sent shows in its channel, as one that could not
// go does there.
void MainWindow::showMecpResult(const corehost::MecpResult &r) {
    using Outcome = corehost::MecpResult::Outcome;
    switch (r.outcome) {
    case Outcome::Sent:
        showConversation({false, (uint32_t)r.channel});
        break;
    case Outcome::Failed:
        showConversation({false, (uint32_t)r.channel});
        showNotice("The MECP message could not be sent on " + channelTag(r.channel) + ".", Gtk::MESSAGE_ERROR);
        break;
    case Outcome::NoRadio:
        showNotice(r.beacon ? "The beacon was not started: the radio is not running."
                            : "The MECP message was not sent: the radio is not running.",
                   Gtk::MESSAGE_ERROR);
        break;
    case Outcome::Invalid:
        showNotice("The MECP message could not be built.", Gtk::MESSAGE_ERROR);
        break;
    }
}

void MainWindow::showMecpBeacon(const corehost::MecpBeacon &b) {
    const bool was = m_mecpBeacon.on;
    m_mecpBeacon = b;
    if (m_mecpDialog) m_mecpDialog->setBeacon(b);
    const std::string tag = channelTag(b.channel);
    if (!b.on) {
        m_beaconBar.hide();
        if (!was) return;
        const std::string what = b.drill ? "The beacon drill on " + tag + " is over"
                                         : "The MAYDAY beacon on " + tag + " is stopped";
        const std::string end = b.drill ? "its end, D03 B03," : "its cancel, B03,";
        if (b.endFailed) showNotice(what + ", but " + end + " could not be sent.", Gtk::MESSAGE_ERROR);
        else showNotice(what + ": " + end + " was sent.", Gtk::MESSAGE_INFO);
        return;
    }
    // Its first send shows in the channel, as a message from the form does.
    if (!was) showConversation({false, (uint32_t)b.channel});
    const std::string of = b.drill ? " of " + std::to_string(kDrillSends) : "";
    const bool ending = b.drill && b.sends >= kDrillSends;
    std::string text = " on " + tag + ": ";
    text += b.lastFailed ? "the last one" + (b.drill ? " (" + std::to_string(b.sends) + of + ")" : std::string())
                               + " could not be sent"
                         : std::to_string(b.sent) + of + " sent";
    if (ending) {
        text += b.nextClock.empty() ? "; it ends 5 minutes after the last, sending D03 B03."
                                    : "; it ends at " + b.nextClock + ", sending D03 B03.";
    } else {
        if (!b.nextClock.empty()) text += (b.lastFailed ? "; the next try at " : "; the next at ") + b.nextClock;
        text += b.drill ? "." : ". It goes on until stopped.";
    }
    m_beaconText.set_markup(std::string(b.drill ? "<b>Beacon drill</b>" : "<b>MAYDAY beacon</b>") +
                            Glib::Markup::escape_text(ui::validUtf8(text)));
    m_beaconBar.set_message_type(b.drill ? Gtk::MESSAGE_WARNING : Gtk::MESSAGE_ERROR);
    m_beaconBar.show();
}

// The bar's Stop is a click away while the beacon runs, so stopping a MAYDAY,
// which tells everyone the danger is over, is asked about first; the form's
// Stop, as the LVGL form's, is not.
void MainWindow::confirmStopBeacon() {
    if (m_mecpBeacon.drill) {
        corehost::stopMecpBeacon();
        return;
    }
    m_confirm = std::make_unique<Gtk::MessageDialog>(*this, "Stop the MAYDAY beacon?", false, Gtk::MESSAGE_QUESTION,
                                                     Gtk::BUTTONS_NONE, true);
    m_confirm->set_secondary_text(
        ui::validUtf8("Its cancel, B03, tells everyone on " + channelTag(m_mecpBeacon.channel) + " that you are OK."));
    m_confirm->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    m_confirm->add_button("_Stop Beacon", Gtk::RESPONSE_ACCEPT);
    m_confirm->set_default_response(Gtk::RESPONSE_CANCEL);
    m_confirm->signal_response().connect([this](int response) {
        m_confirm->hide();
        if (response == Gtk::RESPONSE_ACCEPT) corehost::stopMecpBeacon();
    });
    m_confirm->show();
}

std::string MainWindow::channelTag(int slot) const {
    for (const corehost::ChannelInfo &c : m_channels) {
        if (c.index == slot) return "#" + c.name;
    }
    return "channel " + std::to_string(slot);
}

// The table marks each node, and the conversation with one says so while its
// change waits. A note, as the LVGL UI's toast (src/ui/21_dm.inc), says one
// has come; while it shows, it says what waits now, and goes when nothing does.
void MainWindow::noteKeyChanges(const std::vector<corehost::NodeInfo> &nodes) {
    std::map<uint32_t, corehost::PublicKey> offers;
    std::set<uint32_t> ids;
    const corehost::NodeInfo *last = nullptr;
    bool come = false;
    for (const corehost::NodeInfo &n : nodes) {
        if (!n.keyChanged) continue;
        offers[n.name.id] = n.newKey;
        ids.insert(n.name.id);
        last = &n;
        const auto was = m_keyOffers.find(n.name.id);
        if (was == m_keyOffers.end() || was->second != n.newKey) come = true;
    }
    m_keyOffers = std::move(offers);
    m_chat.setKeyChanges(std::move(ids));
    if (!last) {
        if (m_keyNoteShown) m_notice.hide();
        m_keyNoteShown = false;
        return;
    }
    if (!m_keyNoteShown) {
        const gint64 now = g_get_monotonic_time();
        if (!come || (m_keyNoteAt && now - m_keyNoteAt < kKeyNoteSeconds * G_USEC_PER_SEC)) return;
        m_keyNoteAt = now;
    }
    showNotice(m_keyOffers.size() == 1
                   ? ui::displayName(last->name) + " is advertising a new encryption key: review it in Nodes."
                   : std::to_string(m_keyOffers.size()) +
                         " nodes are advertising new encryption keys: review them in Nodes.",
               Gtk::MESSAGE_WARNING);
    m_keyNoteShown = true;
}

void MainWindow::showNotice(const std::string &text, Gtk::MessageType type) {
    m_keyNoteShown = false;
    m_noticeTimer.disconnect();
    m_noticeText.set_text(ui::validUtf8(text));
    m_notice.set_message_type(type);
    m_notice.show();
    if (type == Gtk::MESSAGE_INFO) {
        m_noticeTimer = Glib::signal_timeout().connect_seconds(
            [this] {
                m_notice.hide();
                return false;
            },
            kNoticeSeconds);
    }
}

void MainWindow::showPreferences() {
    if (!m_prefs) {
        m_prefs = std::make_unique<PrefsWindow>(*this);
        // In the app, so the app's shortcuts (Ctrl+Q) work there. Not
        // add_window(), which takes a window out again when it is hidden.
        m_prefs->set_application(get_application());
        m_prefs->setSettings(m_settings);
        m_prefs->setChannels(m_channelSettings);
    }
    m_prefs->present();
}

// The feed comes only while the window is open, as it does for Weather.
void MainWindow::showLiveFeed() {
    if (!m_liveWin) {
        m_liveWin = std::make_unique<LiveFeedWindow>(*this);
        m_liveWin->set_application(get_application());
    }
    m_liveWin->present();
}

// The samples come only while a chart is open, as the feed does.
void MainWindow::showChart(ChartWindow::Kind kind) {
    std::unique_ptr<ChartWindow> &win = kind == ChartWindow::Kind::Signal ? m_signalWin : m_channelWin;
    if (!win) {
        win = std::make_unique<ChartWindow>(*this, kind);
        win->set_application(get_application());
    }
    win->present();
}

// What it lists comes only while it is open, as the feed does.
void MainWindow::showDiscovery() {
    if (!m_discoveryWin) {
        m_discoveryWin = std::make_unique<DiscoveryWindow>(*this);
        m_discoveryWin->set_application(get_application());
        m_discoveryWin->signal_note().connect([this](const std::string &text, bool error) {
            showNotice(text, error ? Gtk::MESSAGE_ERROR : Gtk::MESSAGE_INFO);
        });
    }
    m_discoveryWin->present();
}

void MainWindow::showBeacons() {
    if (!m_beaconsWin) {
        m_beaconsWin = std::make_unique<BeaconsWindow>(*this);
        m_beaconsWin->set_application(get_application());
        m_beaconsWin->setBeacons(m_beacons, m_beaconsAt);
    }
    m_beaconsWin->present();
}

// Nothing is kept here for it, as it is for Beacons: the weather comes only
// when the window asks for it, as it opens.
void MainWindow::showWeather() {
    if (!m_weatherWin) {
        m_weatherWin = std::make_unique<WeatherWindow>(*this);
        m_weatherWin->set_application(get_application());
    }
    m_weatherWin->present();
}

// One window for both, as the device has one map screen, kept told of the
// nodes once made.
MapWindow &MainWindow::mapWindow() {
    if (!m_mapWin) {
        m_mapWin = std::make_unique<MapWindow>(*this);
        m_mapWin->set_application(get_application());
        m_mapWin->setNodes(m_lastNodes);
    }
    return *m_mapWin;
}

void MainWindow::showLocate(uint32_t nodeId, const std::string &name) {
    mapWindow().locate(nodeId, name);
}

void MainWindow::showNodeMap() {
    mapWindow().showAll();
}

// One window, for whichever node it was last opened for, as the device has
// one LOS screen.
void MainWindow::showLineOfSight(uint32_t nodeId, const std::string &name) {
    if (!m_losWin) {
        m_losWin = std::make_unique<LosWindow>(*this);
        m_losWin->set_application(get_application());
    }
    m_losWin->open(nodeId, name);
}

// A node's menu asks the core to open the session (corehost::openAdmin); its
// answer opens the window. Every update after it is the session's, typed here
// or in the web config's terminal.
void MainWindow::showAdmin(const corehost::AdminUpdate &u) {
    if (!m_adminWin) {
        if (!u.opened) return;
        m_adminWin = std::make_unique<AdminWindow>(*this);
        m_adminWin->set_application(get_application());
    }
    m_adminWin->setUpdate(u);
}

void MainWindow::showMqttMonitor() {
    if (!m_mqttWin) {
        m_mqttWin = std::make_unique<MqttMonitorWindow>(*this);
        m_mqttWin->set_application(get_application());
        m_mqttWin->setChannels(m_channels);
        m_mqttWin->signal_note().connect([this](const std::string &text, bool error) {
            showNotice(text, error ? Gtk::MESSAGE_ERROR : Gtk::MESSAGE_INFO);
        });
    }
    m_mqttWin->present();
}

bool MainWindow::chatsShown() {
    return m_views.get_visible_child() == &m_paned;
}

void MainWindow::viewChanged() {
    Gtk::Widget *view = m_views.get_visible_child();
    showTitle();
    // The conversation, out of sight, counts what comes unread.
    sendView();
    // Home comes first now: the composer, or the table, as each is first
    // shown.
    if (view == &m_paned && !m_chatsSeen) {
        m_chatsSeen = true;
        m_chat.focusComposer();
    } else if (view == &m_nodes && !m_nodesSeen) {
        m_nodesSeen = true;
        m_nodes.focusTable();   // not the search, which is first in line
    }
}

void MainWindow::sendView() {
    if (!m_haveConv) return;
    const bool reading = is_active() && chatsShown();
    corehost::setView(m_conv, reading);
    if (reading) m_notifier.read(m_conv);
}

void MainWindow::showTitle() {
    if (m_views.get_visible_child() == &m_home) m_header.set_title("Home");
    else if (!chatsShown()) m_header.set_title("Nodes");
    else m_header.set_title(m_haveConv ? ui::validUtf8(m_convTitle) : Glib::ustring("Camillia"));
}

// The Chats button's dot, which shows while Home or Nodes is: a message not
// read yet.
void MainWindow::showAttention() {
    bool unread = false;
    for (const auto &c : m_channels) unread = unread || (c.unread > 0 && !c.muted);
    for (const auto &d : m_directs) unread = unread || d.unread > 0;
    gtk_container_child_set(GTK_CONTAINER(m_views.gobj()), GTK_WIDGET(m_paned.gobj()), "needs-attention",
                            (gboolean)unread, nullptr);
}

bool MainWindow::onKey(GdkEventKey *e) {
    if (!m_started || (e->state & gtk_accelerator_get_default_mod_mask()) != GDK_CONTROL_MASK) return false;
    switch (e->keyval) {
    case GDK_KEY_1:
    case GDK_KEY_KP_1:
        m_views.set_visible_child(m_home);
        return true;
    case GDK_KEY_2:
    case GDK_KEY_KP_2:
        m_views.set_visible_child(m_paned);
        return true;
    case GDK_KEY_3:
    case GDK_KEY_KP_3:
        m_views.set_visible_child(m_nodes);
        return true;
    case GDK_KEY_f:
    case GDK_KEY_F:
        if (m_views.get_visible_child() != &m_nodes) return false;
        m_nodes.focusSearch();
        return true;
    default:
        return false;
    }
}

void MainWindow::showSubtitle() {
    std::string text = m_self.longName.empty() ? ui::nodeIdText(m_self.id) : m_self.longName;
    if (!m_self.shortName.empty() && m_self.shortName != m_self.longName) text += " (" + m_self.shortName + ")";
    if (m_nodeCount >= 0) text += " · " + std::to_string(m_nodeCount) + (m_nodeCount == 1 ? " node" : " nodes");
    if (!m_radioReady) text += " · radio did not start";
    m_header.set_subtitle(ui::validUtf8(text));
}

void MainWindow::syncSidebar() {
    m_updatingSidebar = true;
    std::vector<ConversationRow *> listed;
    auto rowFor = [this, &listed](const corehost::ConversationId &id, const auto &set) {
        for (auto &row : m_rows) {
            if (row->conv == id) {
                set(*row);
                listed.push_back(row.get());
                return;
            }
        }
        auto row = std::make_unique<ConversationRow>(id);
        set(*row);   // before it is sorted in
        if (id.direct) {
            ConversationRow *self = row.get();
            row->signal_popup_menu().connect([this, self] {
                popupConversationMenu(*self, nullptr);
                return true;
            });
        }
        row->show_all();
        m_sidebar.add(*row);
        listed.push_back(row.get());
        m_rows.push_back(std::move(row));
    };
    for (size_t i = 0; i < m_channels.size(); i++) {
        const corehost::ChannelInfo &c = m_channels[i];
        rowFor({false, (uint32_t)c.index}, [&c, i](ConversationRow &r) { r.setChannel(c, (int)i); });
    }
    for (size_t i = 0; i < m_directs.size(); i++) {
        const corehost::DirectInfo &d = m_directs[i];
        rowFor({true, d.node.id}, [&d, i](ConversationRow &r) { r.setDirect(d, (int)i); });
    }
    for (auto it = m_rows.begin(); it != m_rows.end();) {
        if (std::find(listed.begin(), listed.end(), it->get()) == listed.end()) {
            m_sidebar.remove(**it);
            it = m_rows.erase(it);
        } else {
            ++it;
        }
    }
    m_sidebar.invalidate_sort();
    m_sidebar.invalidate_headers();
    m_updatingSidebar = false;

    // The conversation shown, or the first when it has gone.
    ConversationRow *current = nullptr;
    for (auto &row : m_rows) {
        if (m_haveConv && row->conv == m_conv) current = row.get();
    }
    const bool first = !m_haveConv;
    if (!current) current = dynamic_cast<ConversationRow *>(m_sidebar.get_row_at_index(0));
    if (!current) return;
    if (m_sidebar.get_selected_row() != current) {
        m_sidebar.select_row(*current);   // and on to selectConversation()
    } else {
        selectConversation(current->conv, current->title);   // renamed
    }
    if (first && chatsShown()) m_chat.focusComposer();
}

void MainWindow::popupConversationMenu(ConversationRow &row, const GdkEvent *trigger) {
    m_sideMenu = std::make_unique<Gtk::Menu>();
    m_sideMenu->attach_to_widget(m_sidebar);
    auto *remove = Gtk::manage(new Gtk::MenuItem("_Delete Conversation…", true));
    remove->signal_activate().connect([this, id = row.conv.id, name = row.title] { confirmDeleteDirect(id, name); });
    m_sideMenu->append(*remove);
    m_sideMenu->show_all();
    if (trigger) {
        m_sideMenu->popup_at_pointer(trigger);
    } else {
        m_sideMenu->popup_at_widget(&row, Gdk::GRAVITY_CENTER, Gdk::GRAVITY_NORTH_WEST, nullptr);
    }
}

// The DM screen's delete (src/ui/21_dm.inc).
void MainWindow::confirmDeleteDirect(uint32_t nodeId, const std::string &name) {
    m_confirm = std::make_unique<Gtk::MessageDialog>(*this, ui::validUtf8("Delete the conversation with " + name + "?"),
                                                     false, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_NONE, true);
    m_confirm->set_secondary_text("Its messages are erased from this device.");
    m_confirm->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *remove = m_confirm->add_button("_Delete", Gtk::RESPONSE_ACCEPT)) {
        remove->get_style_context()->add_class("destructive-action");
    }
    m_confirm->set_default_response(Gtk::RESPONSE_CANCEL);
    m_confirm->signal_response().connect([this, nodeId](int response) {
        m_confirm->hide();
        if (response == Gtk::RESPONSE_ACCEPT) corehost::deleteDirect(nodeId);
    });
    m_confirm->show();
}

// The DM screen's New DM (src/ui/21_dm.inc): a node to start a conversation
// with, or to go back to the one there is, as from Nodes.
void MainWindow::showNewConversation() {
    if (m_picker && m_picker->get_visible()) {
        m_picker->present();
        return;
    }
    // A new one each time: the nodes as they are now, and no search left from
    // before.
    m_picker = std::make_unique<NodePicker>(*this);
    if (m_nodeCount >= 0) m_picker->setNodes(m_lastNodes.nodes);
    m_picker->signal_response().connect([this](int response) {
        const uint32_t id = m_picker->selectedId();
        m_picker->hide();
        if (response == Gtk::RESPONSE_ACCEPT && id) corehost::openDirect(id);
    });
    m_picker->present();
}

void MainWindow::selectConversation(const corehost::ConversationId &conv, const std::string &name) {
    const bool moved = !m_haveConv || conv != m_conv;
    m_conv = conv;
    m_haveConv = true;
    m_convTitle = conv.direct ? name : "#" + name;
    bool global = false;
    for (const corehost::ChannelInfo &c : m_channels)
        if (!conv.direct && (uint32_t)c.index == conv.id) global = c.global;
    m_chat.showConversation(conv, name, global);
    showTitle();
    if (moved) sendView();
}

// A conversation, from Nodes or a notification: in the sidebar by now, as the
// core sends DirectsChanged before what opens a conversation with a node.
void MainWindow::showConversation(const corehost::ConversationId &conv) {
    for (auto &row : m_rows) {
        if (row->conv == conv && m_sidebar.get_selected_row() != row.get()) m_sidebar.select_row(*row);
    }
    m_views.set_visible_child(m_paned);
    m_chat.focusComposer();
}

void MainWindow::openConversation(const corehost::ConversationId &conv) {
    if (m_started) showConversation(conv);
    present();
}

void MainWindow::withdrawNotifications() {
    m_notifier.withdrawAll();
}
