// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's window: the channels down the side and the conversation
// picked beside them, after a boot screen while the core starts.
#include <gtkmm/applicationwindow.h>
#include <gtkmm/box.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/paned.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/spinner.h>
#include <gtkmm/stack.h>

#include <memory>
#include <string>
#include <vector>

#include "chat_view.h"
#include "core_host.h"

class ConversationRow;

class MainWindow : public Gtk::ApplicationWindow {
public:
    MainWindow();
    ~MainWindow() override;
    // An event from the core, on the GTK main thread.
    void apply(const corehost::CoreEvent &ev);

private:
    void showSubtitle();
    void setChannels(const std::vector<corehost::ChannelInfo> &channels);
    void selectConversation(const corehost::ConversationId &conv, const std::string &name);

    Gtk::HeaderBar m_header;
    Gtk::Stack     m_stack;
    Gtk::Box       m_boot{Gtk::ORIENTATION_VERTICAL, 12};
    Gtk::Spinner   m_spinner;
    Gtk::Label     m_bootTitle;
    Gtk::Label     m_bootStep;
    Gtk::Paned     m_paned{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::ScrolledWindow m_sideScroll;
    Gtk::ListBox   m_sidebar;
    ChatView       m_chat;

    bool               m_started = false;
    corehost::NodeName m_self;
    bool               m_radioReady = false;
    int                m_nodeCount = 0;
    corehost::ConversationId m_conv;
    bool                     m_haveConv = false;
    std::vector<corehost::ChannelInfo> m_channels;   // as last sent
    bool m_updatingSidebar = false;
    // The sidebar's rows, owned here like ChatView's.
    std::vector<std::unique_ptr<ConversationRow>> m_rows;
};
