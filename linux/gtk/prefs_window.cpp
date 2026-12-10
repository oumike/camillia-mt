// SPDX-License-Identifier: GPL-3.0-or-later
#include "prefs_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <glibmm/convert.h>
#include <glibmm/fileutils.h>
#include <glibmm/markup.h>
#include <glibmm/miscutils.h>
#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/entry.h>
#include <gtkmm/filefilter.h>
#include <gtkmm/frame.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/switch.h>

#include <algorithm>
#include <functional>
#include <utility>

#include "channel_dialog.h"
#include "ui_util.h"

namespace {

using Kind = corehost::Setting::Kind;

constexpr int kDefaultWidth = 760;
constexpr int kDefaultHeight = 540;
constexpr int kSidebarWidth = 160;
// The community presets' list, at most: room for a screenful on a small one.
constexpr int kCommunityListHeight = 300;

// The part of the screen a window can have: what the panels leave of it.
bool workArea(Gdk::Rectangle &area) {
    auto display = Gdk::Display::get_default();
    if (!display) return false;
    auto monitor = display->get_primary_monitor();
    if (!monitor && display->get_n_monitors() > 0) monitor = display->get_monitor(0);
    if (!monitor) return false;
    monitor->get_workarea(area);
    return true;
}

// The same rows on the same pages: updated in place rather than built again.
bool sameShape(const std::vector<corehost::Setting> &a, const std::vector<corehost::Setting> &b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        if (a[i].id != b[i].id || a[i].kind != b[i].kind || a[i].page != b[i].page || a[i].group != b[i].group) {
            return false;
        }
    }
    return true;
}

// A button's label without the "…" that says it asks first, for the button
// in the question, which acts.
std::string withoutEllipsis(std::string label) {
    static const std::string kEllipsis = "\u2026";
    if (label.size() >= kEllipsis.size() &&
        label.compare(label.size() - kEllipsis.size(), kEllipsis.size(), kEllipsis) == 0) {
        label.erase(label.size() - kEllipsis.size());
    }
    return label;
}

// The core's "why not", as a sentence of its own.
std::string sentence(std::string why) {
    if (why.empty()) return why;
    if (why[0] >= 'a' && why[0] <= 'z') why[0] = (char)(why[0] - 'a' + 'A');
    const char last = why.back();
    if (last != '.' && last != '?' && last != '!') why += '.';
    return why;
}

}  // namespace

// One setting: its title and what it does on the left, and on the right a
// switch, a list to pick from, a text box, what it is, or a button and what it
// is. The control shows the value the core holds, but for a change of the
// user's still on its way.
class SettingRow : public Gtk::ListBoxRow {
public:
    // A change for the window to make; `shown` names the new value.
    using Ask = std::function<void(int id, const corehost::SettingChange &change, const std::string &shown)>;

    SettingRow(const corehost::Setting &s, Ask ask) : m_kind(s.kind), m_ask(std::move(ask)) {
        set_selectable(false);
        set_can_focus(false);
        get_style_context()->add_class("cam-pref-row");
        m_title.set_xalign(0.0f);
        m_title.set_line_wrap(true);
        m_subtitle.set_xalign(0.0f);
        m_subtitle.set_line_wrap(true);
        m_subtitle.get_style_context()->add_class("cam-pref-subtitle");
        m_subtitle.set_no_show_all(true);
        m_error.set_xalign(0.0f);
        m_error.set_line_wrap(true);
        m_error.get_style_context()->add_class("cam-pref-error");
        m_error.set_no_show_all(true);
        m_text.set_valign(Gtk::ALIGN_CENTER);
        m_text.pack_start(m_title, false, false);
        m_text.pack_start(m_subtitle, false, false);
        m_text.pack_start(m_error, false, false);
        m_box.pack_start(m_text, true, true);

        switch (m_kind) {
        case Kind::Toggle:
            m_switch.property_active().signal_changed().connect([this] { onToggled(); });
            break;
        case Kind::Choice:
            m_combo.signal_changed().connect([this] { onChosen(); });
            break;
        case Kind::Text:
            m_entry.set_width_chars(std::clamp((int)s.maxBytes + 2, 8, 26));
            // In characters; the bytes are checked before the change goes.
            if (s.maxBytes) m_entry.set_max_length((int)s.maxBytes);
            m_entry.set_visibility(!s.masked);
            m_entry.set_icon_tooltip_text("Apply", Gtk::ENTRY_ICON_SECONDARY);
            m_entry.signal_changed().connect([this] { onEdited(); });
            m_entry.signal_activate().connect([this] { applyEdit(); });
            m_entry.signal_icon_release().connect([this](Gtk::EntryIconPosition pos, const GdkEventButton *) {
                if (pos == Gtk::ENTRY_ICON_SECONDARY) applyEdit();
            });
            // A change that asks first waits for Enter.
            m_entry.signal_focus_out_event().connect([this](GdkEventFocus *) {
                if (!asks()) applyEdit();
                return false;
            });
            break;
        case Kind::Info:
            m_value.set_selectable(true);
            m_value.set_xalign(1.0f);
            m_value.get_style_context()->add_class("cam-dim");
            break;
        case Kind::Action:
            m_value.set_xalign(1.0f);
            m_value.get_style_context()->add_class("cam-dim");
            m_value.set_valign(Gtk::ALIGN_CENTER);
            m_value.set_no_show_all(true);
            m_button.signal_clicked().connect([this] { onAction(); });
            break;
        }
        Gtk::Widget &c = control();
        c.set_valign(Gtk::ALIGN_CENTER);
        m_box.pack_end(c, false, false);
        if (m_kind == Kind::Action) m_box.pack_end(m_value, false, false);   // beside the button
        add(m_box);
        update(s);
        show_all();
        // Shown or not by update() alone, whatever is shown around it.
        set_no_show_all(true);
        set_visible(s.shown);
    }

    const corehost::Setting &setting() const { return m_s; }

    // The value the core holds. The control is left alone while a change of
    // the user's is on its way or being asked about, and a text box while it
    // holds an edit.
    void update(const corehost::Setting &s) {
        m_s = s;
        set_visible(s.shown);
        m_title.set_text(ui::validUtf8(s.title));
        const std::string &sub = !s.enabled && !s.disabledWhy.empty() ? s.disabledWhy : s.subtitle;
        m_subtitle.set_text(ui::validUtf8(sub));
        m_subtitle.set_visible(!sub.empty());
        // A button is pressed, not its row, unless it only opens an editor.
        set_activatable(s.enabled && m_kind != Kind::Info &&
                        (m_kind != Kind::Action || s.opens != corehost::Setting::Opens::Nothing));
        control().set_sensitive(s.enabled);
        if (m_kind == Kind::Text) m_entry.set_placeholder_text(ui::validUtf8(s.placeholder));
        if (m_held || m_inFlight > 0) return;
        if (m_kind == Kind::Text && m_dirty) {
            m_dirty = m_entry.get_text() != m_s.value;
            showApplyIcon();
            if (m_dirty) return;
        }
        sync();
    }

    // The change went to the core.
    void sent(const corehost::SettingChange &change) {
        m_inFlight++;
        m_sentText = change.text;
    }

    // Asked about, and not agreed to. An edit stays, to be put right.
    void cancelled() {
        m_held = false;
        if (m_kind != Kind::Text) sync();
    }

    // What came of a change sent.
    void result(const std::string &error) {
        m_inFlight = std::max(0, m_inFlight - 1);
        if (m_inFlight > 0) return;
        m_held = false;
        if (error.empty()) {
            clearError();
            // Typed on after Enter: that edit is still to come.
            if (m_kind == Kind::Text && m_entry.get_text() != m_sentText) {
                m_dirty = m_entry.get_text() != m_s.value;
                showApplyIcon();
                if (m_dirty) return;
            }
            sync();
            return;
        }
        showError(error);
        if (m_kind != Kind::Text) sync();
    }

    // The control back to the value the core holds, any edit and error gone.
    void revert() {
        m_held = false;
        clearError();
        if (m_inFlight == 0) sync();
    }

    // The window is closing: an edit that needs no question is made, any
    // other is dropped.
    void closing() {
        if (m_kind == Kind::Text && m_dirty && m_inFlight == 0 && !asks()) {
            applyEdit();
            return;
        }
        if (m_inFlight == 0) revert();
    }

    // Escape in the row's text box: the edit, if there is one, is dropped.
    bool escape() {
        if (m_kind != Kind::Text || !m_entry.has_focus() || (!m_dirty && !m_error.get_visible())) return false;
        revert();
        return true;
    }

    // A click on the row, or Enter on it, works its control.
    void activateRow() {
        if (!m_s.enabled) return;
        switch (m_kind) {
        case Kind::Toggle:
            m_switch.set_active(!m_switch.get_active());
            break;
        case Kind::Choice:
            m_combo.popup();
            break;
        case Kind::Text:
            m_entry.grab_focus();
            break;
        case Kind::Action:
            if (m_s.opens != corehost::Setting::Opens::Nothing) onAction();
            break;
        case Kind::Info:
            break;
        }
    }

private:
    Gtk::Widget &control() {
        switch (m_kind) {
        case Kind::Toggle: return m_switch;
        case Kind::Choice: return m_combo;
        case Kind::Text: return m_entry;
        case Kind::Action: return m_button;
        case Kind::Info: break;
        }
        return m_value;
    }

    bool asks() const { return m_s.restarts || !m_s.warning.empty(); }

    // The control showing m_s.
    void sync() {
        m_updating = true;
        switch (m_kind) {
        case Kind::Toggle:
            m_switch.set_active(m_s.on);
            break;
        case Kind::Choice: {
            // An option off the list (a value only a config file could give)
            // is shown after the list's, and picking it does nothing.
            std::vector<std::string> items = m_s.options;
            if (m_s.index < 0 && !m_s.value.empty()) items.push_back(m_s.value);
            if (items != m_items) {
                m_combo.remove_all();
                for (const auto &item : items) m_combo.append(ui::validUtf8(item));
                m_items = items;
            }
            m_combo.set_active(m_s.index >= 0 ? m_s.index : m_s.value.empty() ? -1 : (int)m_s.options.size());
            break;
        }
        case Kind::Text:
            if (m_entry.get_text() != m_s.value) m_entry.set_text(ui::validUtf8(m_s.value));
            m_dirty = false;
            showApplyIcon();
            break;
        case Kind::Info:
            m_value.set_text(ui::validUtf8(m_s.value));
            break;
        case Kind::Action:
            m_value.set_text(ui::validUtf8(m_s.value));
            m_value.set_visible(!m_s.value.empty());
            m_button.set_label(ui::validUtf8(m_s.action));
            break;
        }
        m_updating = false;
    }

    void onToggled() {
        if (m_updating) return;
        clearError();
        corehost::SettingChange change;
        change.id = m_s.id;
        change.on = m_switch.get_active();
        m_held = true;
        m_ask(m_s.id, change, change.on ? "on" : "off");
    }

    void onChosen() {
        if (m_updating) return;
        const int idx = m_combo.get_active_row_number();
        if (idx < 0 || idx >= (int)m_s.options.size() || idx == m_s.index) return;
        clearError();
        corehost::SettingChange change;
        change.id = m_s.id;
        change.index = idx;
        change.text = m_s.options[idx];
        m_held = true;
        m_ask(m_s.id, change, change.text);
    }

    void onEdited() {
        if (m_updating) return;
        m_dirty = m_entry.get_text() != m_s.value;
        showApplyIcon();
        clearError();
    }

    void onAction() {
        if (m_inFlight > 0) return;
        clearError();
        corehost::SettingChange change;
        change.id = m_s.id;
        m_ask(m_s.id, change, m_s.action);
    }

    void applyEdit() {
        if (!m_dirty || m_inFlight > 0) return;
        const std::string text = m_entry.get_text();
        // The core keeps names in bytes, and an accent or an emoji takes more
        // than one.
        if (m_s.maxBytes && text.size() > m_s.maxBytes) {
            showError("Too long: " + std::to_string(text.size()) + " bytes, and it holds " +
                      std::to_string(m_s.maxBytes) + ". Accented letters and emoji take two to four bytes each.");
            return;
        }
        corehost::SettingChange change;
        change.id = m_s.id;
        change.text = text;
        m_ask(m_s.id, change, text);
    }

    void showApplyIcon() {
        if (m_dirty) m_entry.set_icon_from_icon_name("object-select-symbolic", Gtk::ENTRY_ICON_SECONDARY);
        else m_entry.unset_icon(Gtk::ENTRY_ICON_SECONDARY);
    }

    void showError(const std::string &error) {
        m_error.set_text(ui::validUtf8(error));
        m_error.show();
        if (m_kind == Kind::Text) m_entry.get_style_context()->add_class("error");
    }

    void clearError() {
        m_error.hide();
        if (m_kind == Kind::Text) m_entry.get_style_context()->remove_class("error");
    }

    const Kind        m_kind;
    Ask               m_ask;
    corehost::Setting m_s;
    bool        m_updating = false;
    bool        m_held = false;    // a toggle or choice shows a change not made yet
    bool        m_dirty = false;   // the text box holds an edit
    int         m_inFlight = 0;    // changes sent and not answered
    std::string m_sentText;
    std::vector<std::string> m_items;   // in the list to pick from
    Gtk::Box          m_box{Gtk::ORIENTATION_HORIZONTAL, 12};
    Gtk::Box          m_text{Gtk::ORIENTATION_VERTICAL, 2};
    Gtk::Label        m_title;
    Gtk::Label        m_subtitle;
    Gtk::Label        m_error;
    Gtk::Switch       m_switch;
    Gtk::ComboBoxText m_combo;
    Gtk::Entry        m_entry;
    Gtk::Label        m_value;
    Gtk::Button       m_button;
};

PrefsWindow::PrefsWindow(Gtk::Window &parent) {
    set_title("Preferences");
    set_transient_for(parent);
    m_header.set_title("Preferences");
    m_header.set_show_close_button(true);
    set_titlebar(m_header);

    m_sidebar.set_stack(m_pages);
    m_sidebar.set_size_request(kSidebarWidth, -1);
    m_pages.set_hexpand(true);
    m_box.pack_start(m_sidebar, false, false);
    m_box.pack_start(m_separator, false, false);
    m_box.pack_start(m_pages, true, true);
    add(m_box);

    // Closed, it is only hidden, to open again as it was left.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    signal_hide().connect(sigc::mem_fun(*this, &PrefsWindow::closing));
    signal_key_press_event().connect(sigc::mem_fun(*this, &PrefsWindow::onKey), false);

    int width = kDefaultWidth, height = kDefaultHeight;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        height = std::min(height, area.get_height() * 9 / 10);
    }
    set_default_size(width, height);
    show_all_children();
}

PrefsWindow::~PrefsWindow() {
    m_rows.clear();
}

void PrefsWindow::setSettings(const std::vector<corehost::Setting> &settings) {
    if (m_rows.empty() || !sameShape(settings, m_settings)) {
        build(settings);
    } else {
        for (size_t i = 0; i < settings.size(); i++) {
            if (settings[i] == m_settings[i]) continue;
            if (SettingRow *row = rowFor(settings[i].id)) row->update(settings[i]);
        }
    }
    m_settings = settings;
}

void PrefsWindow::showResult(const corehost::SettingResult &result) {
    SettingRow *row = rowFor(result.id);
    if (!row) return;
    // Closed meanwhile: nobody is there to read why.
    row->result(get_visible() ? result.error : std::string());
}

void PrefsWindow::build(const std::vector<corehost::Setting> &settings) {
    const Glib::ustring shown = m_pages.get_visible_child_name();
    m_rows.clear();
    for (Gtk::Widget *page : m_pages.get_children()) m_pages.remove(*page);

    std::map<std::string, Gtk::Box *> pages;
    std::map<std::pair<std::string, std::string>, Gtk::ListBox *> groups;
    std::vector<Gtk::Widget *> added;
    for (const corehost::Setting &s : settings) {
        Gtk::Box *&page = pages[s.page];
        if (!page) {
            page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL));
            page->get_style_context()->add_class("cam-pref-page");
            auto *scroll = Gtk::manage(new Gtk::ScrolledWindow);
            scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
            scroll->add(*page);
            scroll->show_all();
            scroll->hide();
            m_pages.add(*scroll, s.page, ui::validUtf8(s.page));
            added.push_back(scroll);
        }
        Gtk::ListBox *&list = groups[{s.page, s.group}];
        if (!list) {
            auto *heading = Gtk::manage(new Gtk::Label(ui::validUtf8(s.group)));
            heading->set_xalign(0.0f);
            heading->get_style_context()->add_class("cam-pref-group");
            if (page->get_children().empty()) heading->get_style_context()->add_class("cam-first");
            auto *frame = Gtk::manage(new Gtk::Frame);
            list = Gtk::manage(new ui::FormList);
            list->set_selection_mode(Gtk::SELECTION_NONE);
            list->set_header_func(sigc::ptr_fun(ui::rowSeparators));
            list->signal_row_activated().connect([](Gtk::ListBoxRow *row) {
                if (auto *r = dynamic_cast<SettingRow *>(row)) r->activateRow();
            });
            frame->add(*list);
            page->pack_start(*heading, false, false);
            page->pack_start(*frame, false, false);
            heading->show();
            frame->show_all();
        }
        auto *row = Gtk::manage(new SettingRow(s, [this](int id, const corehost::SettingChange &change,
                                                         const std::string &value) { request(id, change, value); }));
        list->add(*row);
        m_rows[s.id] = row;
    }
    // Shown only now: a page added shown is the stack's at once, before the
    // sidebar has a row for it to mark.
    for (Gtk::Widget *scroll : added) scroll->show();
    if (!shown.empty() && m_pages.get_child_by_name(shown)) m_pages.set_visible_child(shown);
}

void PrefsWindow::request(int id, const corehost::SettingChange &change, const std::string &shown) {
    using Opens = corehost::Setting::Opens;
    SettingRow *row = rowFor(id);
    if (!row) return;
    const corehost::Setting &s = row->setting();
    if (s.opens == Opens::Channel) {
        openChannel(s.slot);
        return;
    }
    if (s.opens == Opens::ClearData) {
        openClearData();
        return;
    }
    if (s.opens == Opens::CommunityPreset) {
        corehost::openCommunityPresets();
        return;
    }
    if ((s.opens == Opens::ExportConfig || s.opens == Opens::ImportConfig) && change.text.empty()) {
        chooseConfigFile(id);
        return;
    }
    if (!s.restarts && s.warning.empty()) {
        row->sent(change);
        corehost::setSetting(change);
        return;
    }
    std::string question;
    if (s.kind == Kind::Toggle) question = (change.on ? "Turn on " : "Turn off ") + s.title + "?";
    else if (s.kind == Kind::Action && !change.text.empty()) question = withoutEllipsis(s.action) + " " + shown + "?";
    else if (s.kind == Kind::Action) question = s.title + "?";
    else if (shown.empty()) question = "Clear " + s.title + "?";
    else if (s.masked) question = "Change " + s.title + "?";   // never echo a password
    else question = "Change " + s.title + " to " + shown + "?";
    std::string detail = s.warning;
    if (s.restarts) detail += std::string(detail.empty() ? "" : "\n\n") + "Camillia restarts to apply it.";
    m_confirm = std::make_unique<Gtk::MessageDialog>(*this, ui::validUtf8(question), false,
                                                     s.warning.empty() ? Gtk::MESSAGE_QUESTION : Gtk::MESSAGE_WARNING,
                                                     Gtk::BUTTONS_NONE, true);
    m_confirm->set_secondary_text(ui::validUtf8(detail));
    m_confirm->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    // An action's own word, which says what it does better than Restart.
    const Glib::ustring go = s.kind == Kind::Action ? Glib::ustring("_") + ui::validUtf8(withoutEllipsis(s.action))
                             : s.restarts           ? "_Restart"
                                                    : "_Change";
    if (auto *button = m_confirm->add_button(go, Gtk::RESPONSE_ACCEPT)) {
        button->get_style_context()->add_class(s.warning.empty() ? "suggested-action" : "destructive-action");
    }
    m_confirm->set_default_response(Gtk::RESPONSE_CANCEL);
    // The row by its id: the rows may have been built again meanwhile.
    m_confirm->signal_response().connect([this, id, change](int response) {
        m_confirm->hide();
        SettingRow *row = rowFor(id);
        if (!row) return;
        if (response == Gtk::RESPONSE_ACCEPT) {
            row->sent(change);
            corehost::setSetting(change);
        } else {
            row->cancelled();
        }
    });
    m_confirm->show();
}

SettingRow *PrefsWindow::rowFor(int id) {
    const auto it = m_rows.find(id);
    return it == m_rows.end() ? nullptr : it->second;
}

// The LVGL Clear Messages/Nodes dialog's boxes, nothing ticked each time, so
// the answer that needs no thought clears nothing.
void PrefsWindow::openClearData() {
    m_confirm = std::make_unique<Gtk::MessageDialog>(*this, "What should be cleared?", false, Gtk::MESSAGE_WARNING,
                                                     Gtk::BUTTONS_NONE, true);
    m_confirm->set_secondary_text("Messages are every channel's and every direct conversation's. Favorites and "
                                  "archived nodes are kept unless included.\n\nCamillia restarts to apply it.");
    auto *boxes = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
    auto *messages = Gtk::manage(new Gtk::CheckButton("_Messages", true));
    auto *nodes = Gtk::manage(new Gtk::CheckButton("_Nodes", true));
    auto *favorites = Gtk::manage(new Gtk::CheckButton("Include _favorites", true));
    auto *archive = Gtk::manage(new Gtk::CheckButton("Include _archived nodes", true));
    favorites->set_margin_start(24);
    archive->set_margin_start(24);
    for (Gtk::CheckButton *box : {messages, nodes, favorites, archive}) boxes->pack_start(*box, false, false);
    boxes->set_margin_top(6);
    m_confirm->get_message_area()->pack_start(*boxes, false, false);
    boxes->show_all();

    m_confirm->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    Gtk::Button *go = m_confirm->add_button("C_lear", Gtk::RESPONSE_ACCEPT);
    go->get_style_context()->add_class("destructive-action");
    const auto update = [messages, nodes, favorites, archive, go] {
        favorites->set_sensitive(nodes->get_active());
        archive->set_sensitive(nodes->get_active());
        go->set_sensitive(messages->get_active() || nodes->get_active());
    };
    messages->signal_toggled().connect(update);
    nodes->signal_toggled().connect(update);
    update();
    m_confirm->set_default_response(Gtk::RESPONSE_CANCEL);
    m_confirm->signal_response().connect([this, messages, nodes, favorites, archive](int response) {
        corehost::ClearData what;
        what.messages = messages->get_active();
        what.nodes = nodes->get_active();
        what.favorites = what.nodes && favorites->get_active();
        what.archive = what.nodes && archive->get_active();
        m_confirm->hide();
        if (response == Gtk::RESPONSE_ACCEPT && (what.messages || what.nodes)) corehost::clearData(what);
    });
    m_confirm->show();
}

// GTK's file chooser, from the folder last picked from, or the home folder,
// with Camillia's own beside the user's.
void PrefsWindow::chooseConfigFile(int id) {
    SettingRow *row = rowFor(id);
    if (!row) return;
    const corehost::Setting &s = row->setting();
    const bool exporting = s.opens == corehost::Setting::Opens::ExportConfig;
    m_chooser = std::make_unique<Gtk::FileChooserDialog>(
        *this, ui::validUtf8(s.title), exporting ? Gtk::FILE_CHOOSER_ACTION_SAVE : Gtk::FILE_CHOOSER_ACTION_OPEN);
    m_chooser->set_modal(true);
    m_chooser->set_local_only(true);
    m_chooser->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *go = m_chooser->add_button(exporting ? "_Export" : "_Import", Gtk::RESPONSE_ACCEPT)) {
        go->get_style_context()->add_class("suggested-action");
    }
    m_chooser->set_default_response(Gtk::RESPONSE_ACCEPT);
    m_chooser->set_current_folder(m_configFolder.empty() ? Glib::get_home_dir() : m_configFolder);
    if (!s.folder.empty() && Glib::file_test(s.folder, Glib::FILE_TEST_IS_DIR)) {
        try {
            m_chooser->add_shortcut_folder(s.folder);
        } catch (const Glib::Error &) {
            // Left out, then.
        }
    }
    if (exporting) {
        m_chooser->set_do_overwrite_confirmation(true);
        m_chooser->set_current_name("camillia-config.yaml");
        auto *note = Gtk::manage(new Gtk::Label("The file holds this node's private key and the channel keys. Anyone "
                                                "with a copy can read this node's messages and pass for it."));
        note->set_line_wrap(true);
        // GTK sizes the chooser around the note at its narrowest: a word a line.
        note->set_width_chars(40);
        note->set_max_width_chars(80);
        note->set_xalign(0.0f);
        note->show();
        m_chooser->set_extra_widget(*note);
    } else {
        auto config = Gtk::FileFilter::create();
        config->set_name("Config files");
        config->add_pattern("*.yaml");
        config->add_pattern("*.yml");
        m_chooser->add_filter(config);
        auto all = Gtk::FileFilter::create();
        all->set_name("All files");
        all->add_pattern("*");
        m_chooser->add_filter(all);
    }
    m_chooser->signal_response().connect([this, id](int response) {
        m_chooser->hide();
        if (response != Gtk::RESPONSE_ACCEPT) return;
        const std::string path = m_chooser->get_filename();
        if (path.empty()) return;
        m_configFolder = Glib::path_get_dirname(path);
        corehost::SettingChange change;
        change.id = id;
        change.text = path;
        request(id, change, Glib::filename_display_basename(path));
    });
    // GTK sizes the chooser from the font, again whenever its style changes,
    // and can make it taller than a small screen, its buttons below the bottom.
    Gdk::Rectangle area;
    if (workArea(area)) {
        Gdk::Geometry most{};
        most.max_width = area.get_width() * 9 / 10;
        most.max_height = area.get_height() * 9 / 10;
        m_chooser->set_geometry_hints(*m_chooser, most, Gdk::HINT_MAX_SIZE);
    }
    m_chooser->show();
}

// The LVGL Config screen's Community Preset picker: those this device can
// take, under their areas.
void PrefsWindow::showCommunityPresets(const corehost::CommunityPresets &offer) {
    // Closed meanwhile: nobody is there to pick.
    if (!get_visible()) return;
    if (offer.presets.empty()) {
        showCommunityNote("No community preset can be applied", offer.why);
        return;
    }
    m_communityOffer = offer.presets;
    m_community = std::make_unique<Gtk::Dialog>("Community Preset", *this,
                                                Gtk::DIALOG_MODAL | Gtk::DIALOG_USE_HEADER_BAR);
    m_community->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *go = m_community->add_button("_Apply\u2026", Gtk::RESPONSE_ACCEPT)) {
        go->get_style_context()->add_class("suggested-action");
    }
    m_community->set_default_response(Gtk::RESPONSE_ACCEPT);
    auto *page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));
    page->get_style_context()->add_class("cam-community-dialog");
    auto *hint = Gtk::manage(new Gtk::Label("Sets the region, radio, channels and MQTT as a local mesh publishes "
                                            "them, and clears messages and nodes. Asks first, then Camillia "
                                            "restarts."));
    hint->set_xalign(0.0f);
    hint->set_line_wrap(true);
    // Wrapped at a set width: a dialog is as tall as its labels are at its
    // narrowest.
    hint->set_width_chars(48);
    hint->set_max_width_chars(48);
    hint->get_style_context()->add_class("cam-dim");

    auto *list = Gtk::manage(new Gtk::ListBox);
    list->set_selection_mode(Gtk::SELECTION_BROWSE);
    // A click picks; a double click, or Enter, goes on to the question.
    list->set_activate_on_single_click(false);
    std::vector<std::string> areas;
    Gtk::ListBoxRow *picked = nullptr;
    for (const corehost::CommunityPresetOffer &p : m_communityOffer) {
        auto *row = Gtk::manage(new Gtk::ListBoxRow);
        row->get_style_context()->add_class("cam-community-row");
        auto *box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
        auto *name = Gtk::manage(new Gtk::Label(ui::validUtf8(p.label)));
        name->set_xalign(0.0f);
        auto *detail = Gtk::manage(new Gtk::Label(ui::validUtf8(p.detail)));
        detail->set_xalign(0.0f);
        detail->get_style_context()->add_class("cam-dim");
        box->pack_start(*name, false, false);
        box->pack_start(*detail, false, false);
        row->add(*box);
        list->add(*row);
        // The one picked last, else the first.
        if (!picked || p.index == m_communityPicked) picked = row;
        areas.push_back(p.area);
    }
    // Each area under its name, as the web flasher lists them.
    list->set_header_func([areas](Gtk::ListBoxRow *row, Gtk::ListBoxRow *before) {
        const int at = row->get_index();
        if (at < 0 || at >= (int)areas.size()) return;
        const int prev = before ? before->get_index() : -1;
        if (prev >= 0 && prev < (int)areas.size() && areas[prev] == areas[at]) {
            if (dynamic_cast<Gtk::Separator *>(row->get_header())) return;
            auto *line = Gtk::manage(new Gtk::Separator(Gtk::ORIENTATION_HORIZONTAL));
            line->show();
            row->set_header(*line);
            return;
        }
        const Glib::ustring text = ui::validUtf8(areas[at]);
        if (const auto *now = dynamic_cast<Gtk::Label *>(row->get_header()); now && now->get_text() == text) return;
        auto *title = Gtk::manage(new Gtk::Label(text));
        title->set_xalign(0.0f);
        title->get_style_context()->add_class("cam-section");
        title->show();
        row->set_header(*title);
    });
    list->select_row(*picked);
    auto *scroll = Gtk::manage(new Gtk::ScrolledWindow);
    scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    scroll->set_propagate_natural_height(true);
    scroll->set_max_content_height(kCommunityListHeight);
    scroll->add(*list);
    auto *frame = Gtk::manage(new Gtk::Frame);
    frame->add(*scroll);
    page->pack_start(*hint, false, false);
    page->pack_start(*frame, true, true);
    m_community->get_content_area()->pack_start(*page, true, true);

    Gtk::Dialog *raw = m_community.get();
    list->signal_row_activated().connect([raw](Gtk::ListBoxRow *) { raw->response(Gtk::RESPONSE_ACCEPT); });
    m_community->signal_response().connect([this, list](int response) {
        const Gtk::ListBoxRow *row = list->get_selected_row();
        const int at = row ? row->get_index() : -1;
        if (response != Gtk::RESPONSE_ACCEPT || at < 0 || at >= (int)m_communityOffer.size()) {
            m_community->hide();
            return;
        }
        m_communityPicked = m_communityOffer[at].index;
        confirmCommunityPreset(m_communityOffer[at]);
    });
    page->show_all();
    // The arrows pick and Enter goes on, from the preset picked.
    picked->grab_focus();
    m_community->present();
}

// The LVGL picker's question: what applying it changes, then the community's
// notes and page.
void PrefsWindow::confirmCommunityPreset(const corehost::CommunityPresetOffer &preset) {
    const Glib::ustring question = ui::validUtf8("Apply " + preset.label + "?");
    m_communityConfirm = std::make_unique<Gtk::MessageDialog>(*m_community, question, false, Gtk::MESSAGE_WARNING,
                                                              Gtk::BUTTONS_NONE, true);
    Glib::ustring detail = Glib::Markup::escape_text(ui::validUtf8(preset.summary));
    if (!preset.url.empty()) {
        const Glib::ustring url = Glib::Markup::escape_text(ui::validUtf8(preset.url));
        detail += "\n\n<a href=\"" + url + "\">" + url + "</a>";
    }
    m_communityConfirm->set_secondary_text(detail, true);
    m_communityConfirm->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *go = m_communityConfirm->add_button("_Apply", Gtk::RESPONSE_ACCEPT)) {
        go->get_style_context()->add_class("destructive-action");
    }
    m_communityConfirm->set_default_response(Gtk::RESPONSE_CANCEL);
    const int index = preset.index;
    m_communityConfirm->signal_response().connect([this, index](int response) {
        m_communityConfirm->hide();
        if (response != Gtk::RESPONSE_ACCEPT) return;
        m_community->hide();
        corehost::applyCommunityPreset(index);
    });
    m_communityConfirm->show();
}

// Applied, Camillia restarts: only a preset not applied is answered.
void PrefsWindow::showCommunityPresetResult(const corehost::CommunityPresetResult &result) {
    // Closed meanwhile: nobody is there to read why.
    if (!get_visible() || result.error.empty()) return;
    showCommunityNote("The community preset was not applied", sentence(result.error));
}

void PrefsWindow::showCommunityNote(const std::string &title, const std::string &why) {
    m_communityNote = std::make_unique<Gtk::MessageDialog>(*this, ui::validUtf8(title), false, Gtk::MESSAGE_WARNING,
                                                           Gtk::BUTTONS_OK, true);
    m_communityNote->set_secondary_text(ui::validUtf8(why));
    m_communityNote->signal_response().connect([this](int) { m_communityNote->hide(); });
    m_communityNote->show();
}

void PrefsWindow::setChannels(const corehost::ChannelSettingsChanged &channels) {
    m_channels = channels;
}

void PrefsWindow::showChannelResult(const corehost::ChannelResult &result) {
    // Closed meanwhile: nobody is there to read why.
    if (m_channelDialog && m_channelDialog->get_visible() && m_channelDialog->slot() == result.slot) {
        m_channelDialog->result(result.error);
    }
}

// The slot as it is now, in a new editor: one left from before may hold an
// edit given up on.
void PrefsWindow::openChannel(int slot) {
    const auto &list = m_channels.channels;
    const auto it = std::find_if(list.begin(), list.end(),
                                 [slot](const corehost::ChannelSetting &c) { return c.slot == slot; });
    if (it == list.end()) return;
    m_channelDialog = std::make_unique<ChannelDialog>(*this, *it, m_channels);
    m_channelDialog->present();
}

void PrefsWindow::closing() {
    if (m_channelDialog) m_channelDialog->hide();
    if (m_chooser) m_chooser->hide();
    if (m_communityConfirm) m_communityConfirm->hide();
    if (m_community) m_community->hide();
    if (m_communityNote) m_communityNote->hide();
    for (auto &[id, row] : m_rows) row->closing();
    // Opened again, it would select a text box's whole text for the next key.
    unset_focus();
}

bool PrefsWindow::onKey(GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if (e->keyval == GDK_KEY_Escape && mods == 0) {
        for (auto &[id, row] : m_rows) {
            if (row->escape()) return true;
        }
        hide();
        return true;
    }
    if (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W)) {
        hide();
        return true;
    }
    return false;
}
