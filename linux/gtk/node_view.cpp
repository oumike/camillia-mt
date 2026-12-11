// SPDX-License-Identifier: GPL-3.0-or-later
#include "node_view.h"

#include <glib.h>
#include <glibmm/base64.h>
#include <glibmm/markup.h>
#include <gtkmm/cellrendererpixbuf.h>
#include <gtkmm/image.h>
#include <gtkmm/menuitem.h>
#include <gtkmm/separator.h>
#include <gtkmm/separatormenuitem.h>
#include <gtkmm/window.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#include <algorithm>
#include <functional>
#include <set>

#include "ui_util.h"

namespace {

using corehost::NodeActionResult;
using corehost::NodeInfo;

constexpr int      kDetailWidth = 300;
constexpr int      kChipWidth = 64;      // the chip column: names line up after it
constexpr int      kNameMinWidth = 160;
constexpr unsigned kAgeSeconds = 30;     // how often "5 min" is brought up to date
constexpr unsigned kStatusSeconds = 6;   // how long a note that went well stays
const char *const  kUnknown = "—";

// Config.DeviceConfig.Role, in its order.
const char *const kRoles[] = {"Client",        "Client mute",    "Router",      "Router client",
                              "Repeater",      "Tracker",        "Sensor",      "TAK",
                              "Client hidden", "Lost and found", "TAK tracker", "Router late",
                              "Client base"};

std::string fmt(const char *format, ...) G_GNUC_PRINTF(1, 2);
std::string fmt(const char *format, ...) {
    char buf[64];
    va_list ap;
    va_start(ap, format);
    vsnprintf(buf, sizeof buf, format, ap);
    va_end(ap);
    return buf;
}

// A cell set only when it changes: each change sorts the row again.
template <class T>
void put(const Gtk::TreeRow &row, const Gtk::TreeModelColumn<T> &col, const T &value) {
    const T now = row[col];
    if (!(now == value)) row[col] = value;
}

// NaN, not known, as equal to itself.
void put(const Gtk::TreeRow &row, const Gtk::TreeModelColumn<double> &col, double value) {
    const double now = row[col];
    if (now == value || (isnan(now) && isnan(value))) return;
    row[col] = value;
}

std::string roleText(int role) {
    if (role < 0) return {};
    if (role < (int)G_N_ELEMENTS(kRoles)) return kRoles[role];
    return "Role " + std::to_string(role);
}

// "Direct" is a claim only a known hop count makes (17_nodes_actions.inc).
std::string hopsText(const NodeInfo &n) {
    if (n.hops < 0) return kUnknown;
    return n.hops == 0 ? "Direct" : std::to_string(n.hops);
}

// Meshtastic sends 0 for a reading it does not have.
std::string batteryText(const NodeInfo &n) {
    if (!n.hasDevice || n.battery <= 0) return kUnknown;
    return n.battery > 100 ? "Powered" : fmt("%.0f%%", n.battery);
}

Glib::ustring chipMarkup(const corehost::NodeName &name, const std::string &color) {
    return "<span background=\"" + color + "\" foreground=\"#ffffff\" weight=\"bold\" size=\"small\"> " +
           Glib::Markup::escape_text(ui::validUtf8(ui::chipText(name))) + " </span>";
}

// `sentence`: "5 minutes ago" for the details; else "5 min" for the table.
std::string agoText(gint64 seconds, bool sentence) {
    const gint64 s = std::max<gint64>(0, seconds);
    if (s < 60) return sentence ? "Just now" : "now";
    static const struct {
        gint64      seconds;
        const char *one, *many, *brief;
    } kUnits[] = {{86400, "day", "days", "d"}, {3600, "hour", "hours", "h"}, {60, "minute", "minutes", "min"}};
    for (const auto &u : kUnits) {
        if (s < u.seconds) continue;
        const gint64 v = s / u.seconds;
        const std::string count = std::to_string(v);
        return sentence ? count + " " + (v == 1 ? u.one : u.many) + " ago" : count + " " + u.brief;
    }
    return kUnknown;
}

// An archived node's time, as the wall clock had it: "Yesterday at 14:32".
std::string whenText(uint32_t epoch, const std::string &clock) {
    if (!ui::validTime(epoch)) return kUnknown;
    const std::string day = ui::dayText((time_t)epoch);
    return clock.empty() ? day : day + " at " + clock;
}

// How long ago an archived node was last heard, for the table: it was heard
// before Camillia started, so by the wall clock.
std::string archivedAge(uint32_t epoch) {
    return ui::validTime(epoch) ? agoText((gint64)time(nullptr) - (gint64)epoch, false) : kUnknown;
}

// The name column's sort key: none for a node that goes by its ID, which has
// no name to sort by.
std::string nameKeyOf(const corehost::NodeName &n) {
    if (n.longName.empty() && n.shortName.empty()) return {};
    gchar *key = g_utf8_collate_key(ui::validUtf8(ui::displayName(n)).casefold().c_str(), -1);
    std::string out = key;
    g_free(key);
    return out;
}

// What a search matches: the name, the short name and the ID.
std::string searchTextOf(const corehost::NodeName &n) {
    return ui::validUtf8(ui::displayName(n) + "\n" + n.shortName + "\n" + ui::nodeIdText(n.id)).casefold().raw();
}

// An archived node's whenText(), for its date in full.
std::string whenTip(uint32_t epoch, const std::string &clock) {
    return ui::validTime(epoch) ? ui::fullTime((time_t)epoch, clock) : std::string();
}

struct Section {
    int         first;   // its first field
    const char *title;
};

// The details pane's fields, a key and its value a row, under the titles of
// their sections.
void layFields(Gtk::Grid &grid, const char *const keyTexts[], Gtk::Label keys[], Gtk::Label values[], int count,
               const Section sections[], Gtk::Label titles[], int sectionCount) {
    grid.set_column_spacing(12);
    grid.set_row_spacing(4);
    int row = 0, section = 0;
    for (int f = 0; f < count; f++) {
        if (section < sectionCount && sections[section].first == f) {
            Gtk::Label &title = titles[section];
            title.set_text(sections[section].title);
            title.set_xalign(0.0f);
            title.get_style_context()->add_class("cam-field-section");
            grid.attach(title, 0, row++, 2, 1);
            section++;
        }
        keys[f].set_text(keyTexts[f]);
        keys[f].set_xalign(0.0f);
        keys[f].set_valign(Gtk::ALIGN_START);
        keys[f].get_style_context()->add_class("cam-field-key");
        values[f].set_xalign(0.0f);
        values[f].set_hexpand(true);
        values[f].set_line_wrap(true);
        values[f].set_selectable(true);
        values[f].set_can_focus(false);
        grid.attach(keys[f], 0, row, 1, 1);
        grid.attach(values[f], 1, row, 1, 1);
        row++;
    }
}

// Base64, as the Meshtastic apps show a public key: one to compare with.
std::string keyText(const corehost::PublicKey &key) {
    return Glib::Base64::encode(std::string(reinterpret_cast<const char *>(key.data()), key.size()));
}

std::string secondsText(uint32_t s) {
    return std::to_string(s) + (s == 1 ? " second" : " seconds");
}

// A node of a traceroute's path.
std::string hopText(const corehost::NodeName &n) {
    return n.id == 0xFFFFFFFF ? "Unknown node" : ui::displayName(n);
}

// One way of a traceroute's path: a line a hop, as the LVGL apps list them.
std::string pathText(const std::vector<corehost::TraceHop> &hops) {
    std::string s;
    for (size_t i = 1; i < hops.size(); i++) {
        const corehost::TraceHop &h = hops[i];
        s += "\n" + hopText(hops[i - 1].node) + " → " + hopText(h.node) + ", ";
        s += h.viaMqtt ? "over MQTT" : h.hasSnr ? fmt("SNR %.1f dB", h.snr) : "SNR unknown";
    }
    return s;
}

}  // namespace

NodeView::NodeView() {
    buildTable();
    buildDetails();
    m_paned.pack1(m_left, true, false);
    m_paned.pack2(m_detailScroll, false, false);
    add(m_paned);

    m_slideClose.set_image_from_icon_name("window-close-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_slideClose.set_relief(Gtk::RELIEF_NONE);
    m_slideClose.set_tooltip_text("Close (Esc)");
    m_slideClose.set_halign(Gtk::ALIGN_END);
    m_slideClose.set_margin_top(4);
    m_slideClose.set_margin_end(4);
    m_slideClose.signal_clicked().connect([this] { showSlide(false); });
    m_slideBox.get_style_context()->add_class("cam-slide-over");
    m_slideBox.pack_start(m_slideClose, false, false);
    m_slide.add(m_slideBox);
    m_slide.set_transition_type(Gtk::REVEALER_TRANSITION_TYPE_SLIDE_LEFT);
    m_slide.set_halign(Gtk::ALIGN_END);
    m_slide.set_valign(Gtk::ALIGN_FILL);
    m_slide.set_no_show_all(true);
    m_slide.signal_key_press_event().connect([this](GdkEventKey *e) {
        if (e->keyval != GDK_KEY_Escape) return false;
        showSlide(false);
        return true;
    }, false);
    // Hidden once slid away, so the table under it takes the clicks.
    m_slide.property_child_revealed().signal_changed().connect([this] {
        if (!m_slide.get_reveal_child() && !m_slide.get_child_revealed()) m_slide.hide();
    });
    add_overlay(m_slide);
    m_ageTimer = Glib::signal_timeout().connect_seconds(sigc::mem_fun(*this, &NodeView::updateAges), kAgeSeconds);
    show_all_children();
}

NodeView::~NodeView() {
    m_ageTimer.disconnect();
    m_statusTimer.disconnect();
}

// The search filter and the sort over m_store, shown in the table, sorted the
// way it was.
void NodeView::attachModels() {
    int column = m_cols.rank.index();
    Gtk::SortType order = Gtk::SORT_ASCENDING;
    if (m_sort) m_sort->get_sort_column_id(column, order);
    m_filter = Gtk::TreeModelFilter::create(m_store);
    m_filter->set_visible_func([this](const Gtk::TreeModel::const_iterator &it) {
        if (m_query.empty()) return true;
        const std::string s = (*it)[m_cols.search];
        return s.find(m_query) != std::string::npos;
    });
    m_sort = Gtk::TreeModelSort::create(m_filter);
    using Iter = Gtk::TreeModel::iterator;
    m_sort->set_sort_func(m_cols.rank, [this](const Iter &a, const Iter &b) {
        if (const int c = byArchived(a, b, sortDirection())) return c;
        return byRank(a, b, 1);
    });
    m_sort->set_sort_func(m_cols.nameKey, [this](const Iter &a, const Iter &b) {
        const std::string x = (*a)[m_cols.nameKey], y = (*b)[m_cols.nameKey];
        const int dir = sortDirection();
        if (const int c = byArchived(a, b, dir)) return c;
        // A node that goes by its ID ("") has no name to sort by: last, either way.
        if (x.empty() != y.empty()) return (x.empty() ? 1 : -1) * dir;
        const int c = x.compare(y);
        return c ? (c < 0 ? -1 : 1) : byRank(a, b, dir);
    });
    for (const Gtk::TreeModelColumn<double> *key :
         {&m_cols.heardKey, &m_cols.hopsKey, &m_cols.snrKey, &m_cols.distanceKey, &m_cols.batteryKey}) {
        m_sort->set_sort_func(*key, [this, key](const Iter &a, const Iter &b) { return compareKeys(a, b, *key); });
    }
    m_sort->set_sort_column(column, order);
    m_tree.set_model(m_sort);
}

void NodeView::buildTable() {
    m_store = Gtk::ListStore::create(m_cols);
    attachModels();
    m_tree.set_enable_search(false);   // the search entry's job
    m_tree.get_selection()->set_mode(Gtk::SELECTION_SINGLE);

    // The favourites, and a header that puts the table back in the core's
    // order: favourites first.
    auto *star = Gtk::manage(new Gtk::TreeViewColumn());
    auto *starCell = Gtk::manage(new Gtk::CellRendererPixbuf());
    starCell->property_icon_name() = "starred-symbolic";
    star->pack_start(*starCell, false);
    star->add_attribute(starCell->property_visible(), m_cols.favorite);
    auto *starHead = Gtk::manage(new Gtk::Image());
    starHead->set_from_icon_name("starred-symbolic", Gtk::ICON_SIZE_MENU);
    starHead->set_tooltip_text("The node list's order: favorites first");
    starHead->show();
    star->set_widget(*starHead);
    star->set_sort_column(m_cols.rank);
    m_tree.append_column(*star);

    m_nameColumn = Gtk::manage(new Gtk::TreeViewColumn("Name"));
    auto *chip = Gtk::manage(new Gtk::CellRendererText());
    chip->property_xalign() = 0.5f;
    chip->set_fixed_size(kChipWidth, -1);
    m_nameColumn->pack_start(*chip, false);
    m_nameColumn->add_attribute(*chip, "markup", m_cols.chip);
    auto *name = Gtk::manage(new Gtk::CellRendererText());
    name->property_ellipsize() = Pango::ELLIPSIZE_END;
    m_nameColumn->pack_start(*name, true);
    m_nameColumn->add_attribute(name->property_text(), m_cols.name);
    m_nameColumn->add_attribute(name->property_sensitive(), m_cols.sensitive);
    m_nameColumn->add_attribute(name->property_style(), m_cols.nameStyle);
    auto *warning = Gtk::manage(new Gtk::CellRendererPixbuf());
    warning->property_icon_name() = "dialog-warning-symbolic";
    m_nameColumn->pack_start(*warning, false);
    m_nameColumn->add_attribute(warning->property_visible(), m_cols.keyChanged);
    m_nameColumn->set_expand(true);
    m_nameColumn->set_resizable(true);
    m_nameColumn->set_min_width(kNameMinWidth);
    m_nameColumn->set_sort_column(m_cols.nameKey);
    m_tree.append_column(*m_nameColumn);

    // No ID column: the details show it, a search finds it, and a node with
    // no name goes by it. The table has the room for the rest at 960 wide.
    addColumn("Heard", m_cols.heard, m_cols.heardKey);
    addColumn("Hops", m_cols.hops, m_cols.hopsKey);
    addColumn("SNR", m_cols.snr, m_cols.snrKey);
    addColumn("Distance", m_cols.distance, m_cols.distanceKey);
    addColumn("Battery", m_cols.battery, m_cols.batteryKey);

    m_selectionChanged =
        m_tree.get_selection()->signal_changed().connect(sigc::mem_fun(*this, &NodeView::showDetails));
    // A double-click or Enter: the conversation; for an archived node, which
    // has none until it is back on the list, Restore.
    m_tree.signal_row_activated().connect([this](const Gtk::TreeModel::Path &path, Gtk::TreeViewColumn *) {
        const auto it = m_sort->get_iter(path);
        if (!it) return;
        const uint32_t id = (*it)[m_cols.id];
        if ((*it)[m_cols.archived]) confirmRestore(id);
        else corehost::openDirect(id);
    });
    m_tree.signal_key_press_event().connect(
        [this](GdkEventKey *e) {
            const bool plain = !(e->state & gtk_accelerator_get_default_mod_mask());
            if (plain && (e->keyval == GDK_KEY_Delete || e->keyval == GDK_KEY_KP_Delete)) {
                if (const uint32_t id = selectedId()) confirmRemove(id);
                return true;
            }
            // Typing in the table searches it.
            return ui::typeIntoSearch(m_search, e);
        },
        false);
    m_tree.signal_popup_menu().connect([this] {
        popupMenuAtCursor();
        return true;
    });
    // A node's menu, on its row, which it picks.
    m_press = Gtk::GestureMultiPress::create(m_tree);
    m_press->set_button(GDK_BUTTON_SECONDARY);
    m_press->set_propagation_phase(Gtk::PHASE_CAPTURE);
    m_press->signal_pressed().connect([this](int, double x, double y) {
        int bx = 0, by = 0, cellX = 0, cellY = 0;
        m_tree.convert_widget_to_bin_window_coords((int)x, (int)y, bx, by);
        Gtk::TreeModel::Path path;
        Gtk::TreeViewColumn *column = nullptr;
        if (by < 0 || !m_tree.get_path_at_pos(bx, by, path, column, cellX, cellY)) return;
        const auto it = m_sort->get_iter(path);
        if (!it) return;
        const GdkEvent *trigger = m_press->get_last_event(m_press->get_current_sequence());
        m_press->set_state(Gtk::EVENT_SEQUENCE_CLAIMED);
        m_tree.set_cursor(path);
        if (buildMenu((*it)[m_cols.id])) m_menu->popup_at_pointer(trigger);
    });

    // A narrow window's details slide over when a row is clicked.
    m_rowClick = Gtk::GestureMultiPress::create(m_tree);
    m_rowClick->set_button(GDK_BUTTON_PRIMARY);
    m_rowClick->set_propagation_phase(Gtk::PHASE_CAPTURE);
    m_rowClick->signal_released().connect([this](int, double, double) {
        // Once the table has picked the row.
        Glib::signal_idle().connect_once([this] {
            if (m_narrow && m_shown) showSlide(true);
        });
    });

    m_tableScroll.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    m_tableScroll.set_vexpand(true);
    m_tableScroll.add(m_tree);
    m_empty.get_style_context()->add_class("cam-dim");
    m_empty.set_line_wrap(true);
    m_empty.set_justify(Gtk::JUSTIFY_CENTER);
    m_empty.set_margin_start(24);
    m_empty.set_margin_end(24);
    m_tableStack.add(m_tableScroll, "table");
    m_tableStack.add(m_empty, "empty");

    m_bar.get_style_context()->add_class("cam-nodes-bar");
    m_search.set_placeholder_text("Search nodes");
    m_search.set_tooltip_text("Name, short name or number (Ctrl+F)");
    m_search.signal_search_changed().connect([this] {
        std::string q = m_search.get_text().casefold().raw();
        const size_t first = q.find_first_not_of(" \t");
        q = first == std::string::npos ? std::string() : q.substr(first, q.find_last_not_of(" \t") - first + 1);
        if (q == m_query) return;
        m_query = q;
        m_filter->refilter();
        updateEmpty();
    });
    // Enter: on to the first match.
    m_search.signal_activate().connect([this] {
        const auto rows = m_sort->children();
        if (rows.empty()) return;
        m_tree.set_cursor(m_sort->get_path(rows.begin()));
        m_tree.grab_focus();
    });
    m_search.signal_stop_search().connect([this] {
        m_search.set_text("");
        m_tree.grab_focus();
    });
    m_bar.pack_start(m_search, true, true);

    m_status.set_show_close_button(true);
    m_statusText.set_xalign(0.0f);
    m_statusText.set_line_wrap(true);
    m_statusText.show();
    if (auto *area = dynamic_cast<Gtk::Container *>(m_status.get_content_area())) area->add(m_statusText);
    m_status.signal_response().connect([this](int) { m_status.hide(); });
    m_status.set_no_show_all(true);

    m_left.pack_start(m_bar, false, false);
    m_left.pack_start(*Gtk::manage(new Gtk::Separator()), false, false);
    m_left.pack_start(m_status, false, false);
    m_left.pack_start(m_tableStack, true, true);
    updateEmpty();
}

// A column of numbers, right-aligned, sorting on its key.
void NodeView::addColumn(const char *title, const Gtk::TreeModelColumn<Glib::ustring> &text,
                         const Gtk::TreeModelColumn<double> &sortKey) {
    auto *column = Gtk::manage(new Gtk::TreeViewColumn(title));
    auto *cell = Gtk::manage(new Gtk::CellRendererText());
    column->pack_start(*cell, true);
    column->add_attribute(cell->property_text(), text);
    column->add_attribute(cell->property_sensitive(), m_cols.sensitive);
    cell->property_xalign() = 1.0f;
    column->set_alignment(1.0f);
    column->set_resizable(true);
    column->set_sort_column(sortKey);
    m_tree.append_column(*column);
}

void NodeView::buildDetails() {
    m_placeholder.set_text("Pick a node to see it here.");
    m_placeholder.get_style_context()->add_class("cam-dim");
    m_placeholder.set_line_wrap(true);
    m_placeholder.set_justify(Gtk::JUSTIFY_CENTER);
    m_placeholder.set_margin_start(18);
    m_placeholder.set_margin_end(18);

    m_chip.get_style_context()->add_class("cam-chip");
    m_chip.get_style_context()->add_class("cam-chip-large");
    m_chip.set_valign(Gtk::ALIGN_CENTER);
    m_chipCss = Gtk::CssProvider::create();
    m_chip.get_style_context()->add_provider(m_chipCss, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    m_name.get_style_context()->add_class("cam-node-name");
    m_name.set_xalign(0.0f);
    m_name.set_line_wrap(true);
    m_name.set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
    m_name.set_selectable(true);
    m_name.set_can_focus(false);   // selectable by the mouse, and no stop for Tab
    m_titleBox.pack_start(m_chip, false, false);
    m_titleBox.pack_start(m_name, true, true);

    m_sub.get_style_context()->add_class("cam-dim");
    m_sub.set_xalign(0.0f);
    m_sub.set_line_wrap(true);
    m_sub.set_selectable(true);
    m_sub.set_can_focus(false);

    // Over its actions: what to do about it comes first.
    m_keyBar.set_message_type(Gtk::MESSAGE_WARNING);
    m_keyText.set_text("It is advertising a new encryption key.");
    m_keyText.set_xalign(0.0f);
    m_keyText.set_line_wrap(true);
    m_keyText.show();
    if (auto *area = dynamic_cast<Gtk::Container *>(m_keyBar.get_content_area())) area->add(m_keyText);
    m_keyBar.add_button("_Review…", Gtk::RESPONSE_OK);
    m_keyBar.signal_response().connect([this](int) {
        if (m_shown) reviewKey(m_shown);
    });
    m_keyBar.set_no_show_all(true);

    m_message.set_label("Message");
    m_message.get_style_context()->add_class("suggested-action");
    m_message.set_tooltip_text("The conversation with this node");
    m_message.signal_clicked().connect([this] {
        if (!m_shown) return;
        if (m_shownArchived) confirmRestore(m_shown);
        else corehost::openDirect(m_shown);
    });
    m_favorite.signal_clicked().connect([this] {
        const auto it = m_nodes.find(m_shown);
        if (it != m_nodes.end()) corehost::setFavorite(m_shown, !it->second.info.favorite);
    });
    m_more.set_image_from_icon_name("view-more-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_more.set_tooltip_text("More");
    m_more.signal_clicked().connect([this] {
        if (m_shown && buildMenu(m_shown)) {
            m_menu->popup_at_widget(&m_more, Gdk::GRAVITY_SOUTH_EAST, Gdk::GRAVITY_NORTH_EAST, nullptr);
        }
    });
    m_actions.set_margin_top(6);
    m_actions.pack_start(m_message, false, false);
    m_actions.pack_start(m_favorite, false, false);
    m_actions.pack_end(m_more, false, false);

    // Every field, known or not: a pane that grew and shrank with the node
    // picked would jump under the pointer (17_nodes_actions.inc).
    static const char *const kKeys[kFieldCount] = {
        "Last heard", "Heard via", "SNR", "Hops", "Channel", "Signed",
        "Latitude", "Longitude", "Altitude", "Distance",
        "Battery", "Voltage", "Channel use", "Air time",
        "Temperature", "Humidity", "Pressure"};
    static const Section kSections[kSectionCount] = {
        {kHeard, "Link"}, {kLatitude, "Position"}, {kBattery, "Device"}, {kTemperature, "Environment"}};
    layFields(m_grid, kKeys, m_keys, m_values, kFieldCount, kSections, m_sections, kSectionCount);
    m_keys[kChannelUse].set_tooltip_text("How busy it finds the channel");
    m_keys[kAirTime].set_tooltip_text("How much of the last hour it spent transmitting");
    buildArchiveDetails();

    m_detail.get_style_context()->add_class("cam-node-pane");
    m_detail.pack_start(m_titleBox, false, false);
    m_detail.pack_start(m_sub, false, false);
    m_detail.pack_start(m_keyBar, false, false);
    m_detail.pack_start(m_actions, false, false);
    m_detail.pack_start(m_grid, false, false);
    m_detail.pack_start(m_archiveGrid, false, false);
    m_detail.pack_start(m_archiveNote, false, false);

    m_detailStack.add(m_placeholder, "none");
    m_detailStack.add(m_detail, "node");
    m_detailScroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_detailScroll.set_size_request(kDetailWidth, -1);
    m_detailScroll.add(m_detailStack);
}

// What the archive kept of a node, in m_grid's place: the rest is what was
// heard of it on the list, which a record in a file cannot bring up to date
// (src/ui/17_nodes_actions.inc).
void NodeView::buildArchiveDetails() {
    static const char *const kKeys[kArchiveFieldCount] = {"Archived", "Last heard", "Public key",
                                                          "Latitude", "Longitude", "Altitude"};
    static const Section kSections[kArchiveSectionCount] = {{kArchivedAt, "Archive"}, {kArchiveLatitude, "Position"}};
    layFields(m_archiveGrid, kKeys, m_archiveKeys, m_archiveValues, kArchiveFieldCount, kSections, m_archiveSections,
              kArchiveSectionCount);
    m_archiveGrid.show_all();
    m_archiveGrid.set_no_show_all(true);
    m_archiveGrid.hide();
    m_archiveNote.set_text("Not on the node list. Restore it to message, favorite or trace it.");
    m_archiveNote.get_style_context()->add_class("cam-dim");
    m_archiveNote.set_xalign(0.0f);
    m_archiveNote.set_line_wrap(true);
    m_archiveNote.set_margin_top(12);
    m_archiveNote.set_no_show_all(true);
}

int NodeView::sortDirection() {
    int column = 0;
    Gtk::SortType order = Gtk::SORT_ASCENDING;
    m_sort->get_sort_column_id(column, order);
    return order == Gtk::SORT_DESCENDING ? -1 : 1;
}

// `dir`: the sort's direction, which GTK applies to what this returns; a tie
// stays in the core's order either way.
int NodeView::byRank(const Gtk::TreeModel::iterator &a, const Gtk::TreeModel::iterator &b, int dir) {
    const int x = (*a)[m_cols.rank], y = (*b)[m_cols.rank];
    return (x < y ? -1 : x > y ? 1 : 0) * dir;
}

// The archived nodes come after the others, whichever way the table sorts,
// as the Nodes screen lists them; 0 when both are or neither is.
int NodeView::byArchived(const Gtk::TreeModel::iterator &a, const Gtk::TreeModel::iterator &b, int dir) {
    const bool x = (*a)[m_cols.archived], y = (*b)[m_cols.archived];
    return x == y ? 0 : (x ? 1 : -1) * dir;
}

// What is not known goes last, whichever way the column sorts.
int NodeView::compareKeys(const Gtk::TreeModel::iterator &a, const Gtk::TreeModel::iterator &b,
                          const Gtk::TreeModelColumn<double> &key) {
    const double x = (*a)[key], y = (*b)[key];
    const bool unknownX = isnan(x), unknownY = isnan(y);
    const int dir = sortDirection();
    if (const int c = byArchived(a, b, dir)) return c;
    if (unknownX != unknownY) return (unknownX ? 1 : -1) * dir;
    if (!unknownX && x != y) return x < y ? -1 : 1;
    return byRank(a, b, dir);
}

void NodeView::setNodes(const corehost::NodesChanged &ev) {
    const bool unitsChanged = ev.imperial != m_imperial;
    m_imperial = ev.imperial;
    // The core's clock to this one, for "5 min ago" as the minutes pass.
    const gint64 base = g_get_monotonic_time();
    auto heardAt = [&ev, base](uint32_t heardMs) -> gint64 {
        if (!heardMs) return 0;
        return std::max<gint64>(1, base - (gint64)(uint32_t)(ev.nowMs - heardMs) * 1000);
    };
    // The first list goes into a store of its own, with the filter and sort
    // built over it once it is full, rather than through them row by row.
    // (Not by unsetting the table's model: a filter nobody looks at does not
    // pass on changes, so each row would stay where its empty self sorted.)
    const bool bulk = m_nodes.empty() && m_archived.empty() && (!ev.nodes.empty() || !ev.archived.empty());
    if (bulk) m_store = Gtk::ListStore::create(m_cols);
    // The details once, below: as each picked row goes, the table picks the
    // next, and an archived node's would ask the core for its record.
    m_selectionChanged.block();
    // An archived node restored, or heard again, gets a row on the list; if
    // it was picked, the pick goes with it.
    const uint32_t picked = selectedId();
    const bool pickedArchived = picked && m_archived.count(picked);
    std::set<uint32_t> listed;
    for (size_t i = 0; i < ev.nodes.size(); i++) {
        const NodeInfo &info = ev.nodes[i];
        const uint32_t id = info.name.id;
        listed.insert(id);
        const auto it = m_nodes.find(id);
        if (it == m_nodes.end()) {
            Node node;
            node.info = info;
            node.rank = (int)i;
            node.heardMono = heardAt(info.heardMs);
            node.row = m_store->append();
            fillRow(m_nodes.emplace(id, std::move(node)).first->second);
            continue;
        }
        Node &node = it->second;
        if (node.info == info && node.rank == (int)i && !unitsChanged) continue;
        if (node.info.heardMs != info.heardMs) node.heardMono = heardAt(info.heardMs);
        node.info = info;
        node.rank = (int)i;
        fillRow(node);
    }
    for (auto it = m_nodes.begin(); it != m_nodes.end();) {
        if (listed.count(it->first)) {
            ++it;
            continue;
        }
        const Gtk::TreeModel::iterator row = it->second.row;
        it = m_nodes.erase(it);
        m_store->erase(row);
    }
    std::set<uint32_t> archived;
    for (size_t i = 0; i < ev.archived.size(); i++) {
        const corehost::ArchivedNodeInfo &info = ev.archived[i];
        const uint32_t id = info.name.id;
        archived.insert(id);
        const auto it = m_archived.find(id);
        if (it == m_archived.end()) {
            Archived a;
            a.info = info;
            a.rank = (int)i;
            a.row = m_store->append();
            fillArchivedRow(m_archived.emplace(id, std::move(a)).first->second);
            continue;
        }
        Archived &a = it->second;
        if (a.info == info && a.rank == (int)i) continue;
        // Archived again since: what was read of the record is of the last.
        if (!(a.info == info)) {
            m_archiveDetails.erase(id);
            m_archiveAsked.erase(id);
        }
        a.info = info;
        a.rank = (int)i;
        fillArchivedRow(a);
    }
    for (auto it = m_archived.begin(); it != m_archived.end();) {
        if (archived.count(it->first)) {
            ++it;
            continue;
        }
        m_archiveDetails.erase(it->first);
        m_archiveAsked.erase(it->first);
        const Gtk::TreeModel::iterator row = it->second.row;
        it = m_archived.erase(it);
        m_store->erase(row);
    }
    if (bulk) attachModels();
    // Its row went, and the table picked the next in its place.
    if (pickedArchived && m_nodes.count(picked)) selectNode(picked);
    m_haveNodes = true;
    m_selectionChanged.unblock();
    updateEmpty();
    showDetails();

    // A review of a key that no longer waits closes, as the Nodes screen's does
    // when another comes (src/ui/21_dm.inc): answered, it would be about a key
    // other than the one shown.
    if (m_review && m_review->get_visible()) {
        const auto it = m_nodes.find(m_reviewId);
        const bool waiting = it != m_nodes.end() && it->second.info.keyChanged;
        if (waiting && it->second.info.newKey == m_reviewKey) {
            showKeyReview(it->second.info);
        } else {
            m_review->hide();
            if (waiting) showStatus(nameOf(m_reviewId) + " offered another new key: review it again.", true);
        }
    }
}

void NodeView::fillRow(const Node &node) {
    const NodeInfo &n = node.info;
    const Gtk::TreeRow &row = *node.row;
    const std::string name = ui::displayName(n.name);
    const bool heard = n.heardMs != 0;
    put(row, m_cols.id, (guint)n.name.id);
    put(row, m_cols.rank, node.rank);
    put(row, m_cols.archived, false);
    put(row, m_cols.favorite, n.favorite);
    put(row, m_cols.keyChanged, n.keyChanged);
    put(row, m_cols.sensitive, !n.ignored);
    put(row, m_cols.chip, chipMarkup(n.name, n.ignored ? ui::kIgnoredColor : ui::nameColor(n.name.id, false)));
    put(row, m_cols.name, ui::validUtf8(name));
    put(row, m_cols.nameStyle, Pango::STYLE_NORMAL);
    put(row, m_cols.heard, Glib::ustring(ageText(node.heardMono, false)));
    put(row, m_cols.hops, Glib::ustring(heard && n.viaMqtt ? "MQTT" : hopsText(n)));
    put(row, m_cols.snr, Glib::ustring(heard && !n.viaMqtt ? fmt("%.1f dB", n.snr) : kUnknown));
    put(row, m_cols.distance, Glib::ustring(distanceText(n.distanceM)));
    put(row, m_cols.battery, Glib::ustring(batteryText(n)));
    put(row, m_cols.nameKey, nameKeyOf(n.name));
    put(row, m_cols.search, searchTextOf(n.name));
    put(row, m_cols.heardKey, node.heardMono ? -(double)node.heardMono : NAN);
    // Over MQTT: after any number of hops over the air.
    put(row, m_cols.hopsKey, heard && n.viaMqtt ? 1000.0 : n.hops >= 0 ? (double)n.hops : NAN);
    put(row, m_cols.snrKey, heard && !n.viaMqtt ? (double)n.snr : NAN);
    put(row, m_cols.distanceKey, n.distanceM >= 0 ? (double)n.distanceM : NAN);
    put(row, m_cols.batteryKey, n.hasDevice && n.battery > 0 ? (double)n.battery : NAN);
}

// Dimmed, its name in italics, and only its names and when it was last heard:
// the rest of a row is what is heard of a node on the list.
void NodeView::fillArchivedRow(const Archived &a) {
    const corehost::ArchivedNodeInfo &n = a.info;
    const Gtk::TreeRow &row = *a.row;
    const Glib::ustring unknown(kUnknown);
    put(row, m_cols.id, (guint)n.name.id);
    put(row, m_cols.rank, a.rank);
    put(row, m_cols.archived, true);
    put(row, m_cols.favorite, false);
    put(row, m_cols.keyChanged, false);
    put(row, m_cols.sensitive, false);
    put(row, m_cols.chip, chipMarkup(n.name, ui::kIgnoredColor));
    put(row, m_cols.name, ui::validUtf8(ui::displayName(n.name)));
    put(row, m_cols.nameStyle, Pango::STYLE_ITALIC);
    put(row, m_cols.heard, Glib::ustring(archivedAge(n.heardEpoch)));
    for (const Gtk::TreeModelColumn<Glib::ustring> *text :
         {&m_cols.hops, &m_cols.snr, &m_cols.distance, &m_cols.battery}) {
        put(row, *text, unknown);
    }
    put(row, m_cols.nameKey, nameKeyOf(n.name));
    put(row, m_cols.search, searchTextOf(n.name));
    put(row, m_cols.heardKey, n.heardEpoch ? -(double)n.heardEpoch : NAN);
    for (const Gtk::TreeModelColumn<double> *key :
         {&m_cols.hopsKey, &m_cols.snrKey, &m_cols.distanceKey, &m_cols.batteryKey}) {
        put(row, *key, NAN);
    }
}

bool NodeView::updateAges() {
    for (const auto &entry : m_nodes) {
        const Node &node = entry.second;
        if (node.heardMono) put(*node.row, m_cols.heard, Glib::ustring(ageText(node.heardMono, false)));
    }
    for (const auto &entry : m_archived) {
        const Archived &a = entry.second;
        if (a.info.heardEpoch) put(*a.row, m_cols.heard, Glib::ustring(archivedAge(a.info.heardEpoch)));
    }
    if (m_shown) showDetails();
    return true;
}

void NodeView::updateEmpty() {
    const bool none = m_nodes.empty() && m_archived.empty();
    const bool hidden = !none && m_filter->children().empty();
    if (none) {
        // Nothing until the core's first list: it comes as the core starts.
        m_empty.set_text(m_haveNodes ? "No nodes heard yet." : "");
    } else if (hidden) {
        m_empty.set_text(ui::validUtf8("No nodes match “" + m_search.get_text().raw() + "”."));
    }
    m_tableStack.set_visible_child(none || hidden ? static_cast<Gtk::Widget &>(m_empty) : m_tableScroll);
}

uint32_t NodeView::selectedId() {
    const auto it = m_tree.get_selection()->get_selected();
    return it ? (guint)(*it)[m_cols.id] : 0;
}

std::string NodeView::nameOf(uint32_t id) const {
    if (const auto it = m_nodes.find(id); it != m_nodes.end()) return ui::displayName(it->second.info.name);
    if (const auto it = m_archived.find(id); it != m_archived.end()) return ui::displayName(it->second.info.name);
    return ui::nodeIdText(id);
}

// `sentence`: "5 minutes ago" for the details; else "5 min" for the table.
std::string NodeView::ageText(gint64 heardMono, bool sentence) const {
    if (!heardMono) return sentence ? "Not since Camillia started" : kUnknown;
    return agoText((g_get_monotonic_time() - heardMono) / G_USEC_PER_SEC, sentence);
}

std::string NodeView::distanceText(float metres) const {
    if (metres < 0) return kUnknown;
    if (m_imperial) {
        const double feet = metres * 3.28084;
        if (feet < 1000) return fmt("%.0f ft", feet);
        const double miles = metres / 1609.344;
        return miles < 10 ? fmt("%.1f mi", miles) : fmt("%.0f mi", miles);
    }
    if (metres < 1000) return fmt("%.0f m", metres);
    return metres < 10000 ? fmt("%.1f km", metres / 1000.0) : fmt("%.0f km", metres / 1000.0);
}

// Meshtastic sends 0 for an altitude it does not have.
std::string NodeView::altitudeText(int32_t metres) const {
    if (!metres) return kUnknown;
    return m_imperial ? fmt("%.0f ft", metres * 3.28084) : fmt("%d m", (int)metres);
}

void NodeView::setField(Field f, const std::string &value, const std::string &tip, bool alert) {
    Gtk::Label &label = m_values[f];
    const Glib::ustring text = ui::validUtf8(value);
    if (label.get_text() != text) label.set_text(text);
    if (label.get_tooltip_text() != tip) label.set_tooltip_text(tip);
    auto style = label.get_style_context();
    if (alert) style->add_class("cam-field-alert");
    else style->remove_class("cam-field-alert");
}

void NodeView::showDetails() {
    const auto sel = m_tree.get_selection()->get_selected();
    const uint32_t id = sel ? (guint)(*sel)[m_cols.id] : 0;
    const bool archived = sel && (*sel)[m_cols.archived];
    if (archived) {
        const auto a = m_archived.find(id);
        if (a != m_archived.end()) {
            showArchived(a->second);
            return;
        }
    }
    const auto it = archived ? m_nodes.end() : m_nodes.find(id);
    if (!id || it == m_nodes.end()) {
        m_shown = 0;
        m_detailStack.set_visible_child(m_placeholder);
        return;
    }
    m_shown = id;
    setPaneArchived(false);
    const Node &node = it->second;
    const NodeInfo &n = node.info;

    std::string sub = ui::nodeIdText(n.name.id);
    if (const std::string role = roleText(n.role); !role.empty()) sub += " · " + role;
    if (n.licensed == 1) sub += " · Licensed";
    if (n.ignored) sub += " · Ignored";
    // The light theme's shades, as in the sidebar: white reads on each.
    showTitle(n.name, n.ignored ? ui::kIgnoredColor : ui::nameColor(n.name.id, false), sub);
    m_keyBar.set_visible(n.keyChanged);
    const char *favoriteTip = n.favorite ? "Unfavorite" : "Favorite";
    if (m_favorite.get_tooltip_text() != favoriteTip) {
        m_favorite.set_image_from_icon_name(n.favorite ? "starred-symbolic" : "non-starred-symbolic",
                                            Gtk::ICON_SIZE_BUTTON);
        m_favorite.set_tooltip_text(favoriteTip);
    }

    const bool heard = n.heardMs != 0;
    setField(kHeard, ageText(node.heardMono, true),
             heard ? "" : "Camillia keeps when it heard a node only while it runs.");
    setField(kVia, heard ? (n.viaMqtt ? "MQTT" : "Radio") : kUnknown);
    setField(kSnr, heard && !n.viaMqtt ? fmt("%.1f dB", n.snr) : kUnknown);
    setField(kHops, hopsText(n));
    std::string channel = kUnknown;
    if (n.channel >= 0) {
        const auto ch = m_channelNames.find(n.channel);
        channel = ch != m_channelNames.end() && !ch->second.empty() ? ch->second : std::to_string(n.channel);
    }
    setField(kChannel, channel);
    // Not signed is the usual case: most of the mesh does not sign yet.
    if (n.keyChanged) {
        setField(kSigned, "Key changed", "It is advertising a public key other than the one held for it.", true);
    } else if (n.signer) {
        setField(kSigned, "Yes", "A message it signed checked out against its key.");
    } else if (n.hasKey) {
        setField(kSigned, "Not seen yet", "Its key is known; no signed message from it has been checked yet.");
    } else {
        setField(kSigned, "No key", "Its public key has not been heard yet.");
    }

    if (n.hasPosition) {
        setField(kLatitude, fmt("%.5f", n.latI / 1e7));
        setField(kLongitude, fmt("%.5f", n.lonI / 1e7));
        setField(kAltitude, altitudeText(n.alt));
        setField(kDistance, distanceText(n.distanceM),
                 n.distanceM < 0 ? "How far needs this device's position: a GPS fix, or one set in the settings." : "");
    } else {
        for (Field f : {kLatitude, kLongitude, kAltitude, kDistance}) setField(f, kUnknown);
    }

    if (n.hasDevice) {
        setField(kBattery, batteryText(n), n.battery > 100 ? "On external power" : "");
        setField(kVoltage, n.voltage > 0 ? fmt("%.2f V", n.voltage) : kUnknown);
        setField(kChannelUse, fmt("%.1f%%", n.chUtil));
        setField(kAirTime, fmt("%.1f%%", n.airUtil));
    } else {
        for (Field f : {kBattery, kVoltage, kChannelUse, kAirTime}) setField(f, kUnknown);
    }

    if (n.hasEnvironment) {
        setField(kTemperature, m_imperial ? fmt("%.1f °F", n.temperatureC * 9.0 / 5.0 + 32.0)
                                          : fmt("%.1f °C", n.temperatureC));
        setField(kHumidity, n.humidityPct > 0 ? fmt("%.0f%%", n.humidityPct) : kUnknown);
        setField(kPressure, n.pressureHpa <= 0 ? kUnknown
                            : m_imperial      ? fmt("%.2f inHg", n.pressureHpa * 0.0295299831)
                                              : fmt("%.1f hPa", n.pressureHpa));
    } else {
        for (Field f : {kTemperature, kHumidity, kPressure}) setField(f, kUnknown);
    }

    m_detailStack.set_visible_child(m_detail);
}

void NodeView::showTitle(const corehost::NodeName &n, const std::string &color, const std::string &sub) {
    const Glib::ustring chip = ui::validUtf8(ui::chipText(n));
    if (m_chip.get_text() != chip) m_chip.set_text(chip);
    if (color != m_chipColor) {
        m_chipColor = color;
        try {
            m_chipCss->load_from_data("label { background-color: " + color + "; }");
        } catch (const Glib::Error &) {
        }
    }
    const Glib::ustring name = ui::validUtf8(ui::displayName(n));
    if (m_name.get_text() != name) m_name.set_text(name);
    if (m_sub.get_text() != sub) m_sub.set_text(sub);
}

// An archived node has only Restore to do, and what the archive kept of it to
// show in place of what is heard of a node on the list.
void NodeView::setPaneArchived(bool archived) {
    m_shownArchived = archived;
    m_favorite.set_visible(!archived);
    m_more.set_visible(!archived);
    m_grid.set_visible(!archived);
    m_archiveGrid.set_visible(archived);
    m_archiveNote.set_visible(archived);
    if (archived) m_keyBar.hide();
    const char *label = archived ? "Restore…" : "Message";
    if (m_message.get_label() != label) {
        m_message.set_label(label);
        m_message.set_tooltip_text(archived ? "Put it back on the node list" : "The conversation with this node");
    }
}

// The Nodes screen's panel for an archived node (17_nodes_actions.inc): when
// it was archived and last heard, by the wall clock, and from its record, read
// once it is picked, its position and whether its key was kept.
void NodeView::showArchived(const Archived &a) {
    const corehost::ArchivedNodeInfo &n = a.info;
    const uint32_t id = n.name.id;
    m_shown = id;
    setPaneArchived(true);
    showTitle(n.name, ui::kIgnoredColor, ui::nodeIdText(id) + " · Archived");
    setArchiveField(kArchivedAt, whenText(n.archivedEpoch, n.archivedClock),
                    ui::validTime(n.archivedEpoch) ? whenTip(n.archivedEpoch, n.archivedClock)
                                                   : "The clock was not set when it was archived.");
    setArchiveField(kArchiveHeard, whenText(n.heardEpoch, n.heardClock),
                    ui::validTime(n.heardEpoch) ? whenTip(n.heardEpoch, n.heardClock)
                                                : "Not known: the clock was not set, or it was not heard.");
    static const ArchiveField kRecord[] = {kArchiveKey, kArchiveLatitude, kArchiveLongitude, kArchiveAltitude};
    const auto d = m_archiveDetails.find(id);
    if (d == m_archiveDetails.end()) {
        // Asked for once: an answer of "could not read it" stays until it is
        // archived again.
        if (m_archiveAsked.insert(id).second) corehost::loadArchived(id);
        for (ArchiveField f : kRecord) setArchiveField(f, kUnknown);
    } else if (!d->second.found) {
        for (ArchiveField f : kRecord) setArchiveField(f, kUnknown, "Its record in the archive could not be read.");
    } else {
        const corehost::ArchivedDetail &r = d->second;
        setArchiveField(kArchiveKey, r.hasKey ? "Preserved" : "None",
                        r.hasKey ? "Restored, it can be sent encrypted direct messages straight away."
                                 : "Its public key had not been heard when it was archived.");
        if (r.hasPosition) {
            setArchiveField(kArchiveLatitude, fmt("%.5f", r.latI / 1e7));
            setArchiveField(kArchiveLongitude, fmt("%.5f", r.lonI / 1e7));
            setArchiveField(kArchiveAltitude, altitudeText(r.alt));
        } else {
            for (ArchiveField f : {kArchiveLatitude, kArchiveLongitude, kArchiveAltitude}) {
                setArchiveField(f, kUnknown, "No position recorded");
            }
        }
    }
    m_detailStack.set_visible_child(m_detail);
}

void NodeView::setArchiveField(ArchiveField f, const std::string &value, const std::string &tip) {
    Gtk::Label &label = m_archiveValues[f];
    const Glib::ustring text = ui::validUtf8(value);
    if (label.get_text() != text) label.set_text(text);
    if (label.get_tooltip_text() != tip) label.set_tooltip_text(tip);
}

void NodeView::setArchivedDetail(const corehost::ArchivedDetail &d) {
    if (!m_archived.count(d.id)) return;
    m_archiveDetails[d.id] = d;
    if (m_shown == d.id && m_shownArchived) showDetails();
}

void NodeView::selectNode(uint32_t id) {
    Gtk::TreeModel::iterator row;
    if (const auto it = m_nodes.find(id); it != m_nodes.end()) row = it->second.row;
    else if (const auto a = m_archived.find(id); a != m_archived.end()) row = a->second.row;
    else return;
    const auto filtered = m_filter->convert_child_iter_to_iter(row);
    if (!filtered) return;
    const auto sorted = m_sort->convert_child_iter_to_iter(filtered);
    if (sorted) m_tree.set_cursor(m_sort->get_path(sorted));
}

void NodeView::setChannels(const std::vector<corehost::ChannelInfo> &channels) {
    m_channelNames.clear();
    for (const auto &c : channels) m_channelNames[c.index] = c.name;
    if (m_shown) showDetails();
}

void NodeView::focusSearch() {
    m_search.grab_focus();
}

void NodeView::focusTable() {
    if (m_tableStack.get_visible_child() == &m_tableScroll) m_tree.grab_focus();
    else m_search.grab_focus();
}

void NodeView::setNarrow(bool narrow) {
    if (narrow == m_narrow) return;
    m_narrow = narrow;
    if (narrow) {
        m_paned.remove(m_detailScroll);
        m_slideBox.pack_start(m_detailScroll, true, true);
    } else {
        showSlide(false);
        m_slide.hide();
        m_slideBox.remove(m_detailScroll);
        m_paned.pack2(m_detailScroll, false, false);
    }
    m_detailScroll.show();
}

void NodeView::showSlide(bool show) {
    if (show) {
        m_slide.show();
        m_slideBox.show_all();
        m_slide.set_reveal_child(true);
    } else if (m_slide.get_reveal_child()) {
        m_slide.set_reveal_child(false);
        m_tree.grab_focus();
    }
}

// The Nodes screen's actions (17_nodes_actions.inc) that need no screen of
// their own, and Locate, Line of Sight and Remote Admin, whose windows the
// main window keeps.
void NodeView::appendMessageItems(Gtk::Menu &menu, uint32_t id, bool inDirect) {
    const auto it = m_nodes.find(id);
    if (it == m_nodes.end()) return;
    auto add = [&menu](const char *label, std::function<void()> fn) {
        auto *item = Gtk::manage(new Gtk::MenuItem(label, true));
        item->signal_activate().connect(fn);
        menu.append(*item);
    };
    const bool ignored = it->second.info.ignored;
    add("_Traceroute", [this, id] { traceroute(id); });
    if (!inDirect) add("_Message", [id] { corehost::openDirect(id); });
    add("Request Node In_fo", [id] { corehost::requestNodeInfo(id); });
    add("Request _Position", [id] { corehost::requestPosition(id); });
    add(ignored ? "_Unignore" : "I_gnore", [id, ignored] { corehost::setIgnored(id, !ignored); });
}

bool NodeView::buildMenu(uint32_t id) {
    const auto it = m_nodes.find(id);
    const bool archived = it == m_nodes.end() && m_archived.count(id);
    if (it == m_nodes.end() && !archived) return false;
    m_menu = std::make_unique<Gtk::Menu>();
    m_menu->attach_to_widget(*this);
    auto add = [this](const char *label, std::function<void()> fn) {
        auto *item = Gtk::manage(new Gtk::MenuItem(label, true));
        item->signal_activate().connect(fn);
        m_menu->append(*item);
        return item;
    };
    // An archived node is no peer to message, favorite or trace until it is
    // back: the Nodes screen offers it Restore alone.
    if (archived) {
        add("_Restore…", [this, id] { confirmRestore(id); });
        m_menu->show_all();
        return true;
    }
    const bool favorite = it->second.info.favorite;
    const bool ignored = it->second.info.ignored;
    const corehost::NodeName &name = it->second.info.name;
    // First, as the Nodes screen opens the review before its actions.
    if (it->second.info.keyChanged) {
        add("Review _Key Change…", [this, id] { reviewKey(id); });
        m_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    }
    add("_Message", [id] { corehost::openDirect(id); });
    add(favorite ? "Un_favorite" : "_Favorite", [id, favorite] { corehost::setFavorite(id, !favorite); });
    add("Request Node _Info", [id] { corehost::requestNodeInfo(id); });
    add("Request _Position", [id] { corehost::requestPosition(id); });
    add("_Traceroute", [this, id] { traceroute(id); });
    // As the Nodes screen greys Locate: there is nothing to point at.
    add("L_ocate…", [this, id] { m_signalLocate.emit(id, nameOf(id)); })->set_sensitive(it->second.info.hasPosition);
    // As the Nodes screen greys LOS: the path needs both ends.
    add("_Line of Sight…", [this, id] { m_signalLineOfSight.emit(id, nameOf(id)); })
        ->set_sensitive(it->second.info.hasPosition && it->second.info.distanceM >= 0);
    add(ignored ? "_Unignore" : "I_gnore", [id, ignored] { corehost::setIgnored(id, !ignored); });
    // As the Nodes screen greys it: a node with no name of its own has nothing
    // to share.
    add("S_hare", [id] { corehost::shareNode(id); })
        ->set_sensitive(!name.longName.empty() || !name.shortName.empty());
    // Only on a node on the admin peer list that has not refused this one, and
    // left out, not greyed, on the rest, as the Nodes screen leaves it out:
    // most nodes take no administration from this one.
    if (it->second.info.adminPeer) add("Remote _Admin…", [id] { corehost::openAdmin(id); });
    m_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    add("_Delete…", [this, id] { confirmRemove(id); });
    m_menu->show_all();
    return true;
}

// Shift+F10 or the Menu key: under the node with the keyboard's focus.
void NodeView::popupMenuAtCursor() {
    Gtk::TreeModel::Path path;
    Gtk::TreeViewColumn *column = nullptr;
    m_tree.get_cursor(path, column);
    if (path.empty()) return;
    const auto it = m_sort->get_iter(path);
    if (!it || !buildMenu((*it)[m_cols.id])) return;
    m_tree.get_selection()->select(path);
    Gdk::Rectangle rect;
    m_tree.get_cell_area(path, *m_nameColumn, rect);
    m_menu->popup_at_rect(m_tree.get_bin_window(), rect, Gdk::GRAVITY_SOUTH_WEST, Gdk::GRAVITY_NORTH_WEST, nullptr);
}

// The Nodes screen's Delete; the conversation with the node stays.
void NodeView::confirmRemove(uint32_t id) {
    auto *window = dynamic_cast<Gtk::Window *>(get_toplevel());
    if (!window || m_nodes.find(id) == m_nodes.end()) return;
    m_confirm = std::make_unique<Gtk::MessageDialog>(*window, ui::validUtf8("Delete " + nameOf(id) + "?"), false,
                                                     Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_NONE, true);
    m_confirm->set_secondary_text("It will be removed from the node list, and listed again the next time it is heard.");
    m_confirm->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *remove = m_confirm->add_button("_Delete", Gtk::RESPONSE_ACCEPT)) {
        remove->get_style_context()->add_class("destructive-action");
    }
    m_confirm->set_default_response(Gtk::RESPONSE_CANCEL);
    m_confirm->signal_response().connect([this, id](int response) {
        m_confirm->hide();
        if (response == Gtk::RESPONSE_ACCEPT) corehost::removeNode(id);
    });
    m_confirm->show();
}

// The Nodes screen's Restore (src/ui/21_dm.inc).
void NodeView::confirmRestore(uint32_t id) {
    auto *window = dynamic_cast<Gtk::Window *>(get_toplevel());
    if (!window || !m_archived.count(id)) return;
    m_confirm = std::make_unique<Gtk::MessageDialog>(*window, ui::validUtf8("Restore " + nameOf(id) + "?"), false,
                                                     Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_NONE, true);
    m_confirm->set_secondary_text("It returns to the node list as it was archived, its position and key with it. "
                                  "If the list is full, the node heard longest ago that is not a favorite makes "
                                  "room for it, archived if Archive Dropped Nodes is on.");
    m_confirm->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *restore = m_confirm->add_button("_Restore", Gtk::RESPONSE_ACCEPT)) {
        restore->get_style_context()->add_class("suggested-action");
    }
    m_confirm->set_default_response(Gtk::RESPONSE_CANCEL);
    m_confirm->signal_response().connect([this, id](int response) {
        m_confirm->hide();
        if (response == Gtk::RESPONSE_ACCEPT) corehost::restoreNode(id);
    });
    m_confirm->show();
}

// The Nodes screen's Traceroute, its progress and then the path, in a dialog
// that one started since takes over.
void NodeView::traceroute(uint32_t id) {
    auto *window = dynamic_cast<Gtk::Window *>(get_toplevel());
    if (!window || m_nodes.find(id) == m_nodes.end()) return;
    if (!m_trace) {
        m_trace = std::make_unique<Gtk::MessageDialog>(*window, "", false, Gtk::MESSAGE_INFO, Gtk::BUTTONS_CLOSE);
        m_trace->signal_response().connect([this](int) {
            m_trace->hide();
            m_traceToken = 0;
        });
    }
    m_trace->set_message(ui::validUtf8("Traceroute to " + nameOf(id)));
    m_trace->set_secondary_text("Sending…");
    m_traceToken = corehost::traceroute(id);
    m_trace->present();
}

void NodeView::showTrace(const corehost::TraceUpdate &t) {
    using Stage = corehost::TraceUpdate::Stage;
    if (!m_trace || t.token != m_traceToken) return;
    const std::string by = hopText(t.by);
    std::string text;
    switch (t.stage) {
    case Stage::NoRadio:
        text = "Not sent: the radio is not running.";
        break;
    case Stage::Failed:
        text = "Not sent: the radio could not send it.";
        break;
    case Stage::Sent:
        text = "Sent; waiting for it to be acknowledged…";
        break;
    case Stage::Acked:
        text = "Acknowledged by " + by + "; waiting for the reply…";
        break;
    case Stage::Refused:
        text = by + " reported that it could not be delivered: " + t.error + ".";
        break;
    case Stage::Replied:
        text = by + (t.seconds ? " replied after " + secondsText(t.seconds) : " replied within a second") + ".";
        if (!t.towards.empty()) text += "\n\nThe way there:" + pathText(t.towards);
        if (!t.back.empty()) text += "\n\nThe way back:" + pathText(t.back);
        break;
    case Stage::TimedOut:
        text = (t.acked ? "Acknowledged, but no reply came in " : "No reply came in ") + secondsText(t.seconds) + ".";
        break;
    }
    m_trace->set_secondary_text(ui::validUtf8(text));
}

// Cancel, or closing it, leaves the change to decide later. Accept and Reject
// are about the key shown, and the core does neither once another has come.
void NodeView::reviewKey(uint32_t id) {
    auto *window = dynamic_cast<Gtk::Window *>(get_toplevel());
    const auto it = m_nodes.find(id);
    if (!window || it == m_nodes.end() || !it->second.info.keyChanged) return;
    const corehost::PublicKey key = it->second.info.newKey;
    m_reviewId = id;
    m_reviewKey = key;
    m_reviewText.clear();
    m_review = std::make_unique<Gtk::MessageDialog>(*window, "", false, Gtk::MESSAGE_WARNING, Gtk::BUTTONS_NONE, true);
    m_review->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    m_review->add_button("_Reject", Gtk::RESPONSE_REJECT);
    m_review->add_button("_Accept New Key", Gtk::RESPONSE_ACCEPT);
    m_review->set_default_response(Gtk::RESPONSE_CANCEL);
    m_review->signal_response().connect([this, id, key](int response) {
        m_review->hide();
        if (response == Gtk::RESPONSE_ACCEPT) corehost::acceptKey(id, key);
        if (response == Gtk::RESPONSE_REJECT) corehost::rejectKey(id, key);
    });
    showKeyReview(it->second.info);
    m_review->show();
}

void NodeView::showKeyReview(const NodeInfo &n) {
    const std::string title = ui::displayName(n.name) + " is advertising a new encryption key";
    std::string body = "Accept it only if you know its owner reset or reflashed the device. Until then, "
                       "messages still use the old key; Reject keeps it, and this new key is not raised "
                       "again until Camillia restarts.\n\nNew key: <tt>" + keyText(n.newKey) + "</tt>";
    if (n.hasKey) body += "\nOld key: <tt>" + keyText(n.key) + "</tt>";
    if (n.newKeySigned) {
        body += "\n\nIt came signed with the new key: its sender holds that key, which does not say who they are.";
    }
    if (title + '\n' + body == m_reviewText) return;
    m_reviewText = title + '\n' + body;
    m_review->set_message(ui::validUtf8(title));
    m_review->set_secondary_text(body, true);
}

void NodeView::showResult(const corehost::NodeActionResult &r) {
    using Action = NodeActionResult::Action;
    using Outcome = NodeActionResult::Outcome;
    const std::string name = nameOf(r.node);
    switch (r.outcome) {
    case Outcome::Done:
        if (r.action == Action::RequestInfo) showStatus("Asked " + name + " for its node info.", false);
        if (r.action == Action::RequestPosition) showStatus("Asked " + name + " for its position.", false);
        if (r.action == Action::Share) showStatus("Shared " + name + " with the nodes in range.", false);
        if (r.action == Action::AcceptKey) showStatus("Accepted the new key of " + name + ".", false);
        if (r.action == Action::RejectKey) {
            showStatus("Rejected the new key of " + name + ": it keeps the old one.", false);
        }
        if (r.action == Action::Restore) {
            showStatus("Restored " + name + " to the node list.", false);
            selectNode(r.node);
        }
        break;
    case Outcome::NoRadio:
        showStatus("Not sent: the radio is not running.", true);
        break;
    case Outcome::Full:
        if (r.action == Action::Restore) {
            showStatus("Could not restore " + name + ": every node on the list is a favorite, so there is no room. "
                       "Unfavorite one and try again.",
                       true);
        } else {
            showStatus(r.action == Action::Ignore ? "The ignore list is full: unignore a node first."
                                                  : "There is no room for another conversation: delete one first.",
                       true);
        }
        break;
    case Outcome::Failed:
        if (r.action == Action::Ignore) showStatus("Could not ignore " + name + ".", true);
        else if (r.action == Action::OpenDirect) showStatus("Could not start a conversation with " + name + ".", true);
        else if (r.action == Action::AcceptKey || r.action == Action::RejectKey)
            showStatus(name + " has no new key waiting any more.", true);
        else if (r.action == Action::Share) showStatus("Could not share " + name + ".", true);
        else if (r.action == Action::Restore)
            showStatus("Could not restore " + name + ": its record in the archive could not be read.", true);
        else showStatus("Could not send the request to " + name + ".", true);
        break;
    case Outcome::Stale:
        showStatus(name + " offered another new key: review it again.", true);
        break;
    case Outcome::TooSoon:
        showStatus("Just shared a node: try again in " + secondsText(r.seconds) + ".", true);
        break;
    }
}

// A note over the table: one that went well goes by itself; an error stays
// until closed. Off screen (a review from a conversation), the window's.
void NodeView::showStatus(const std::string &text, bool error) {
    if (!get_mapped()) {
        m_signalNote.emit(text, error);
        return;
    }
    m_statusTimer.disconnect();
    m_statusText.set_text(ui::validUtf8(text));
    m_status.set_message_type(error ? Gtk::MESSAGE_ERROR : Gtk::MESSAGE_INFO);
    m_status.show();
    if (!error) {
        m_statusTimer = Glib::signal_timeout().connect_seconds(
            [this] {
                m_status.hide();
                return false;
            },
            kStatusSeconds);
    }
}
