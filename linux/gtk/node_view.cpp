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

Glib::ustring chipMarkup(const NodeInfo &n) {
    const std::string color = n.ignored ? ui::kIgnoredColor : ui::nameColor(n.name.id, false);
    return "<span background=\"" + color + "\" foreground=\"#ffffff\" weight=\"bold\" size=\"small\"> " +
           Glib::Markup::escape_text(ui::validUtf8(ui::chipText(n.name))) + " </span>";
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

NodeView::NodeView() : Gtk::Paned(Gtk::ORIENTATION_HORIZONTAL) {
    buildTable();
    buildDetails();
    pack1(m_left, true, false);
    pack2(m_detailScroll, false, false);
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
    m_sort->set_sort_func(m_cols.rank, [this](const Iter &a, const Iter &b) { return byRank(a, b, 1); });
    m_sort->set_sort_func(m_cols.nameKey, [this](const Iter &a, const Iter &b) {
        const std::string x = (*a)[m_cols.nameKey], y = (*b)[m_cols.nameKey];
        const int dir = sortDirection();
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

    m_tree.get_selection()->signal_changed().connect(sigc::mem_fun(*this, &NodeView::showDetails));
    // A double-click or Enter: the conversation.
    m_tree.signal_row_activated().connect([this](const Gtk::TreeModel::Path &path, Gtk::TreeViewColumn *) {
        if (const auto it = m_sort->get_iter(path)) corehost::openDirect((*it)[m_cols.id]);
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
        if (m_shown) corehost::openDirect(m_shown);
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
    static const struct {
        Field       first;
        const char *title;
    } kSections[kSectionCount] = {{kHeard, "Link"}, {kLatitude, "Position"}, {kBattery, "Device"},
                                  {kTemperature, "Environment"}};
    m_grid.set_column_spacing(12);
    m_grid.set_row_spacing(4);
    int row = 0, section = 0;
    for (int f = 0; f < kFieldCount; f++) {
        if (section < kSectionCount && kSections[section].first == f) {
            Gtk::Label &title = m_sections[section];
            title.set_text(kSections[section].title);
            title.set_xalign(0.0f);
            title.get_style_context()->add_class("cam-field-section");
            m_grid.attach(title, 0, row++, 2, 1);
            section++;
        }
        m_keys[f].set_text(kKeys[f]);
        m_keys[f].set_xalign(0.0f);
        m_keys[f].set_valign(Gtk::ALIGN_START);
        m_keys[f].get_style_context()->add_class("cam-field-key");
        m_values[f].set_xalign(0.0f);
        m_values[f].set_hexpand(true);
        m_values[f].set_line_wrap(true);
        m_values[f].set_selectable(true);
        m_values[f].set_can_focus(false);
        m_grid.attach(m_keys[f], 0, row, 1, 1);
        m_grid.attach(m_values[f], 1, row, 1, 1);
        row++;
    }
    m_keys[kChannelUse].set_tooltip_text("How busy it finds the channel");
    m_keys[kAirTime].set_tooltip_text("How much of the last hour it spent transmitting");

    m_detail.get_style_context()->add_class("cam-node-pane");
    m_detail.pack_start(m_titleBox, false, false);
    m_detail.pack_start(m_sub, false, false);
    m_detail.pack_start(m_keyBar, false, false);
    m_detail.pack_start(m_actions, false, false);
    m_detail.pack_start(m_grid, false, false);

    m_detailStack.add(m_placeholder, "none");
    m_detailStack.add(m_detail, "node");
    m_detailScroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_detailScroll.set_size_request(kDetailWidth, -1);
    m_detailScroll.add(m_detailStack);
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

// What is not known goes last, whichever way the column sorts.
int NodeView::compareKeys(const Gtk::TreeModel::iterator &a, const Gtk::TreeModel::iterator &b,
                          const Gtk::TreeModelColumn<double> &key) {
    const double x = (*a)[key], y = (*b)[key];
    const bool unknownX = isnan(x), unknownY = isnan(y);
    const int dir = sortDirection();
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
    const bool bulk = m_nodes.empty() && !ev.nodes.empty();
    if (bulk) m_store = Gtk::ListStore::create(m_cols);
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
    if (bulk) attachModels();
    m_haveNodes = true;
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
    const std::string idText = ui::nodeIdText(n.name.id);
    const bool heard = n.heardMs != 0;
    put(row, m_cols.id, (guint)n.name.id);
    put(row, m_cols.rank, node.rank);
    put(row, m_cols.favorite, n.favorite);
    put(row, m_cols.keyChanged, n.keyChanged);
    put(row, m_cols.sensitive, !n.ignored);
    put(row, m_cols.chip, chipMarkup(n));
    put(row, m_cols.name, ui::validUtf8(name));
    put(row, m_cols.heard, Glib::ustring(ageText(node.heardMono, false)));
    put(row, m_cols.hops, Glib::ustring(heard && n.viaMqtt ? "MQTT" : hopsText(n)));
    put(row, m_cols.snr, Glib::ustring(heard && !n.viaMqtt ? fmt("%.1f dB", n.snr) : kUnknown));
    put(row, m_cols.distance, Glib::ustring(distanceText(n.distanceM)));
    put(row, m_cols.battery, Glib::ustring(batteryText(n)));

    std::string nameKey;
    if (!n.name.longName.empty() || !n.name.shortName.empty()) {
        gchar *key = g_utf8_collate_key(ui::validUtf8(name).casefold().c_str(), -1);
        nameKey = key;
        g_free(key);
    }
    put(row, m_cols.nameKey, nameKey);
    put(row, m_cols.search, ui::validUtf8(name + "\n" + n.name.shortName + "\n" + idText).casefold().raw());
    put(row, m_cols.heardKey, node.heardMono ? -(double)node.heardMono : NAN);
    // Over MQTT: after any number of hops over the air.
    put(row, m_cols.hopsKey, heard && n.viaMqtt ? 1000.0 : n.hops >= 0 ? (double)n.hops : NAN);
    put(row, m_cols.snrKey, heard && !n.viaMqtt ? (double)n.snr : NAN);
    put(row, m_cols.distanceKey, n.distanceM >= 0 ? (double)n.distanceM : NAN);
    put(row, m_cols.batteryKey, n.hasDevice && n.battery > 0 ? (double)n.battery : NAN);
}

bool NodeView::updateAges() {
    for (const auto &entry : m_nodes) {
        const Node &node = entry.second;
        if (node.heardMono) put(*node.row, m_cols.heard, Glib::ustring(ageText(node.heardMono, false)));
    }
    if (m_shown) showDetails();
    return true;
}

void NodeView::updateEmpty() {
    const bool none = m_nodes.empty();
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
    const auto it = m_nodes.find(id);
    return it != m_nodes.end() ? ui::displayName(it->second.info.name) : ui::nodeIdText(id);
}

// `sentence`: "5 minutes ago" for the details; else "5 min" for the table.
std::string NodeView::ageText(gint64 heardMono, bool sentence) const {
    if (!heardMono) return sentence ? "Not since Camillia started" : kUnknown;
    const gint64 s = std::max<gint64>(0, (g_get_monotonic_time() - heardMono) / G_USEC_PER_SEC);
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
    const uint32_t id = selectedId();
    const auto it = m_nodes.find(id);
    if (!id || it == m_nodes.end()) {
        m_shown = 0;
        m_detailStack.set_visible_child(m_placeholder);
        return;
    }
    m_shown = id;
    const Node &node = it->second;
    const NodeInfo &n = node.info;

    const Glib::ustring chip = ui::validUtf8(ui::chipText(n.name));
    if (m_chip.get_text() != chip) m_chip.set_text(chip);
    // The light theme's shades, as in the sidebar: white reads on each.
    const std::string color = n.ignored ? ui::kIgnoredColor : ui::nameColor(n.name.id, false);
    if (color != m_chipColor) {
        m_chipColor = color;
        try {
            m_chipCss->load_from_data("label { background-color: " + color + "; }");
        } catch (const Glib::Error &) {
        }
    }
    const Glib::ustring name = ui::validUtf8(ui::displayName(n.name));
    if (m_name.get_text() != name) m_name.set_text(name);
    std::string sub = ui::nodeIdText(n.name.id);
    if (const std::string role = roleText(n.role); !role.empty()) sub += " · " + role;
    if (n.licensed == 1) sub += " · Licensed";
    if (n.ignored) sub += " · Ignored";
    if (m_sub.get_text() != sub) m_sub.set_text(sub);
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
        // Meshtastic sends 0 for an altitude it does not have.
        setField(kAltitude, !n.alt ? kUnknown : m_imperial ? fmt("%.0f ft", n.alt * 3.28084) : fmt("%d m", (int)n.alt));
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

// The Nodes screen's actions (17_nodes_actions.inc) that need no screen of
// their own.
bool NodeView::buildMenu(uint32_t id) {
    const auto it = m_nodes.find(id);
    if (it == m_nodes.end()) return false;
    const bool favorite = it->second.info.favorite;
    const bool ignored = it->second.info.ignored;
    const corehost::NodeName &name = it->second.info.name;
    m_menu = std::make_unique<Gtk::Menu>();
    m_menu->attach_to_widget(*this);
    auto add = [this](const char *label, std::function<void()> fn) {
        auto *item = Gtk::manage(new Gtk::MenuItem(label, true));
        item->signal_activate().connect(fn);
        m_menu->append(*item);
        return item;
    };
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
    add(ignored ? "_Unignore" : "I_gnore", [id, ignored] { corehost::setIgnored(id, !ignored); });
    // As the Nodes screen greys it: a node with no name of its own has nothing
    // to share.
    add("S_hare", [id] { corehost::shareNode(id); })
        ->set_sensitive(!name.longName.empty() || !name.shortName.empty());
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
        break;
    case Outcome::NoRadio:
        showStatus("Not sent: the radio is not running.", true);
        break;
    case Outcome::Full:
        showStatus(r.action == Action::Ignore ? "The ignore list is full: unignore a node first."
                                              : "There is no room for another conversation: delete one first.",
                   true);
        break;
    case Outcome::Failed:
        if (r.action == Action::Ignore) showStatus("Could not ignore " + name + ".", true);
        else if (r.action == Action::OpenDirect) showStatus("Could not start a conversation with " + name + ".", true);
        else if (r.action == Action::AcceptKey || r.action == Action::RejectKey)
            showStatus(name + " has no new key waiting any more.", true);
        else if (r.action == Action::Share) showStatus("Could not share " + name + ".", true);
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
