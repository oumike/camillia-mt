// SPDX-License-Identifier: GPL-3.0-or-later
#include "node_picker.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/image.h>

#include <algorithm>

#include "ui_util.h"

namespace {

constexpr int kDefaultWidth = 420;
constexpr int kDefaultHeight = 480;

}  // namespace

// A node: its chip, its name, a star when it is a favourite, and its number
// when its name is not that. Dimmed when ignored, as in Nodes, and as there it
// can still be messaged.
class PickRow : public Gtk::ListBoxRow {
public:
    PickRow(const corehost::NodeInfo &n, const Glib::RefPtr<Gtk::CssProvider> &chipColor) : id(n.name.id) {
        const std::string name = ui::displayName(n.name);
        const std::string idText = ui::nodeIdText(id);
        key = ui::validUtf8(name + "\n" + n.name.shortName + "\n" + idText).casefold().raw();
        get_style_context()->add_class("cam-pick-row");
        m_chip.set_text(ui::validUtf8(ui::chipText(n.name)));
        m_chip.get_style_context()->add_class("cam-chip");
        m_chip.get_style_context()->add_provider(chipColor, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        m_chip.set_valign(Gtk::ALIGN_CENTER);
        m_name.set_text(ui::validUtf8(name));
        m_name.set_xalign(0.0f);
        m_name.set_ellipsize(Pango::ELLIPSIZE_END);
        m_box.pack_start(m_chip, false, false);
        m_box.pack_start(m_name, true, true);
        if (n.favorite) {
            m_star.set_from_icon_name("starred-symbolic", Gtk::ICON_SIZE_MENU);
            m_star.set_tooltip_text("Favorite");
            m_star.get_style_context()->add_class("cam-dim");
            m_box.pack_start(m_star, false, false);
        }
        if (name != idText) {
            m_id.set_text(idText);
            m_id.get_style_context()->add_class("cam-dim");
            m_box.pack_start(m_id, false, false);
        }
        if (n.ignored) {
            m_name.get_style_context()->add_class("cam-dim");
            set_tooltip_text("Ignored");
        }
        add(m_box);
    }

    const uint32_t id;
    std::string    key;   // what a search finds it by: its names and number, casefolded

private:
    Gtk::Box   m_box{Gtk::ORIENTATION_HORIZONTAL, 6};
    Gtk::Label m_chip;
    Gtk::Label m_name;
    Gtk::Image m_star;
    Gtk::Label m_id;
};

NodePicker::NodePicker(Gtk::Window &parent)
    : Gtk::Dialog("New Conversation", parent, Gtk::DIALOG_MODAL | Gtk::DIALOG_USE_HEADER_BAR) {
    add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *message = add_button("_Message", Gtk::RESPONSE_ACCEPT)) {
        message->get_style_context()->add_class("suggested-action");
    }
    set_default_response(Gtk::RESPONSE_ACCEPT);
    set_response_sensitive(Gtk::RESPONSE_ACCEPT, false);

    int width = kDefaultWidth, height = kDefaultHeight;
    if (auto display = Gdk::Display::get_default()) {
        auto monitor = display->get_primary_monitor();
        if (!monitor && display->get_n_monitors() > 0) monitor = display->get_monitor(0);
        if (monitor) {
            Gdk::Rectangle area;
            monitor->get_workarea(area);
            width = std::min(width, area.get_width() * 9 / 10);
            height = std::min(height, area.get_height() * 3 / 4);
        }
    }
    set_default_size(width, height);

    m_search.set_placeholder_text("Search nodes");
    m_search.set_tooltip_text("Name, short name or number");
    m_search.get_style_context()->add_class("cam-pick-search");
    m_search.signal_search_changed().connect(sigc::mem_fun(*this, &NodePicker::onSearch));
    // Enter: the node selected, the first match unless another was picked. The
    // search waits a moment after a key; Enter does not.
    m_search.signal_activate().connect([this] {
        onSearch();
        if (selectedId()) response(Gtk::RESPONSE_ACCEPT);
    });
    // Escape: the search cleared, then the dialog closed.
    m_search.signal_stop_search().connect([this] {
        if (m_search.get_text().empty()) response(Gtk::RESPONSE_CANCEL);
        else m_search.set_text("");
    });
    // Down: into the list, at the node selected.
    m_search.signal_key_press_event().connect(
        [this](GdkEventKey *e) {
            if (e->state & gtk_accelerator_get_default_mod_mask()) return false;
            if (e->keyval != GDK_KEY_Down && e->keyval != GDK_KEY_KP_Down) return false;
            return m_list.child_focus(Gtk::DIR_DOWN);
        },
        false);

    m_list.set_selection_mode(Gtk::SELECTION_SINGLE);
    // A click picks, a double-click or Enter opens.
    m_list.set_activate_on_single_click(false);
    m_list.set_filter_func([this](Gtk::ListBoxRow *row) {
        const auto *r = dynamic_cast<PickRow *>(row);
        return r && matches(*r);
    });
    m_list.signal_row_selected().connect(
        [this](Gtk::ListBoxRow *) { set_response_sensitive(Gtk::RESPONSE_ACCEPT, selectedId() != 0); });
    m_list.signal_row_activated().connect([this](Gtk::ListBoxRow *) {
        if (selectedId()) response(Gtk::RESPONSE_ACCEPT);
    });
    m_list.signal_key_press_event().connect(
        [this](GdkEventKey *e) {
            // Escape: the search cleared first, as in the search box, and back
            // to it; then the dialog's, closed.
            if (e->keyval == GDK_KEY_Escape) {
                if (m_search.get_text().empty()) return false;
                m_search.set_text("");
                m_search.grab_focus_without_selecting();
                return true;
            }
            // Up from the first row: back to the search. Down from the last
            // stays, as the list does.
            const bool plain = !(e->state & gtk_accelerator_get_default_mod_mask());
            if (plain && (e->keyval == GDK_KEY_Up || e->keyval == GDK_KEY_KP_Up)) {
                const PickRow *first = firstMatch();
                if (first && m_list.get_focus_child() == first) {
                    m_search.grab_focus_without_selecting();
                    return true;
                }
            }
            // Typing in the list searches it.
            if (m_search.handle_event(e)) {
                m_search.grab_focus_without_selecting();
                return true;
            }
            return false;
        },
        false);

    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.add(m_list);
    m_empty.get_style_context()->add_class("cam-dim");
    m_empty.get_style_context()->add_class("cam-pick-empty");
    m_empty.set_line_wrap(true);
    m_empty.set_justify(Gtk::JUSTIFY_CENTER);
    m_stack.add(m_scroll, "list");
    m_stack.add(m_empty, "empty");
    m_stack.set_vexpand(true);

    Gtk::Box *area = get_content_area();
    area->set_border_width(0);
    area->pack_start(m_search, false, false);
    area->pack_start(m_separator, false, false);
    area->pack_start(m_stack, true, true);
    m_search.show();
    m_separator.show();
    m_stack.show_all();
    updateEmpty();
    m_search.grab_focus();

    // Closed, it is only hidden: its owner drops it.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
}

NodePicker::~NodePicker() {
    m_rows.clear();
}

void NodePicker::setNodes(const std::vector<corehost::NodeInfo> &nodes) {
    if (m_listed) return;
    m_listed = true;
    // In the core's order, as the LVGL picker lists them: favourites, then the
    // named, each by when last heard.
    for (const corehost::NodeInfo &n : nodes) {
        const std::string color = n.ignored ? ui::kIgnoredColor : ui::nameColor(n.name.id, false);
        auto row = std::make_unique<PickRow>(n, chipCss(color));
        row->show_all();
        m_list.add(*row);
        m_rows.push_back(std::move(row));
    }
    selectFirst();
    updateEmpty();
}

uint32_t NodePicker::selectedId() {
    const auto *row = dynamic_cast<PickRow *>(m_list.get_selected_row());
    return row && matches(*row) ? row->id : 0;
}

bool NodePicker::matches(const PickRow &row) const {
    return m_query.empty() || row.key.find(m_query) != std::string::npos;
}

void NodePicker::onSearch() {
    std::string q = m_search.get_text().casefold().raw();
    const size_t first = q.find_first_not_of(" \t");
    q = first == std::string::npos ? std::string() : q.substr(first, q.find_last_not_of(" \t") - first + 1);
    if (q == m_query) return;
    m_query = q;
    m_list.invalidate_filter();
    selectFirst();
    updateEmpty();
}

PickRow *NodePicker::firstMatch() {
    for (const auto &row : m_rows) {
        if (matches(*row)) return row.get();
    }
    return nullptr;
}

void NodePicker::selectFirst() {
    if (PickRow *first = firstMatch()) {
        m_list.select_row(*first);
        m_scroll.get_vadjustment()->set_value(0);
    } else {
        m_list.unselect_all();
    }
}

void NodePicker::updateEmpty() {
    const bool any = std::any_of(m_rows.begin(), m_rows.end(), [this](const auto &row) { return matches(*row); });
    if (!any) {
        // Nothing until the core's first list: it comes as the core starts.
        if (!m_listed) m_empty.set_text("");
        else if (m_rows.empty()) m_empty.set_text("No nodes heard yet.");
        else m_empty.set_text(ui::validUtf8("No nodes match “" + m_search.get_text().raw() + "”."));
    }
    m_stack.set_visible_child(any ? static_cast<Gtk::Widget &>(m_scroll) : m_empty);
}

Glib::RefPtr<Gtk::CssProvider> NodePicker::chipCss(const std::string &color) {
    Glib::RefPtr<Gtk::CssProvider> &css = m_chipCss[color];
    if (!css) {
        css = Gtk::CssProvider::create();
        try {
            css->load_from_data("label { background-color: " + color + "; }");
        } catch (const Glib::Error &) {
        }
    }
    return css;
}
