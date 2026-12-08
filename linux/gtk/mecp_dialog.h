// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The LVGL Tools screen's MECP form (src/ui/18_live_tools_mecp.inc) as a
// dialog: an MECP message, its severity, one or two codes, the person count,
// this node's position and the time and a note, sent on a channel; or the
// distress beacon, or a drill of it, started on one, or stopped. A MAYDAY, and
// a MAYDAY beacon, is asked about first. Made from the core's MecpForm each
// time it opens.
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/dialog.h>
#include <gtkmm/entry.h>
#include <gtkmm/grid.h>
#include <gtkmm/label.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/window.h>

#include <memory>
#include <string>
#include <vector>

#include "core_host.h"

class MecpDialog : public Gtk::Dialog {
public:
    // The channels to send on: the chat's.
    MecpDialog(Gtk::Window &parent, const corehost::MecpForm &form,
               const std::vector<corehost::ChannelInfo> &channels);
    // The beacon as it is now: the actions offered follow it.
    void setBeacon(const corehost::MecpBeacon &beacon);

private:
    enum class Action { Compose, Beacon, Drill, Stop };

    Action action() const;
    int channel() const;
    // "#Name", as the chat writes a channel.
    std::string channelName(int slot) const;
    void fillActions(Action keep);
    void fillCodes(Gtk::ComboBoxText &codes, int category);
    void addRow(int row, Gtk::Label &label, const char *text, Gtk::Widget &control);
    // The rows the action takes, as mecpFieldShown() picks them, and the
    // button named for it.
    void layout();
    corehost::MecpMessage message() const;
    void onResponse(int response);
    void confirmBeacon(int channel);
    void confirmMayday(corehost::MecpMessage msg);

    corehost::MecpForm       m_form;
    std::vector<Action>      m_actions;   // the action list's, in its order
    std::vector<int>         m_slots;     // the channel list's
    std::vector<std::string> m_names;     // the same channels' names
    bool                     m_filling = false;
    Gtk::Box          m_page{Gtk::ORIENTATION_VERTICAL};
    Gtk::Grid         m_grid;
    Gtk::Label        m_actionLabel, m_severityLabel, m_cat1Label, m_code1Label, m_cat2Label, m_code2Label;
    Gtk::Label        m_peopleLabel, m_positionLabel, m_noteLabel, m_channelLabel;
    Gtk::ComboBoxText m_action, m_severity, m_cat1, m_code1, m_cat2, m_code2, m_people, m_position, m_channel;
    Gtk::Entry        m_note;
    Gtk::Label        m_about;          // what a beacon action does
    Gtk::Label        m_positionNote;   // what of the position and time is not known
    Gtk::Button      *m_go = nullptr;   // Send, Start or Stop
    std::unique_ptr<Gtk::MessageDialog> m_confirm;
};
