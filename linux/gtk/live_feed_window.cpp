// SPDX-License-Identifier: GPL-3.0-or-later
#include "live_feed_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <giomm/menu.h>
#include <gtkmm/listboxrow.h>

#include <stdio.h>

#include <algorithm>
#include <set>

#include "ui_util.h"

namespace {

constexpr int kDefaultWidth = 560;
constexpr int kDefaultHeight = 600;
// How long "Live feed cleared" shows, as on the LVGL screen.
constexpr unsigned kClearedMs = 2200;

// The filters, as the picker lists them, by their live.filter targets.
struct FilterKey {
    liveline::Filter filter;
    const char      *key;
};
constexpr FilterKey kFilters[liveline::kFilterCount] = {
    {liveline::Filter::All, "all"},
    {liveline::Filter::Text, "text"},
    {liveline::Filter::Dm, "dm"},
    {liveline::Filter::Pos, "position"},
    {liveline::Filter::Tlm, "telemetry"},
    {liveline::Filter::Node, "node"},
    {liveline::Filter::Ack, "ack"},
    {liveline::Filter::Enc, "encrypted"},
    {liveline::Filter::Error, "error"},
    {liveline::Filter::Other, "other"},
};

// PrefsWindow's: what the panels leave of the screen.
bool workArea(Gdk::Rectangle &area) {
    auto display = Gdk::Display::get_default();
    if (!display) return false;
    auto monitor = display->get_primary_monitor();
    if (!monitor && display->get_n_monitors() > 0) monitor = display->get_monitor(0);
    if (!monitor) return false;
    monitor->get_workarea(area);
    return true;
}

}  // namespace

// A message of the feed, in words and in its kind's colours.
class LiveRow : public Gtk::ListBoxRow {
public:
    LiveRow() {
        get_style_context()->add_class("cam-live-row");
        set_activatable(false);
        set_selectable(false);
        m_text.get_style_context()->add_class("cam-live-line");
        m_text.set_xalign(0.0f);
        m_text.set_line_wrap(true);
        m_text.set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
        // To copy from, with the mouse: the keyboard moves by the rows.
        m_text.set_selectable(true);
        m_text.set_can_focus(false);
        add(m_text);
        show_all();
    }

    void set(const liveline::Message &m, liveline::Class k, const Glib::RefPtr<Gtk::CssProvider> &css) {
        // Cut where the core's short form was, a name can end mid-character.
        if (!m_set || m.text != message.text) m_text.set_text(ui::validUtf8(liveline::format(m.text)));
        m_set = true;
        message = m;
        kind = k;
        if (css != m_css) {
            auto style = m_text.get_style_context();
            if (m_css) style->remove_provider(m_css);
            style->add_provider(css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            m_css = css;
        }
    }

    liveline::Message message;
    liveline::Class   kind = liveline::Class::Default;

private:
    bool       m_set = false;
    Gtk::Label m_text;
    Glib::RefPtr<Gtk::CssProvider> m_css;
};

LiveFeedWindow::LiveFeedWindow(Gtk::Window &parent) {
    set_title("Live Feed");
    set_transient_for(parent);
    m_header.set_title("Live Feed");
    m_header.set_show_close_button(true);

    // The picker's: the kinds, one at a time, then MQTT's traffic in or out.
    auto kinds = Gio::Menu::create();
    for (const FilterKey &f : kFilters)
        kinds->append(liveline::filterName(f.filter), std::string("live.filter::") + f.key);
    auto mqtt = Gio::Menu::create();
    mqtt->append("Include MQTT Traffic", "live.mqtt");
    auto menu = Gio::Menu::create();
    menu->append_section(kinds);
    menu->append_section(mqtt);
    m_filterText.set_text("Filter");
    m_filterArrow.set_from_icon_name("pan-down-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_filterLabel.pack_start(m_filterText, false, false);
    m_filterLabel.pack_start(m_filterArrow, false, false);
    m_filterButton.add(m_filterLabel);
    m_filterButton.set_menu_model(menu);
    m_filterButton.set_tooltip_text("Show one kind of traffic (F), or leave out what came by MQTT (M)");
    m_header.pack_start(m_filterButton);
    m_clear.set_label("Clear");
    m_clear.set_tooltip_text("Empty the feed (C)");
    m_clear.set_sensitive(false);
    m_clear.signal_clicked().connect(sigc::mem_fun(*this, &LiveFeedWindow::clear));
    m_header.pack_end(m_clear);
    set_titlebar(m_header);

    m_actions = Gio::SimpleActionGroup::create();
    m_filterAction =
        m_actions->add_action_radio_string("filter", sigc::mem_fun(*this, &LiveFeedWindow::pickFilter), "all");
    m_mqttAction = m_actions->add_action_bool("mqtt", sigc::mem_fun(*this, &LiveFeedWindow::toggleMqtt), true);
    insert_action_group("live", m_actions);

    m_emptyTitle.get_style_context()->add_class("cam-live-empty-title");
    m_emptyTitle.set_line_wrap(true);
    m_emptyTitle.set_justify(Gtk::JUSTIFY_CENTER);
    m_emptyText.get_style_context()->add_class("cam-live-empty-text");
    m_emptyText.set_line_wrap(true);
    m_emptyText.set_justify(Gtk::JUSTIFY_CENTER);
    m_emptyText.set_max_width_chars(48);
    m_empty.get_style_context()->add_class("cam-live-empty");
    m_empty.set_valign(Gtk::ALIGN_CENTER);
    m_empty.pack_start(m_emptyTitle, false, false);
    m_empty.pack_start(m_emptyText, false, false);
    m_empty.show_all();
    m_list.set_placeholder(m_empty);
    m_list.get_style_context()->add_class("cam-live");
    m_list.set_selection_mode(Gtk::SELECTION_NONE);
    m_list.set_filter_func([this](Gtk::ListBoxRow *row) { return shows(*static_cast<LiveRow *>(row)); });
    // Once the rows are placed.
    m_list.signal_size_allocate().connect([this](Gtk::Allocation &) { keepPlace(); }, true);
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.add(m_list);
    add(m_scroll);

    // Closed, it is only hidden.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    // The core sends the feed only while it is open, all of it as it opens.
    signal_show().connect([] { corehost::openLiveFeed(); });
    signal_hide().connect([this] {
        corehost::closeLiveFeed();
        m_filterButton.set_active(false);
        // A way of looking at the feed, not a setting, as the LVGL screen has
        // it: put back as it closes, so it is never in force unseen.
        m_filter = liveline::Filter::All;
        m_noMqtt = false;
        m_filterAction->change_state(Glib::ustring("all"));
        m_mqttAction->change_state(true);
        m_clearedTimer.disconnect();
        m_cleared = false;
        dropRows();
        filterChanged();
    });
    signal_key_press_event().connect(sigc::mem_fun(*this, &LiveFeedWindow::onKey), false);

    filterChanged();
    int width = kDefaultWidth, height = kDefaultHeight;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        height = std::min(height, area.get_height() * 9 / 10);
    }
    set_default_size(width, height);
    show_all_children();
}

LiveFeedWindow::~LiveFeedWindow() {
    m_clearedTimer.disconnect();
    m_rows.clear();
}

void LiveFeedWindow::setUpdate(const corehost::LiveFeedUpdate &u) {
    // One sent before it closed, still on its way.
    if (!get_visible()) return;
    if (!m_haveGeneration || u.generation != m_generation) {
        dropRows();
        m_haveGeneration = true;
        m_generation = u.generation;
    }
    notePlace();
    bool changed = false;
    std::set<int> seqs;
    for (const liveline::Message &m : u.messages) seqs.insert(m.seq);
    for (auto it = m_rows.begin(); it != m_rows.end();) {
        if (seqs.count(it->first)) {
            ++it;
            continue;
        }
        m_list.remove(*it->second);
        it = m_rows.erase(it);
        changed = true;
    }
    // Both newest first, so a row kept is already where it goes.
    for (size_t i = 0; i < u.messages.size(); i++) {
        const liveline::Message &m = u.messages[i];
        auto it = m_rows.find(m.seq);
        if (it != m_rows.end() && it->second->message == m) continue;
        const liveline::Class kind = liveline::classify(m.text);
        if (it == m_rows.end()) {
            auto row = std::make_unique<LiveRow>();
            row->set(m, kind, rowCss(m, kind));
            m_list.insert(*row, (int)i);
            m_rows.emplace(m.seq, std::move(row));
        } else {
            it->second->set(m, kind, rowCss(m, kind));
            it->second->changed();   // its kind, to the filter
        }
        changed = true;
    }
    if (!changed) m_anchored = false;
    m_clear.set_sensitive(!m_rows.empty());
}

void LiveFeedWindow::pickFilter(const Glib::ustring &key) {
    // As the LVGL picker: a kind picked closes it; MQTT's switch leaves it open.
    m_filterButton.set_active(false);
    for (const FilterKey &f : kFilters) {
        if (key != f.key) continue;
        m_filterAction->change_state(key);
        if (f.filter != m_filter) {
            m_filter = f.filter;
            filterChanged();
        }
        return;
    }
}

void LiveFeedWindow::toggleMqtt() {
    m_noMqtt = !m_noMqtt;
    m_mqttAction->change_state(!m_noMqtt);
    filterChanged();
}

void LiveFeedWindow::filterChanged() {
    std::string subtitle = std::string("Filter: ") + liveline::filterName(m_filter);
    if (m_noMqtt) subtitle += " \u00b7 No MQTT";
    m_header.set_subtitle(subtitle);
    m_list.invalidate_filter();
    showEmpty();
    m_anchored = false;
    m_scroll.get_vadjustment()->set_value(0);
}

bool LiveFeedWindow::shows(const LiveRow &row) const {
    if (m_noMqtt && row.message.viaMqtt) return false;
    return liveline::matches(m_filter, row.kind);
}

void LiveFeedWindow::clear() {
    corehost::clearLiveFeed();
    // Said for a moment, so the empty feed is not taken for a dead radio.
    m_cleared = true;
    showEmpty();
    m_clearedTimer.disconnect();
    m_clearedTimer = Glib::signal_timeout().connect(
        [this] {
            m_cleared = false;
            showEmpty();
            return false;
        },
        kClearedMs);
}

// The LVGL screen's words. Naming the filter matters: an empty feed under one
// looks just like a dead radio.
void LiveFeedWindow::showEmpty() {
    std::string title, text;
    if (m_cleared) {
        title = "Live feed cleared";
    } else if (m_filter == liveline::Filter::All && !m_noMqtt) {
        title = "No live traffic yet";
        text = "What this node sends and hears shows here as it happens, the newest first.";
    } else {
        std::string what = liveline::filterName(m_filter);
        if (m_noMqtt) what = m_filter == liveline::Filter::All ? "non-MQTT" : "non-MQTT " + what;
        title = "No " + what + " traffic yet";
        text = "The filter is on: press F to change it.";
    }
    m_emptyTitle.set_text(title);
    m_emptyText.set_text(text);
    m_emptyText.set_visible(!text.empty());
}

void LiveFeedWindow::dropRows() {
    for (auto &entry : m_rows) m_list.remove(*entry.second);
    m_rows.clear();
    m_haveGeneration = false;
    m_anchored = false;
    m_clear.set_sensitive(false);
}

void LiveFeedWindow::notePlace() {
    m_anchored = false;
    const double value = m_scroll.get_vadjustment()->get_value();
    if (value <= 2) return;
    auto *row = dynamic_cast<LiveRow *>(m_list.get_row_at_y((int)value));
    if (!row) return;
    m_anchored = true;
    m_anchorSeq = row->message.seq;
    m_anchorOffset = value - row->get_allocation().get_y();
}

void LiveFeedWindow::keepPlace() {
    if (!m_anchored) return;
    m_anchored = false;
    const auto it = m_rows.find(m_anchorSeq);
    if (it == m_rows.end() || !it->second->get_child_visible()) return;
    auto adjustment = m_scroll.get_vadjustment();
    const double value = it->second->get_allocation().get_y() + m_anchorOffset;
    adjustment->set_value(std::min(value, adjustment->get_upper() - adjustment->get_page_size()));
}

// One a colour pair, as the LVGL screen colours a line by its kind.
Glib::RefPtr<Gtk::CssProvider> LiveFeedWindow::rowCss(const liveline::Message &m, liveline::Class kind) {
    const liveline::Rgb fg = liveline::textColor(kind, m.color);
    const liveline::Rgb bg = liveline::backgroundColor(kind);
    const int opacity = liveline::backgroundOpacity(kind, m.color);
    // Not printf's %f, which writes the locale's decimal point.
    char text[128];
    snprintf(text, sizeof text, "label { color: rgb(%d,%d,%d); background-color: rgba(%d,%d,%d,%d.%02d); }", fg.r,
             fg.g, fg.b, bg.r, bg.g, bg.b, opacity / 100, opacity % 100);
    Glib::RefPtr<Gtk::CssProvider> &css = m_css[text];
    if (!css) {
        css = Gtk::CssProvider::create();
        try {
            css->load_from_data(text);
        } catch (const Glib::Error &) {
        }
    }
    return css;
}

bool LiveFeedWindow::onKey(GdkEventKey *e) {
    // The filter's menu has the keys while it is open: Escape closes it.
    if (m_filterButton.get_active()) return false;
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if ((e->keyval == GDK_KEY_Escape && mods == 0) ||
        (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W))) {
        hide();
        return true;
    }
    // C, F and M, as the LVGL screen has them.
    if (mods != 0 && mods != GDK_SHIFT_MASK) return false;
    switch (gdk_keyval_to_lower(e->keyval)) {
    case GDK_KEY_c:
        if (m_clear.get_sensitive()) clear();
        return true;
    case GDK_KEY_f: m_filterButton.set_active(true); return true;
    case GDK_KEY_m: toggleMqtt(); return true;
    default: return false;
    }
}
