// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_dialog.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <glibmm/convert.h>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>
#include <glibmm/stringutils.h>
#include <gtkmm/filefilter.h>
#include <gtkmm/frame.h>

#include <algorithm>
#include <utility>

#include "ui_util.h"

namespace {

constexpr int kDefaultWidth = 520;
constexpr int kDefaultMaxHeight = 480;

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

std::string trimmed(const std::string &s) {
    const char *space = " \t\r\n";
    const size_t a = s.find_first_not_of(space);
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(space) - a + 1);
}

// deriveShortName() (settings_store.cpp), which setUp() names the node with
// when no short name is given, as onboarding offers it.
std::string derivedShort(const std::string &longName, size_t maxBytes, const std::string &fallback) {
    std::string out;
    for (const unsigned char c : longName) {
        if (out.size() >= maxBytes) break;
        if (c > 0x20 && c < 0x7F) out += (char)c;
    }
    return out.empty() ? fallback : out;
}

}  // namespace

SetupDialog::SetupDialog(Gtk::Window &parent, const corehost::SetupOffer &offer, std::function<void()> quit)
    : Gtk::Dialog("Welcome to Camillia", parent, Gtk::DIALOG_MODAL | Gtk::DIALOG_USE_HEADER_BAR),
      m_offer(offer),
      m_quit(std::move(quit)) {
    add_button("_Quit", Gtk::RESPONSE_CANCEL);
    m_save = add_button("_Save", Gtk::RESPONSE_ACCEPT);
    m_save->get_style_context()->add_class("suggested-action");
    set_default_response(Gtk::RESPONSE_ACCEPT);

    int width = kDefaultWidth, maxHeight = kDefaultMaxHeight;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        maxHeight = area.get_height() * 3 / 4;
    }
    set_default_size(width, -1);
    m_page.get_style_context()->add_class("cam-pref-page");
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.set_propagate_natural_height(true);
    m_scroll.set_max_content_height(maxHeight);
    m_scroll.add(m_page);
    get_content_area()->pack_start(m_scroll, true, true);

    // What announceHeldForOnboarding() holds back.
    m_intro.set_text("Name this node and say where its radio is used, or import a saved config. Until then it does "
                     "not announce itself to the mesh. Either way, Camillia then restarts.");
    m_intro.set_xalign(0.0f);
    m_intro.set_line_wrap(true);
    m_page.pack_start(m_intro, false, false);

    // First when there is one, as onboarding asks about it first.
    if (!m_offer.savedConfig.empty()) addImport();

    Gtk::ListBox &identity = group("Identity");
    m_long.set_max_length((int)m_offer.longMaxBytes);   // characters; the bytes are checked too
    m_long.set_width_chars(std::clamp((int)m_offer.longMaxBytes + 2, 8, 26));
    m_long.set_activates_default(true);
    m_long.property_truncate_multiline() = true;
    m_long.set_placeholder_text("Required");
    m_long.signal_changed().connect([this] { refresh(); });
    m_longRow = addRow(identity, "Long Name", "What other nodes call this one", m_long,
                       [this] { m_long.grab_focus(); });
    m_short.set_max_length((int)m_offer.shortMaxBytes);
    m_short.set_width_chars(std::clamp((int)m_offer.shortMaxBytes + 2, 8, 26));
    m_short.set_activates_default(true);
    m_short.property_truncate_multiline() = true;
    m_short.signal_changed().connect([this] { refresh(); });
    m_shortRow = addRow(identity, "Short Name",
                        "Shown where the long name does not fit. Left empty, it is made from the long name", m_short,
                        [this] { m_short.grab_focus(); });

    Gtk::ListBox &radio = group("Radio");
    for (const auto &r : m_offer.regions) m_region.append(ui::validUtf8(r.code));
    m_region.set_active(m_offer.region);
    m_region.signal_changed().connect([this] { refresh(); });
    m_regionRow = addRow(radio, "Region", "", m_region, [this] { m_region.popup(); });
    for (const auto &r : m_offer.roles) m_role.append(ui::validUtf8(r.label));
    m_role.set_active(m_offer.role);
    m_role.signal_changed().connect([this] { refresh(); });
    addRow(radio, "Device Role", "How this node takes part in the mesh", m_role, [this] { m_role.popup(); });

    if (m_offer.savedConfig.empty()) addImport();

    // Above the groups, where it is seen without scrolling.
    m_error.set_xalign(0.0f);
    m_error.set_line_wrap(true);
    m_error.set_margin_bottom(6);
    m_error.get_style_context()->add_class("cam-pref-error");
    m_error.set_no_show_all(true);
    m_page.pack_start(m_error, false, false);
    m_page.reorder_child(m_error, 0);

    signal_response().connect([this](int response) {
        if (response == Gtk::RESPONSE_ACCEPT) save();
        else if (response == Gtk::RESPONSE_CANCEL || response == Gtk::RESPONSE_DELETE_EVENT) m_quit();
    });
    // Escape and closing it come to the response above as DELETE_EVENT: this
    // only keeps GTK from destroying it, which its owner does.
    signal_delete_event().connect([](GdkEventAny *) { return true; });
    refresh();
    m_scroll.show_all();
    // Where Enter goes: onboarding's first question, whether to import.
    if (m_offer.savedConfig.empty()) m_long.grab_focus();
    else m_import.grab_focus();
}

void SetupDialog::failed(const std::string &error) {
    if (!m_busy) return;
    m_busy = false;
    showError(error);
    refresh();
}

void SetupDialog::showError(const std::string &error) {
    m_error.set_text(ui::validUtf8(error));
    m_error.show();
    m_scroll.get_vadjustment()->set_value(0);
}

Gtk::ListBox &SetupDialog::group(const char *heading) {
    auto *label = Gtk::manage(new Gtk::Label(heading));
    label->set_xalign(0.0f);
    label->get_style_context()->add_class("cam-pref-group");
    auto *frame = Gtk::manage(new Gtk::Frame);
    auto *list = Gtk::manage(new ui::FormList);
    list->set_selection_mode(Gtk::SELECTION_NONE);
    list->set_header_func(sigc::ptr_fun(ui::rowSeparators));
    list->signal_row_activated().connect([this](Gtk::ListBoxRow *row) {
        const auto it = m_activate.find(row);
        if (it != m_activate.end()) it->second();
    });
    frame->add(*list);
    m_page.pack_start(*label, false, false);
    m_page.pack_start(*frame, false, false);
    return *list;
}

SetupDialog::Row SetupDialog::addRow(Gtk::ListBox &list, const char *title, const std::string &subtitle,
                                     Gtk::Widget &control, std::function<void()> activate) {
    auto *row = Gtk::manage(new Gtk::ListBoxRow);
    row->set_selectable(false);
    row->set_can_focus(false);
    row->get_style_context()->add_class("cam-pref-row");
    auto *name = Gtk::manage(new Gtk::Label(title));
    name->set_xalign(0.0f);
    name->set_line_wrap(true);
    Row r;
    r.subtitle = Gtk::manage(new Gtk::Label(ui::validUtf8(subtitle)));
    r.subtitle->set_xalign(0.0f);
    r.subtitle->set_line_wrap(true);
    r.subtitle->get_style_context()->add_class("cam-pref-subtitle");
    r.error = Gtk::manage(new Gtk::Label);
    r.error->set_xalign(0.0f);
    r.error->set_line_wrap(true);
    r.error->get_style_context()->add_class("cam-pref-error");
    r.error->set_no_show_all(true);
    auto *text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
    text->set_valign(Gtk::ALIGN_CENTER);
    text->pack_start(*name, false, false);
    text->pack_start(*r.subtitle, false, false);
    text->pack_start(*r.error, false, false);
    auto *line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
    line->pack_start(*text, true, true);
    control.set_valign(Gtk::ALIGN_CENTER);
    line->pack_end(control, false, false);
    row->add(*line);
    list.add(*row);
    m_activate[row] = [&control, activate = std::move(activate)] {
        if (control.is_sensitive()) activate();
    };
    return r;
}

// onboarding's ASK_IMPORT stage, and its Import Config for a file it did not
// find.
void SetupDialog::addImport() {
    Gtk::ListBox &restore = group("Restore");
    m_import.signal_clicked().connect(sigc::mem_fun(*this, &SetupDialog::chooseFile));
    addRow(restore, "Import Config",
           m_offer.savedConfig.empty()
               ? std::string("Takes the settings, channels and keys from a saved config instead")
               : "A saved config was found, " + Glib::filename_display_basename(m_offer.savedConfig).raw() +
                     ". Import it to take its settings, channels and keys",
           m_import, [this] { chooseFile(); });
}

// GTK's file chooser, as Preferences opens it for Import Config
// (PrefsWindow::chooseConfigFile()): at the config found, if there is one.
void SetupDialog::chooseFile() {
    if (m_busy) return;
    m_chooser = std::make_unique<Gtk::FileChooserDialog>(*this, "Import Config", Gtk::FILE_CHOOSER_ACTION_OPEN);
    m_chooser->set_modal(true);
    m_chooser->set_local_only(true);
    m_chooser->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *go = m_chooser->add_button("_Import", Gtk::RESPONSE_ACCEPT)) {
        go->get_style_context()->add_class("suggested-action");
    }
    m_chooser->set_default_response(Gtk::RESPONSE_ACCEPT);
    auto config = Gtk::FileFilter::create();
    config->set_name("Config files");
    config->add_pattern("*.yaml");
    config->add_pattern("*.yml");
    m_chooser->add_filter(config);
    auto all = Gtk::FileFilter::create();
    all->set_name("All files");
    all->add_pattern("*");
    m_chooser->add_filter(all);
    if (Glib::file_test(m_offer.configFolder, Glib::FILE_TEST_IS_DIR)) {
        try {
            m_chooser->add_shortcut_folder(m_offer.configFolder);
        } catch (const Glib::Error &) {
            // Left out, then.
        }
    }
    const std::string &found = m_offer.savedConfig;
    if (!found.empty() && Glib::file_test(found, Glib::FILE_TEST_IS_REGULAR)) {
        // The copy an interrupted export leaves, config.yaml.bak, is not
        // among the config files.
        if (!Glib::str_has_suffix(found, ".yaml") && !Glib::str_has_suffix(found, ".yml")) m_chooser->set_filter(all);
        m_chooser->set_filename(found);
    } else {
        m_chooser->set_current_folder(Glib::get_home_dir());
    }
    m_chooser->signal_response().connect([this](int response) {
        m_chooser->hide();
        if (response != Gtk::RESPONSE_ACCEPT) return;
        const std::string path = m_chooser->get_filename();
        if (path.empty()) return;
        m_busy = true;
        m_error.hide();
        refresh();
        corehost::importSetup(path);
    });
    // GTK can make it taller than a small screen, its buttons below the bottom.
    Gdk::Rectangle area;
    if (workArea(area)) {
        Gdk::Geometry most{};
        most.max_width = area.get_width() * 9 / 10;
        most.max_height = area.get_height() * 9 / 10;
        m_chooser->set_geometry_hints(*m_chooser, most, Gdk::HINT_MAX_SIZE);
    }
    m_chooser->show();
}

// The row's note when a name is longer than it can be, as Preferences and the
// channel editor give it.
bool SetupDialog::fits(Gtk::Entry &entry, const Row &row, size_t maxBytes) {
    const size_t bytes = trimmed(entry.get_text().raw()).size();
    const bool ok = bytes <= maxBytes;
    row.error->set_text("Too long: " + std::to_string(bytes) + " bytes, and it holds " + std::to_string(maxBytes) +
                        ". Accented letters and emoji take two to four bytes each.");
    row.error->set_visible(!ok);
    if (ok) entry.get_style_context()->remove_class("error");
    else entry.get_style_context()->add_class("error");
    return ok;
}

void SetupDialog::refresh() {
    const std::string longName = trimmed(m_long.get_text().raw());
    const bool named = !longName.empty();
    // What onboarding fills the short name in with: the one an empty one saves.
    m_short.set_placeholder_text(ui::validUtf8(derivedShort(longName, m_offer.shortMaxBytes, m_offer.shortFallback)));
    const bool longFits = fits(m_long, m_longRow, m_offer.longMaxBytes);
    const bool shortFits = fits(m_short, m_shortRow, m_offer.shortMaxBytes);
    const int region = m_region.get_active_row_number();
    const int role = m_role.get_active_row_number();
    const bool regionPicked = region >= 0 && region < (int)m_offer.regions.size();
    const bool rolePicked = role >= 0 && role < (int)m_offer.roles.size();
    // onboardingRegionWarnUpdate()'s warning, for an amateur band.
    m_regionRow.subtitle->set_text(regionPicked && m_offer.regions[region].hamBand
                                       ? "Needs an antenna and front end for this band"
                                       : "Where the radio is used, which sets its band");
    m_import.set_sensitive(!m_busy);
    m_save->set_sensitive(!m_busy && named && longFits && shortFits && regionPicked && rolePicked);
}

void SetupDialog::save() {
    if (!m_save->is_sensitive()) return;
    corehost::SetupAnswer answer;
    answer.longName = trimmed(m_long.get_text().raw());
    answer.shortName = trimmed(m_short.get_text().raw());
    answer.region = m_offer.regions[m_region.get_active_row_number()].code;
    answer.role = m_offer.roles[m_role.get_active_row_number()].value;
    m_busy = true;
    m_error.hide();
    refresh();
    corehost::setUp(std::move(answer));
}
