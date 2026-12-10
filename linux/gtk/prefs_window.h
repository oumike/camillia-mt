// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's Preferences: the settings the core sends
// (corehost::SettingsChanged), a page of them each down the side, in groups,
// each changed where it is shown. The core makes each change and answers
// (corehost::SettingResult); one that restarts Camillia, or carries a warning,
// is asked about first. A channel is changed in an editor of its own
// (ChannelDialog), from the core's corehost::ChannelSettingsChanged, what to
// clear of the messages and nodes is picked in a question of its own, the
// file a config is exported to or imported from in a file chooser, and a
// community preset from a list of those the core offers, asked about before
// it is applied.
#include <gtkmm/box.h>
#include <gtkmm/dialog.h>
#include <gtkmm/filechooserdialog.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/separator.h>
#include <gtkmm/stack.h>
#include <gtkmm/stacksidebar.h>
#include <gtkmm/window.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core_host.h"

class ChannelDialog;
class SettingRow;

class PrefsWindow : public Gtk::Window {
public:
    explicit PrefsWindow(Gtk::Window &parent);
    ~PrefsWindow() override;

    // From the core.
    void setSettings(const std::vector<corehost::Setting> &settings);
    void showResult(const corehost::SettingResult &result);
    void setChannels(const corehost::ChannelSettingsChanged &channels);
    void showChannelResult(const corehost::ChannelResult &result);
    void showCommunityPresets(const corehost::CommunityPresets &offer);
    void showCommunityPresetResult(const corehost::CommunityPresetResult &result);

private:
    void build(const std::vector<corehost::Setting> &settings);
    // A row's change: made at once, or once it is agreed to.
    void request(int id, const corehost::SettingChange &change, const std::string &shown);
    SettingRow *rowFor(int id);
    void openChannel(int slot);
    void openClearData();
    // The file a row's change acts on, which the change then carries.
    void chooseConfigFile(int id);
    void confirmCommunityPreset(const corehost::CommunityPresetOffer &preset);
    // Why a community preset cannot be picked or was not applied.
    void showCommunityNote(const std::string &title, const std::string &why);
    void closing();
    bool onKey(GdkEventKey *e);

    Gtk::HeaderBar    m_header;
    Gtk::Box          m_box{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::StackSidebar m_sidebar;
    Gtk::Separator    m_separator{Gtk::ORIENTATION_VERTICAL};
    Gtk::Stack        m_pages;
    std::vector<corehost::Setting> m_settings;   // as last sent
    std::map<int, SettingRow *>    m_rows;       // by id; the pages own them
    std::unique_ptr<Gtk::MessageDialog> m_confirm;
    std::unique_ptr<Gtk::FileChooserDialog> m_chooser;
    std::string m_configFolder;                           // the folder last picked from, for the next
    corehost::ChannelSettingsChanged m_channels;          // as last sent
    std::unique_ptr<ChannelDialog>   m_channelDialog;     // made for each slot opened
    std::unique_ptr<Gtk::Dialog>        m_community;          // the community presets to pick from
    std::unique_ptr<Gtk::MessageDialog> m_communityConfirm;   // over m_community
    std::unique_ptr<Gtk::MessageDialog> m_communityNote;
    std::vector<corehost::CommunityPresetOffer> m_communityOffer;   // as in m_community
    int m_communityPicked = -1;   // the preset picked last, picked again next time
};
