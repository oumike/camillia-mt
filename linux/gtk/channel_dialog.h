// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's channel editor: one slot's name, key and traffic, as the LVGL
// channel editor (src/ui/10_cfg_channels.inc) sets them, and what only web
// config sets there besides: whether the slot is on, and its MQTT traffic.
// Saved whole (corehost::saveChannel()), and closed once the core has saved
// it.
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/dialog.h>
#include <gtkmm/entry.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/switch.h>
#include <gtkmm/window.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core_host.h"

class ChannelDialog : public Gtk::Dialog {
public:
    ChannelDialog(Gtk::Window &parent, const corehost::ChannelSetting &channel,
                  const corehost::ChannelSettingsChanged &context);

    int slot() const { return m_slot; }
    // What came of the save: closed, or why not.
    void result(const std::string &error);

private:
    // The encryption list's entries, in order: the four the LVGL editor makes,
    // then a key it does not (from a config file or web config), if there is one.
    enum KeyType { kNone, kDefault, kAes128, kAes256, kOther, kKeyTypes };

    struct Row {
        Gtk::Label *subtitle = nullptr;
        Gtk::Label *error = nullptr;
    };

    static KeyType typeOf(const std::vector<uint8_t> &key);
    Gtk::ListBox &group(const char *heading);
    // `below`: the control goes under the title, the width of the row.
    Row addRow(Gtk::ListBox &list, const char *title, const std::string &subtitle, Gtk::Widget &control,
               std::function<void()> activate, bool below = false);
    void fillTypes();
    void onType();
    void onKeyEdited();
    void newKey();
    void setKey(const std::vector<uint8_t> &key);
    void showError(const std::string &error);
    void refresh();
    void save();

    const int   m_slot;
    const bool  m_licensed;
    std::string m_keyText;                               // as the core sent it
    std::array<std::vector<uint8_t>, kKeyTypes> m_keys;   // the last of each type, kept for going back to
    std::vector<uint8_t> m_key;                           // the key entered, while m_keyValid
    bool m_keyValid = true;
    bool m_aeadWanted = false;   // kept while there is no key to use it with
    bool m_updating = false;
    bool m_saving = false;
    bool m_rollIcon = false;   // the key's "New random key" icon is up
    std::map<Gtk::ListBoxRow *, std::function<void()>> m_activate;

    Gtk::ScrolledWindow m_scroll;
    Gtk::Box            m_page{Gtk::ORIENTATION_VERTICAL};
    Gtk::Entry          m_name;
    Gtk::Switch         m_enabled;
    Gtk::ComboBoxText   m_type;
    Gtk::Entry          m_keyEntry;
    Gtk::Switch         m_aead;
    Gtk::Switch         m_share;
    Gtk::ComboBoxText   m_hops;
    Gtk::Switch         m_uplink;
    Gtk::Switch         m_downlink;
    Gtk::Label          m_error;
    Gtk::Button        *m_save = nullptr;
    Row m_nameRow, m_typeRow, m_keyRow, m_aeadRow;
};
