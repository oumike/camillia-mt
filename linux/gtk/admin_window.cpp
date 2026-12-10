// SPDX-License-Identifier: GPL-3.0-or-later
#include "admin_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <glib.h>
#include <pangomm/layout.h>

#include <algorithm>
#include <string>
#include <vector>

#include "ui_util.h"

namespace {

using corehost::AdminLine;
using corehost::AdminUpdate;

// The session's longest line, which it cuts what is typed to
// (src/admin_client.h's kLineLen, less its end).
constexpr int kLineMax = 79;
// The device's: the last eight lines typed.
constexpr size_t kHistory = 8;
// The transcript, in characters of its font: the session's lines whole.
constexpr int kColumns = 84;
constexpr int kRows = 24;
constexpr int kMargin = 8;   // around the transcript's text
// A wrapped line goes on this many characters further in than it starts, as
// on the device; a line's own leading spaces count at most this many.
constexpr int kHang = 2;
constexpr int kMaxLead = 16;

// The device's colours, a line's kind's (adminLineColor), and the web config's
// for output, on the device's dark panel (the style sheet's).
const char *const kKindColors[] = {"#8fb8ff", "#a7c7ff", "#8ef2b8", "#ff9f9f", "#e8e8e8"};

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

std::string trimmed(const std::string &s) {
    const size_t start = s.find_first_not_of(" \t");
    if (start == std::string::npos) return {};
    return s.substr(start, s.find_last_not_of(" \t") - start + 1);
}

bool sameLines(const std::vector<AdminLine> &a, const std::vector<AdminLine> &b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const AdminLine &x, const AdminLine &y) {
        return x.kind == y.kind && x.text == y.text;
    });
}

// The route a command takes: Auto's is RF when the node was heard on it
// lately, else MQTT.
const char *transportText(AdminUpdate::Transport t) {
    switch (t) {
    case AdminUpdate::Transport::Rf: return "RF";
    case AdminUpdate::Transport::Mqtt: return "MQTT";
    case AdminUpdate::Transport::Auto: break;
    }
    return "RF or MQTT";
}

}  // namespace

AdminWindow::AdminWindow(Gtk::Window &parent) {
    set_title("Remote Admin");
    set_transient_for(parent);
    m_header.set_title("Remote Admin");
    m_header.set_show_close_button(true);
    m_helpButton.set_label("Help");
    m_helpButton.set_tooltip_text("The commands (F1)");
    m_helpButton.set_can_focus(false);
    m_helpButton.signal_toggled().connect([this] { showHelp(m_helpButton.get_active()); });
    m_header.pack_end(m_helpButton);
    m_spinner.set_tooltip_text("Waiting for the node to answer");
    m_header.pack_end(m_spinner);
    set_titlebar(m_header);

    auto buffer = m_log.get_buffer();
    for (int k = 0; k < 5; k++) {
        m_tags[k] = buffer->create_tag();
        m_tags[k]->property_foreground() = kKindColors[k];
    }
    m_end = buffer->create_mark(buffer->end(), false);
    m_log.set_editable(false);
    m_log.set_cursor_visible(false);
    m_log.set_wrap_mode(Gtk::WRAP_WORD_CHAR);
    m_log.set_monospace(true);
    m_log.set_top_margin(kMargin);
    m_log.set_bottom_margin(kMargin);
    m_log.set_right_margin(kMargin);
    m_log.get_style_context()->add_class("cam-admin-log");
    m_log.signal_style_updated().connect(sigc::mem_fun(*this, &AdminWindow::measure));
    // Not NEVER across: the transcript would ask for the width of its widest
    // line as last wrapped, and the window shrink a line's reflow at a time.
    // Wrapped at any character, it never needs the bar.
    m_scroll.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    m_scroll.set_shadow_type(Gtk::SHADOW_IN);
    m_scroll.add(m_log);

    m_entry.set_max_length(kLineMax);
    m_entry.get_style_context()->add_class("cam-admin-entry");
    m_entry.signal_activate().connect(sigc::mem_fun(*this, &AdminWindow::send));

    m_terminal.get_style_context()->add_class("cam-admin-page");
    m_terminal.pack_start(m_scroll, true, true);
    m_terminal.pack_start(m_entry, false, false);

    m_helpTitle.set_text("Commands");
    m_helpTitle.set_xalign(0.0f);
    m_helpTitle.get_style_context()->add_class("cam-admin-help-title");
    m_help.set_xalign(0.0f);
    m_help.set_yalign(0.0f);
    m_help.set_selectable(true);
    m_help.set_can_focus(false);
    m_help.get_style_context()->add_class("cam-admin-help");
    m_helpScroll.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    m_helpScroll.set_propagate_natural_width(true);
    m_helpScroll.add(m_help);
    m_helpPanel.get_style_context()->add_class("cam-admin-help-panel");
    m_helpPanel.pack_start(m_helpTitle, false, false);
    m_helpPanel.pack_start(m_helpScroll, true, true);

    m_body.pack_start(m_terminal, true, true);
    m_body.pack_start(m_helpPanel, false, false);
    add(m_body);

    // Closed, it is only hidden: the session is the core's.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    signal_key_press_event().connect(sigc::mem_fun(*this, &AdminWindow::onKey), false);

    measure();
    int width = m_charWidth * kColumns + 3 * kMargin + 40;
    int height = m_lineHeight * kRows + 2 * kMargin + 60;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        height = std::min(height, area.get_height() * 3 / 4);
    }
    set_default_size(width, height);
    show_all_children();
    m_spinner.hide();
    m_helpPanel.hide();
    for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{&m_spinner, &m_helpPanel}) w->set_no_show_all(true);
}

void AdminWindow::setUpdate(const corehost::AdminUpdate &u) {
    m_open = u.open;
    std::string subtitle = ui::displayName(u.node) + " \u00b7 ";
    if (!u.open) {
        subtitle += "Closed";
    } else {
        subtitle += transportText(u.transport);
        if (u.confirm) subtitle += " \u00b7 Confirm?";
    }
    m_header.set_subtitle(ui::validUtf8(subtitle));
    if (u.busy) {
        m_spinner.show();
        m_spinner.start();
    } else {
        m_spinner.stop();
        m_spinner.hide();
    }

    // The web config's hints.
    m_entry.set_sensitive(u.open);
    m_entry.set_placeholder_text(!u.open     ? "session closed"
                                 : u.confirm ? "type confirm"
                                 : u.busy    ? "waiting\u2026"
                                             : "help");
    if (u.confirm) m_entry.get_style_context()->add_class("warning");
    else m_entry.get_style_context()->remove_class("warning");

    if (!u.help.empty()) {
        std::string text;
        for (const std::string &line : u.help) text += (text.empty() ? "" : "\n") + line;
        m_help.set_text(ui::validUtf8(text));
    }
    // Only on a change: an update with the same lines keeps the transcript
    // where it was scrolled to.
    if (!sameLines(u.lines, m_lines)) {
        m_lines = u.lines;
        paint();
    }
    if (u.opened) {
        present();
        m_entry.grab_focus_without_selecting();
        m_log.scroll_to(m_end);
    }
    if (u.exited) hide();
}

// Whole, as the device repaints it: the session keeps its last 40 lines, so
// once it is full every line moves up one.
void AdminWindow::paint() {
    auto buffer = m_log.get_buffer();
    buffer->set_text("");
    for (size_t i = 0; i < m_lines.size(); i++) {
        Glib::ustring text = ui::validUtf8(m_lines[i].text);
        const size_t lead = text.find_first_not_of(' ');
        if (i + 1 < m_lines.size()) text += "\n";
        const int kind = std::clamp((int)m_lines[i].kind, 0, 4);
        buffer->insert_with_tags(buffer->end(), text,
                                 {m_tags[kind], indentTag(lead == Glib::ustring::npos ? 0 : (int)lead)});
    }
    buffer->move_mark(m_end, buffer->end());
    m_log.scroll_to(m_end);
}

// A wrapped line goes on two characters in, as on the device, so it reads as
// one line and the next line as the next; two in from where its text starts,
// so a reply's indented `key: value` wraps under its value, not as a key of
// its own. A negative indent is Pango's hanging one: the first line at the
// margin, the rest that far in.
Glib::RefPtr<Gtk::TextTag> AdminWindow::indentTag(int lead) {
    lead = std::min(lead, kMaxLead);
    auto &tag = m_indentTags[lead];
    if (!tag) {
        tag = m_log.get_buffer()->create_tag();
        tag->property_indent() = -(lead + kHang) * m_charWidth;
    }
    return tag;
}

void AdminWindow::measure() {
    auto layout = m_log.create_pango_layout("00");
    int width = 0, height = 0;
    layout->get_pixel_size(width, height);
    if (width > 0) m_charWidth = width / 2;
    if (height > 0) m_lineHeight = height;
    m_log.set_left_margin(kMargin);
    for (auto &[lead, tag] : m_indentTags) tag->property_indent() = -(lead + kHang) * m_charWidth;
}

void AdminWindow::send() {
    if (!m_open) return;
    const std::string line = m_entry.get_text();
    const std::string bare = trimmed(line);
    m_entry.set_text("");
    m_historyPos = -1;
    m_draft.clear();
    if (bare.empty()) return;
    // The device's: newest first, a line typed again not kept twice in a row.
    if (m_history.empty() || m_history.front() != line) {
        m_history.insert(m_history.begin(), line);
        if (m_history.size() > kHistory) m_history.pop_back();
    }
    // A bare help shows the commands beside the transcript, as the web
    // config's does, rather than fill 23 of its 40 lines; help with a command
    // is one line, and goes to the session.
    if (bare == "help") {
        showHelp(true);
        return;
    }
    corehost::sendAdmin(line);
}

void AdminWindow::recall(int delta) {
    if (m_history.empty()) return;
    const int pos = std::clamp(m_historyPos + delta, -1, (int)m_history.size() - 1);
    if (pos == m_historyPos) return;
    if (m_historyPos < 0) m_draft = m_entry.get_text();
    m_historyPos = pos;
    m_entry.set_text(pos < 0 ? m_draft : m_history[pos]);
    m_entry.set_position(-1);
}

// The window grows by the panel's width, where the screen has room, and gives
// it back when it hides.
void AdminWindow::showHelp(bool show) {
    if (show != m_helpButton.get_active()) {
        m_helpButton.set_active(show);   // its toggled() comes back here
        return;
    }
    if (show == m_helpPanel.get_visible()) return;
    int width = 0, height = 0;
    get_size(width, height);
    if (show) {
        m_helpPanel.show();
        int minimum = 0, natural = 0;
        m_helpPanel.get_preferred_width(minimum, natural);
        int grow = is_maximized() ? 0 : natural;
        Gdk::Rectangle area;
        if (grow && workArea(area)) grow = std::min(grow, area.get_width() * 19 / 20 - width);
        m_helpGrew = std::max(grow, 0);
        if (m_helpGrew) resize(width + m_helpGrew, height);
    } else {
        m_helpPanel.hide();
        if (m_helpGrew && !is_maximized()) resize(std::max(width - m_helpGrew, 1), height);
        m_helpGrew = 0;
    }
}

bool AdminWindow::onKey(GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    const bool inEntry = m_entry.has_focus();
    if (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W)) {
        hide();
        return true;
    }
    if (e->keyval == GDK_KEY_Escape && mods == 0) {
        // A line half typed goes first, as a shell drops one.
        if (inEntry && !m_entry.get_text().empty()) {
            m_entry.set_text("");
            m_historyPos = -1;
            m_draft.clear();
        } else {
            hide();
        }
        return true;
    }
    if (e->keyval == GDK_KEY_F1 && mods == 0) {
        showHelp(!m_helpPanel.get_visible());
        return true;
    }
    const bool pageUp = e->keyval == GDK_KEY_Page_Up || e->keyval == GDK_KEY_KP_Page_Up;
    const bool pageDown = e->keyval == GDK_KEY_Page_Down || e->keyval == GDK_KEY_KP_Page_Down;
    if (mods == 0 && (pageUp || pageDown)) {
        auto adj = m_scroll.get_vadjustment();
        const double step = adj->get_page_increment() > 0 ? adj->get_page_increment() : adj->get_page_size();
        const double top = std::max(adj->get_lower(), adj->get_upper() - adj->get_page_size());
        adj->set_value(std::clamp(adj->get_value() + (pageUp ? -step : step), adj->get_lower(), top));
        return true;
    }
    if (inEntry && mods == 0 && (e->keyval == GDK_KEY_Up || e->keyval == GDK_KEY_KP_Up)) {
        recall(+1);
        return true;
    }
    if (inEntry && mods == 0 && (e->keyval == GDK_KEY_Down || e->keyval == GDK_KEY_KP_Down)) {
        recall(-1);
        return true;
    }
    // Typing with the transcript focused, as copying from it leaves it, types
    // on the line: the event goes on to it, focused now.
    if (!inEntry && m_entry.get_sensitive() && (mods & ~GDK_SHIFT_MASK) == 0) {
        const gunichar c = gdk_keyval_to_unicode(e->keyval);
        if (c && g_unichar_isprint(c)) m_entry.grab_focus_without_selecting();
    }
    return false;
}
