// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A conversation: its messages as bubbles, oldest at the top, over the
// composer. It shows what the core sends (corehost::ChatHistory) and sends
// with corehost::send().
#include <gtkmm/box.h>
#include <gtkmm/dialog.h>
#include <gtkmm/button.h>
#include <gtkmm/entry.h>
#include <gtkmm/gesturemultipress.h>
#include <gtkmm/infobar.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/menu.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/scrolledwindow.h>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core_host.h"

class MessageRow;

class ChatView : public Gtk::Box {
public:
    ChatView();
    ~ChatView() override;

    // Empty until the conversation's ChatHistory comes. `name` is for the
    // composer's placeholder.
    // global: the Global channel, which sends without the radio.
    void showConversation(const corehost::ConversationId &conv, const std::string &name,
                          bool global = false);
    // From the core. `active`: the window is, so what is new is being read.
    void setHistory(const corehost::ChatHistory &h, bool active);
    void setSendResult(const corehost::SendResult &r);
    void setRadioReady(bool ready);
    // The nodes advertising a new key not yet accepted (NodeInfo::keyChanged):
    // the conversation with one says so.
    void setKeyChanges(std::set<uint32_t> nodes);
    void focusComposer();
    // Its key change's Review, for the node.
    sigc::signal<void, uint32_t> &signal_review_key() { return m_signalReviewKey; }
    // Message Actions' node rows for a message's sender, appended to its menu
    // by whoever keeps the nodes. `inDirect`: the conversation is with it.
    using NodeItems = std::function<void(Gtk::Menu &menu, uint32_t node, bool inDirect)>;
    void setNodeItems(NodeItems items) { m_nodeItems = std::move(items); }
    // The answer to the Message Info a message's menu asked for.
    void showMessageInfo(const corehost::MessageInfo &info);

private:
    struct Item;

    std::vector<Item> buildItems(bool active);
    void              showItems(const std::vector<Item> &items);
    static std::string signature(const Item &it);
    std::unique_ptr<MessageRow> buildRow(const Item &it);
    void rebuild();

    // `link`: the address of the link it was opened on, if any.
    void popupMenu(const MessageRow &row, const GdkEvent *trigger, const std::string &link);
    void startReply(uint32_t packetId, const std::string &name, const std::string &text);
    void cancelReply();
    void react(uint32_t packetId, const char *emoji);
    void reactOther(uint32_t packetId);
    void onSend();
    void submit(corehost::SendRequest req);
    void confirmMayday(corehost::SendRequest req);
    void showError(const std::string &text);
    void updateComposer();
    void updateKeyBar();
    void scrollToBottom();

    corehost::ConversationId m_conv;
    bool                     m_haveConv = false;
    std::string              m_name;
    corehost::ChatHistory    m_history;   // as last shown
    bool                     m_haveHistory = false;
    // The "New messages" line: above the first message not seen when the
    // conversation was opened, or when the window was not active as it came.
    bool        m_dividerDecided = false;
    std::string m_dividerKey;
    bool        m_stick = true;           // keep the newest message in view
    bool        m_dark = false;           // the theme the names were coloured for
    std::map<std::pair<bool, uint32_t>, std::string> m_drafts;
    std::set<uint32_t> m_keyChanges;

    Gtk::InfoBar        m_keyBar;   // the node's key changed
    Gtk::Label          m_keyText;
    Gtk::ScrolledWindow m_scroll;
    Gtk::ListBox        m_list;
    Gtk::Label          m_empty;
    Glib::RefPtr<Gtk::GestureMultiPress> m_press;
    std::unique_ptr<Gtk::Menu> m_menu;

    Gtk::InfoBar m_error;
    Gtk::Label   m_errorText;
    Gtk::Box     m_replyBar{Gtk::ORIENTATION_HORIZONTAL, 6};
    Gtk::Label   m_replyText;
    Gtk::Button  m_replyCancel;
    Gtk::Box     m_composer{Gtk::ORIENTATION_HORIZONTAL, 6};
    Gtk::Entry   m_entry;
    Gtk::Label   m_counter;
    Gtk::Button  m_send;

    bool                  m_radioReady = true;
    bool                  m_global = false;   // the conversation is Global
    bool canSend() const { return m_radioReady || m_global; }
    uint32_t              m_replyTo = 0;
    uint32_t              m_nextSendId = 0;
    bool                  m_inFlight = false;
    corehost::SendRequest m_pending;
    std::unique_ptr<Gtk::MessageDialog> m_mayday;
    sigc::signal<void, uint32_t> m_signalReviewKey;
    NodeItems             m_nodeItems;
    // The Message Info asked for, and an MECP message's text as sent.
    uint32_t              m_infoFrom = 0, m_infoPacket = 0;
    std::string           m_infoRaw;
    std::unique_ptr<Gtk::MessageDialog> m_info;
    std::unique_ptr<Gtk::Dialog>        m_otherReaction;

    // In display order. Owned here rather than by the list, so a row can be
    // taken out and dropped without GTK's help; declared after m_list and
    // cleared first in the destructor regardless.
    std::vector<std::unique_ptr<MessageRow>> m_rows;
};
