// SPDX-License-Identifier: GPL-3.0-or-later
#include "channel_dialog.h"

#include <errno.h>
#include <sys/random.h>

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <glibmm/base64.h>
#include <gtkmm/frame.h>

#include <algorithm>
#include <utility>

#include "ui_util.h"

namespace {

constexpr int    kDefaultWidth = 520;
constexpr int    kDefaultMaxHeight = 480;
constexpr size_t kAes128Bytes = 16;
constexpr size_t kAes256Bytes = 32;

// From the kernel's random source, as esp_fill_random() fills the LVGL
// editor's keys. Empty if it gave none.
std::vector<uint8_t> randomKey(size_t n) {
    std::vector<uint8_t> key(n);
    size_t got = 0;
    while (got < n) {
        const ssize_t r = getrandom(key.data() + got, n - got, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return {};
        got += (size_t)r;
    }
    return key;
}

std::string base64(const std::vector<uint8_t> &key) {
    return Glib::Base64::encode(std::string(key.begin(), key.end()));
}

std::string trimmed(const std::string &s) {
    const char *space = " \t\r\n";
    const size_t a = s.find_first_not_of(space);
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(space) - a + 1);
}

}  // namespace

ChannelDialog::ChannelDialog(Gtk::Window &parent, const corehost::ChannelSetting &channel,
                             const corehost::ChannelSettingsChanged &context)
    : Gtk::Dialog(channel.slot == 0 ? std::string("Primary Channel") : "Channel " + std::to_string(channel.slot),
                  parent, Gtk::DIALOG_MODAL | Gtk::DIALOG_USE_HEADER_BAR),
      m_slot(channel.slot),
      m_licensed(context.licensed),
      m_keyText(channel.key) {
    add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    m_save = add_button("_Save", Gtk::RESPONSE_ACCEPT);
    m_save->get_style_context()->add_class("suggested-action");
    set_default_response(Gtk::RESPONSE_ACCEPT);

    int width = kDefaultWidth, maxHeight = kDefaultMaxHeight;
    if (auto display = Gdk::Display::get_default()) {
        auto monitor = display->get_primary_monitor();
        if (!monitor && display->get_n_monitors() > 0) monitor = display->get_monitor(0);
        if (monitor) {
            Gdk::Rectangle area;
            monitor->get_workarea(area);
            width = std::min(width, area.get_width() * 9 / 10);
            maxHeight = area.get_height() * 3 / 4;
        }
    }
    set_default_size(width, -1);
    m_page.get_style_context()->add_class("cam-pref-page");
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.set_propagate_natural_height(true);
    m_scroll.set_max_content_height(maxHeight);
    m_scroll.add(m_page);
    get_content_area()->pack_start(m_scroll, true, true);

    const auto toggles = [](Gtk::Switch &s) { return [&s] { s.set_active(!s.get_active()); }; };

    Gtk::ListBox &channelGroup = group("Channel");
    m_name.set_max_length((int)corehost::kChannelNameMaxBytes);   // characters; the bytes are checked too
    m_name.set_width_chars(14);
    m_name.set_activates_default(true);
    m_name.property_truncate_multiline() = true;
    m_name.set_placeholder_text(m_slot == 0 ? ui::validUtf8(context.primaryName) : Glib::ustring("Unused"));
    m_name.set_text(ui::validUtf8(channel.name));
    m_name.signal_changed().connect([this] { refresh(); });
    m_nameRow = addRow(channelGroup, "Name",
                       m_slot == 0 && context.nameSetsFrequency ? "The name also picks the radio's frequency"
                                                                : "Nodes share a channel by its name and key",
                       m_name, [this] { m_name.grab_focus(); });
    if (m_slot > 0) {
        m_enabled.set_active(channel.enabled);
        addRow(channelGroup, "Enabled", "Off keeps it set up, but out of the chat", m_enabled, toggles(m_enabled));
    }

    std::vector<uint8_t> key;
    corehost::decodeChannelKey(channel.key, key);
    m_keys[kNone] = {0x00};
    m_keys[kDefault] = {0x01};
    const KeyType type = typeOf(key);
    if (type != kNone && type != kDefault) m_keys[type] = key;
    m_key = key;
    fillTypes();
    m_type.signal_changed().connect([this] { onType(); });
    m_typeRow = addRow(channelGroup, "Encryption", "", m_type, [this] { m_type.popup(); });

    m_keyEntry.set_width_chars(24);
    m_keyEntry.set_activates_default(true);
    m_keyEntry.property_truncate_multiline() = true;
    m_keyEntry.set_placeholder_text("None");
    m_keyEntry.set_text(ui::validUtf8(channel.key));
    m_keyEntry.signal_changed().connect([this] { onKeyEdited(); });
    m_keyEntry.signal_icon_release().connect([this](Gtk::EntryIconPosition pos, const GdkEventButton *) {
        if (pos == Gtk::ENTRY_ICON_SECONDARY) newKey();
    });
    m_keyRow = addRow(channelGroup, "Key", "In base64, as Meshtastic shares it", m_keyEntry,
                      [this] { m_keyEntry.grab_focus(); }, true);

    m_aeadWanted = channel.aead;
    m_aead.property_active().signal_changed().connect([this] {
        if (!m_updating) m_aeadWanted = m_aead.get_active();
    });
    m_aeadRow = addRow(channelGroup, "AEAD", "", m_aead, toggles(m_aead));

    Gtk::ListBox &traffic = group("Traffic");
    m_share.set_active(channel.shareLocation);
    addRow(traffic, "Share Location",
           context.sharingLocation ? "Sends this node's position on it" : "Used when Share Location is on", m_share,
           toggles(m_share));
    m_hops.append(ui::validUtf8("Default (" + std::to_string(context.hopLimit) + ")"));
    m_hops.append("0 (direct only)");
    for (int i = 1; i <= 7; i++) m_hops.append(std::to_string(i));
    m_hops.set_active(channel.hopLimit < 0 ? 0 : std::min(channel.hopLimit, 7) + 1);
    addRow(traffic, "Hop Limit", "How many times its messages may be relayed", m_hops, [this] { m_hops.popup(); });
    m_uplink.set_active(channel.uplink);
    addRow(traffic, "MQTT Uplink", context.mqtt ? "Sends its traffic to the broker" : "Used when MQTT Bridge is on",
           m_uplink, toggles(m_uplink));
    m_downlink.set_active(channel.downlink);
    addRow(traffic, "MQTT Downlink",
           context.mqtt ? "Brings the broker's traffic for it onto LoRa" : "Used when MQTT Bridge is on", m_downlink,
           toggles(m_downlink));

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
        else hide();
    });
    // Closed, it is only hidden: its owner drops it.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    refresh();
    m_scroll.show_all();
}

void ChannelDialog::result(const std::string &error) {
    if (!m_saving) return;
    m_saving = false;
    if (error.empty()) {
        hide();
        return;
    }
    showError(error);
    refresh();
}

void ChannelDialog::showError(const std::string &error) {
    m_error.set_text(ui::validUtf8(error));
    m_error.show();
    m_scroll.get_vadjustment()->set_value(0);
}

ChannelDialog::KeyType ChannelDialog::typeOf(const std::vector<uint8_t> &key) {
    if (key.empty() || (key.size() == 1 && key[0] == 0x00)) return kNone;
    if (key.size() == 1 && key[0] == 0x01) return kDefault;
    if (key.size() == kAes128Bytes) return kAes128;
    if (key.size() == kAes256Bytes) return kAes256;
    return kOther;
}

Gtk::ListBox &ChannelDialog::group(const char *heading) {
    auto *label = Gtk::manage(new Gtk::Label(heading));
    label->set_xalign(0.0f);
    label->get_style_context()->add_class("cam-pref-group");
    if (m_page.get_children().empty()) label->get_style_context()->add_class("cam-first");
    auto *frame = Gtk::manage(new Gtk::Frame);
    auto *list = Gtk::manage(new Gtk::ListBox);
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

ChannelDialog::Row ChannelDialog::addRow(Gtk::ListBox &list, const char *title, const std::string &subtitle,
                                         Gtk::Widget &control, std::function<void()> activate, bool below) {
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
    auto *line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
    line->pack_start(*text, true, true);
    if (below) {
        auto *column = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
        column->pack_start(*line, false, false);
        column->pack_start(control, false, false);
        column->pack_start(*r.error, false, false);
        row->add(*column);
    } else {
        text->pack_start(*r.error, false, false);
        control.set_valign(Gtk::ALIGN_CENTER);
        line->pack_end(control, false, false);
        row->add(*line);
    }
    list.add(*row);
    m_activate[row] = [&control, activate = std::move(activate)] {
        if (control.is_sensitive()) activate();
    };
    return r;
}

// The list, with a key off it (kOther) last when there is one.
void ChannelDialog::fillTypes() {
    const bool was = m_updating;
    m_updating = true;
    m_type.remove_all();
    for (const char *label : {"None", "Default key", "AES-128", "AES-256"}) m_type.append(label);
    if (!m_keys[kOther].empty()) m_type.append(ui::validUtf8(corehost::channelKeyLabel(m_keys[kOther])));
    m_type.set_active(typeOf(m_key));
    m_updating = was;
}

// A type picked: the key last entered for it, or for AES a new one, as the LVGL
// editor rolls one (chanEditApplyEncType()).
void ChannelDialog::onType() {
    if (m_updating) return;
    const int idx = m_type.get_active_row_number();
    if (idx < 0 || idx >= kKeyTypes) return;
    std::vector<uint8_t> &key = m_keys[idx];
    if (key.empty() && (idx == kAes128 || idx == kAes256)) key = randomKey(idx == kAes256 ? kAes256Bytes : kAes128Bytes);
    if (key.empty()) {
        showError("No new key: the system gave no random bytes");
        fillTypes();
        return;
    }
    setKey(key);
}

// A key typed or pasted: the list follows what it is.
void ChannelDialog::onKeyEdited() {
    if (m_updating) return;
    std::vector<uint8_t> key;
    m_keyValid = corehost::decodeChannelKey(m_keyEntry.get_text().raw(), key);
    if (m_keyValid) {
        m_key = key;
        const KeyType type = typeOf(key);
        const bool listChanges = type == kOther && key != m_keys[kOther];
        if (type != kNone && type != kDefault) m_keys[type] = key;
        if (listChanges) {
            fillTypes();
        } else {
            const bool was = m_updating;
            m_updating = true;
            m_type.set_active(type);
            m_updating = was;
        }
    }
    refresh();
}

void ChannelDialog::newKey() {
    const int idx = m_type.get_active_row_number();
    if (idx != kAes128 && idx != kAes256) return;
    std::vector<uint8_t> key = randomKey(idx == kAes256 ? kAes256Bytes : kAes128Bytes);
    if (key.empty()) {
        showError("No new key: the system gave no random bytes");
        return;
    }
    m_keys[idx] = key;
    setKey(key);
}

void ChannelDialog::setKey(const std::vector<uint8_t> &key) {
    m_key = key;
    m_keyValid = true;
    const bool was = m_updating;
    m_updating = true;
    m_keyEntry.set_text(base64(key));
    m_updating = was;
    refresh();
}

// What follows from the entries: notes, errors, what can be changed, and
// whether it can be saved.
void ChannelDialog::refresh() {
    const bool was = m_updating;
    m_updating = true;

    const size_t nameBytes = trimmed(m_name.get_text().raw()).size();
    const bool nameFits = nameBytes <= corehost::kChannelNameMaxBytes;
    m_nameRow.error->set_text("Too long: " + std::to_string(nameBytes) + " bytes, and it holds " +
                              std::to_string(corehost::kChannelNameMaxBytes) +
                              ". Accented letters and emoji take two to four bytes each.");
    m_nameRow.error->set_visible(!nameFits);
    if (nameFits) m_name.get_style_context()->remove_class("error");
    else m_name.get_style_context()->add_class("error");

    const KeyType type = typeOf(m_key);
    const char *typeNote = "Only nodes given its key can read it";
    if (m_licensed) typeNote = "No keys while licensed";
    else if (type == kNone) typeNote = "Anyone can read it";
    else if (m_key.size() == 1) typeNote = "Any Meshtastic node can read it";   // the default key, or one off it
    m_typeRow.subtitle->set_text(typeNote);
    m_type.set_sensitive(!m_licensed);
    m_keyEntry.set_sensitive(!m_licensed);

    m_keyRow.error->set_text("Not a key: enter base64, of up to 32 bytes");
    m_keyRow.error->set_visible(!m_licensed && !m_keyValid);
    if (m_licensed || m_keyValid) m_keyEntry.get_style_context()->remove_class("error");
    else m_keyEntry.get_style_context()->add_class("error");
    const int shown = m_type.get_active_row_number();
    const bool rolls = !m_licensed && (shown == kAes128 || shown == kAes256);
    if (rolls != m_rollIcon) {
        m_rollIcon = rolls;
        if (rolls) {
            m_keyEntry.set_icon_from_icon_name("view-refresh-symbolic", Gtk::ENTRY_ICON_SECONDARY);
            m_keyEntry.set_icon_tooltip_text("New random key", Gtk::ENTRY_ICON_SECONDARY);
        } else {
            m_keyEntry.unset_icon(Gtk::ENTRY_ICON_SECONDARY);
        }
    }

    // Shown off where there is no key for it, as the core then stores it.
    const bool aeadUsable = !m_licensed && m_keyValid && type != kNone;
    m_aead.set_sensitive(aeadUsable);
    m_aead.set_active(aeadUsable && m_aeadWanted);
    m_aeadRow.subtitle->set_text(m_licensed ? "No keys while licensed"
                                 : aeadUsable ? "Authenticated encryption: every node on it needs it on, and "
                                                "nodes before 2.8.1 stop hearing it"
                                              : "Needs a key");

    m_save->set_sensitive(!m_saving && nameFits && (m_licensed || m_keyValid));
    m_updating = was;
}

void ChannelDialog::save() {
    if (m_saving) return;
    corehost::ChannelSetting c;
    c.slot = m_slot;
    c.name = trimmed(m_name.get_text().raw());
    c.enabled = m_slot == 0 || m_enabled.get_active();
    c.key = m_licensed ? m_keyText : base64(m_key);
    c.aead = m_aeadWanted;
    c.shareLocation = m_share.get_active();
    const int hops = m_hops.get_active_row_number();
    c.hopLimit = hops <= 0 ? -1 : hops - 1;
    c.uplink = m_uplink.get_active();
    c.downlink = m_downlink.get_active();
    m_saving = true;
    m_error.hide();
    refresh();
    corehost::saveChannel(std::move(c));
}
