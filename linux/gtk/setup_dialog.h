// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's first-start setup: what the LVGL apps' onboarding asks
// (src/ui/23_ota_onboarding.inc), on one page. The node's names, its region
// and its role, saved by corehost::setUp(), or a saved config to take them all
// from instead, by corehost::importSetup(). Either restarts Camillia. As
// onboarding cannot be passed by, closing it quits.
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/dialog.h>
#include <gtkmm/entry.h>
#include <gtkmm/filechooserdialog.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/window.h>

#include <functional>
#include <map>
#include <memory>
#include <string>

#include "core_host.h"

class SetupDialog : public Gtk::Dialog {
public:
    // quit: what its Quit, Escape and closing it do.
    SetupDialog(Gtk::Window &parent, const corehost::SetupOffer &offer, std::function<void()> quit);

    // Why the save or the import did not restart Camillia.
    void failed(const std::string &error);

private:
    struct Row {
        Gtk::Label *subtitle = nullptr;
        Gtk::Label *error = nullptr;
    };

    Gtk::ListBox &group(const char *heading);
    Row addRow(Gtk::ListBox &list, const char *title, const std::string &subtitle, Gtk::Widget &control,
               std::function<void()> activate);
    void addImport();
    void chooseFile();
    bool fits(Gtk::Entry &entry, const Row &row, size_t maxBytes);
    void showError(const std::string &error);
    void refresh();
    void save();

    const corehost::SetupOffer m_offer;
    const std::function<void()> m_quit;
    bool m_busy = false;   // saving or importing, until the restart or failed()
    std::map<Gtk::ListBoxRow *, std::function<void()>> m_activate;

    Gtk::ScrolledWindow m_scroll;
    Gtk::Box            m_page{Gtk::ORIENTATION_VERTICAL};
    Gtk::Label          m_intro;
    Gtk::Label          m_error;
    Gtk::Entry          m_long;
    Gtk::Entry          m_short;
    Gtk::ComboBoxText   m_region;
    Gtk::ComboBoxText   m_role;
    Gtk::Button         m_import{"Import\u2026"};
    Gtk::Button        *m_save = nullptr;
    std::unique_ptr<Gtk::FileChooserDialog> m_chooser;
    Row m_longRow, m_shortRow, m_regionRow;
};
