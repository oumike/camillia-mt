// SPDX-License-Identifier: GPL-3.0-or-later
#include "main_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <glibmm/markup.h>
#include <gtkmm/image.h>

#include <algorithm>
#include <variant>

#include "ui_util.h"

namespace {

constexpr int kDefaultWidth = 960;
constexpr int kDefaultHeight = 640;
constexpr int kSidebarWidth = 220;
constexpr int kSidebarMinWidth = 140;

}  // namespace

// A channel in the sidebar: its name, whether it is muted, and how many of its
// messages are new.
class ConversationRow : public Gtk::ListBoxRow {
public:
    explicit ConversationRow(const corehost::ChannelInfo &c) {
        get_style_context()->add_class("cam-conv-row");
        m_hash.set_text("#");
        m_hash.get_style_context()->add_class("cam-dim");
        m_name.set_xalign(0.0f);
        m_name.set_ellipsize(Pango::ELLIPSIZE_END);
        m_muted.set_from_icon_name("audio-volume-muted-symbolic", Gtk::ICON_SIZE_MENU);
        m_muted.get_style_context()->add_class("cam-dim");
        m_muted.set_tooltip_text("Muted");
        m_muted.set_no_show_all(true);
        m_badge.get_style_context()->add_class("cam-badge");
        m_badge.set_valign(Gtk::ALIGN_CENTER);
        m_badge.set_no_show_all(true);
        m_box.pack_start(m_hash, false, false);
        m_box.pack_start(m_name, true, true);
        m_box.pack_start(m_muted, false, false);
        m_box.pack_start(m_badge, false, false);
        add(m_box);
        update(c);
    }

    void update(const corehost::ChannelInfo &c) {
        info = c;
        const Glib::ustring name = ui::validUtf8(c.name);
        if (c.unread > 0 && !c.muted) m_name.set_markup("<b>" + Glib::Markup::escape_text(name) + "</b>");
        else m_name.set_text(name);
        m_muted.set_visible(c.muted);
        m_badge.set_text(c.unread > 99 ? "99+" : std::to_string(c.unread));
        m_badge.set_visible(c.unread > 0);
        auto badge = m_badge.get_style_context();
        if (c.muted) badge->add_class("cam-muted");
        else badge->remove_class("cam-muted");
    }

    corehost::ChannelInfo info;

private:
    Gtk::Box   m_box{Gtk::ORIENTATION_HORIZONTAL, 6};
    Gtk::Label m_hash;
    Gtk::Label m_name;
    Gtk::Image m_muted;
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
    m_sidebar.set_header_func([](Gtk::ListBoxRow *row, Gtk::ListBoxRow *before) {
        // The rows are made again whenever the first one could change.
        if (before || row->get_header()) return;
        auto *title = Gtk::manage(new Gtk::Label("Channels"));
        title->set_xalign(0.0f);
        title->get_style_context()->add_class("cam-section");
        title->show();
        row->set_header(*title);
    });
    m_sidebar.signal_row_selected().connect([this](Gtk::ListBoxRow *row) {
        auto *conv = dynamic_cast<ConversationRow *>(row);
        if (m_updatingSidebar || !conv) return;
        selectConversation({false, (uint32_t)conv->info.index}, conv->info.name);
    });
    // A click or Enter, not the arrow keys, which leave the focus to go on.
    m_sidebar.signal_row_activated().connect([this](Gtk::ListBoxRow *) { m_chat.focusComposer(); });
    m_sideScroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_sideScroll.set_size_request(kSidebarMinWidth, -1);
    m_sideScroll.get_style_context()->add_class("sidebar");
    m_sideScroll.get_style_context()->add_class("cam-sidebar");
    m_sideScroll.add(m_sidebar);

    m_paned.pack1(m_sideScroll, false, false);
    m_paned.pack2(m_chat, true, false);
    m_paned.set_position(kSidebarWidth);

    m_stack.set_transition_type(Gtk::STACK_TRANSITION_TYPE_CROSSFADE);
    m_stack.add(m_boot, "boot");
    m_stack.add(m_paned, "main");
    add(m_stack);

    // Not active: what comes is not being read, so it stays new and asks for
    // attention.
    property_is_active().signal_changed().connect([this] {
        if (is_active()) set_urgency_hint(false);
        if (m_haveConv) corehost::setView(m_conv, is_active());
    });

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
    m_rows.clear();
}

void MainWindow::apply(const corehost::CoreEvent &ev) {
    if (const auto *b = std::get_if<corehost::BootStep>(&ev)) {
        m_bootStep.set_text(ui::validUtf8(b->text));
    } else if (const auto *s = std::get_if<corehost::Started>(&ev)) {
        m_started = true;
        m_self = s->self;
        m_radioReady = s->radioReady;
        m_nodeCount = s->nodeCount;
        m_chat.setRadioReady(m_radioReady);
        showSubtitle();
        m_spinner.stop();
        m_stack.set_visible_child(m_paned);
    } else if (const auto *c = std::get_if<corehost::ChannelsChanged>(&ev)) {
        setChannels(c->channels);
    } else if (const auto *h = std::get_if<corehost::ChatHistory>(&ev)) {
        m_chat.setHistory(*h, is_active());
    } else if (const auto *r = std::get_if<corehost::SendResult>(&ev)) {
        m_chat.setSendResult(*r);
    } else if (const auto *t = std::get_if<corehost::TextReceived>(&ev)) {
        bool muted = false;
        for (const auto &ch : m_channels) {
            if (!t->direct && ch.index == t->chanIdx) muted = ch.muted;
        }
        if (!is_active() && !muted) set_urgency_hint(true);
    } else if (const auto *n = std::get_if<corehost::NodeChanged>(&ev)) {
        m_nodeCount = n->nodeCount;
        if (n->node.id == m_self.id) m_self = n->node;
        if (m_started) showSubtitle();
    }
}

void MainWindow::showSubtitle() {
    std::string text = m_self.longName.empty() ? ui::nodeIdText(m_self.id) : m_self.longName;
    if (!m_self.shortName.empty() && m_self.shortName != m_self.longName) text += " (" + m_self.shortName + ")";
    text += " · " + std::to_string(m_nodeCount) + (m_nodeCount == 1 ? " node" : " nodes");
    if (!m_radioReady) text += " · radio did not start";
    m_header.set_subtitle(ui::validUtf8(text));
}

void MainWindow::setChannels(const std::vector<corehost::ChannelInfo> &channels) {
    m_channels = channels;
    bool sameSlots = channels.size() == m_rows.size();
    for (size_t i = 0; sameSlots && i < channels.size(); i++) sameSlots = m_rows[i]->info.index == channels[i].index;
    if (sameSlots) {
        for (size_t i = 0; i < channels.size(); i++) m_rows[i]->update(channels[i]);
    } else {
        m_updatingSidebar = true;
        for (auto &row : m_rows) m_sidebar.remove(*row);
        m_rows.clear();
        for (const auto &c : channels) {
            auto row = std::make_unique<ConversationRow>(c);
            row->show_all();
            m_sidebar.add(*row);
            m_rows.push_back(std::move(row));
        }
        m_updatingSidebar = false;
    }

    // The conversation shown, or the first channel when it has gone.
    ConversationRow *current = nullptr;
    for (auto &row : m_rows) {
        if (m_haveConv && !m_conv.direct && (uint32_t)row->info.index == m_conv.id) current = row.get();
    }
    const bool first = !m_haveConv;
    if (!current && !m_rows.empty()) current = m_rows.front().get();
    if (!current) return;
    if (m_sidebar.get_selected_row() != current) {
        m_sidebar.select_row(*current);   // and on to selectConversation()
    } else {
        selectConversation({false, (uint32_t)current->info.index}, current->info.name);   // renamed
    }
    if (first) m_chat.focusComposer();
}

void MainWindow::selectConversation(const corehost::ConversationId &conv, const std::string &name) {
    const bool moved = !m_haveConv || conv != m_conv;
    m_conv = conv;
    m_haveConv = true;
    m_chat.showConversation(conv, name);
    m_header.set_title(ui::validUtf8(conv.direct ? name : "#" + name));
    if (moved) corehost::setView(conv, is_active());
}
