// SPDX-License-Identifier: GPL-3.0-or-later
#include "chat_view.h"

#include <gdk/gdkkeysyms.h>
#include <glib-object.h>
#include <glibmm/main.h>
#include <glibmm/markup.h>
#include <gtkmm/clipboard.h>
#include <gtkmm/menuitem.h>
#include <gtkmm/separator.h>
#include <gtkmm/separatormenuitem.h>
#include <gtkmm/window.h>

#include <functional>
#include <unordered_map>
#include <utility>

#include "ui_util.h"

namespace {

using corehost::ChatMessage;
using corehost::SendRequest;
using corehost::SendResult;

// The reactions Message Actions offers, in its order (kTapbackTray in
// src/ui/01_core.inc, CHAT_TAPS in the web config).
const char *const kTapbacks[] = {"\U0001F44D", "\U0001F44E", "\U0000203C",
                                 "\U00002753", "\U0001F602", "\U0001F622"};

// One sender's messages this close together share its name.
constexpr uint32_t kGroupSeconds = 5 * 60;
// The byte counter shows from here on.
constexpr size_t kCounterFrom = 150;

std::string esc(const std::string &s) {
    return Glib::Markup::escape_text(ui::validUtf8(s)).raw();
}

bool blank(const std::string &s) {
    return s.find_first_not_of(" \t\r\n") == std::string::npos;
}

// What a message's bubble says: an MECP message read out, a notice without
// the "! " the stores mark it with.
std::string shownText(const ChatMessage &m) {
    if (!m.decoded.empty()) return m.decoded;
    if (m.notice && m.text.compare(0, 2, "! ") == 0) return m.text.substr(2);
    return m.text;
}

const char *ackMark(core::AckState a) {
    switch (a) {
        case core::AckState::Pending:    return "…";
        case core::AckState::AckedRelay: return "✓";
        case core::AckState::Acked:      return "✓✓";
        case core::AckState::Naked:      return "✕ Not delivered";
        case core::AckState::TxFailed:   return "✕ Not sent";
        default:                         return "";
    }
}

const char *ackTip(core::AckState a) {
    switch (a) {
        case core::AckState::Pending:    return "Sent; no node has confirmed it yet";
        case core::AckState::AckedRelay: return "Another node passed it on";
        case core::AckState::Acked:      return "Delivered";
        case core::AckState::Naked:      return "A node reported that it could not be delivered";
        case core::AckState::TxFailed:   return "The radio could not send it";
        default:                         return "";
    }
}

bool failed(core::AckState a) {
    return a == core::AckState::Naked || a == core::AckState::TxFailed;
}

void setClass(Gtk::Widget &w, const char *cls, bool on) {
    auto ctx = w.get_style_context();
    if (on) ctx->add_class(cls);
    else ctx->remove_class(cls);
}

// The address of the link at (x, y) in `from`'s coordinates, when that is in
// the label. A label knows the link under the pointer only once it is clicked.
std::string linkAt(Gtk::Label &body, Gtk::Widget &from, double x, double y) {
    int lx = 0, ly = 0;
    if (!from.translate_coordinates(body, (int)x, (int)y, lx, ly)) return {};
    const Gtk::Allocation a = body.get_allocation();
    if (lx < 0 || ly < 0 || lx >= a.get_width() || ly >= a.get_height()) return {};
    // Where the text is drawn, as GtkLabel's own get_layout_index() finds it.
    int ox = 0, oy = 0;
    body.get_layout_offsets(ox, oy);
    int index = 0, trailing = 0;
    if (!body.get_layout()->xy_to_index((lx - (ox - a.get_x())) * PANGO_SCALE,
                                        (ly - (oy - a.get_y())) * PANGO_SCALE, index, trailing)) {
        return {};
    }
    for (const ui::Link &l : ui::findLinks(body.get_text().raw())) {
        if ((size_t)index >= l.start && (size_t)index < l.end) return l.href;
    }
    return {};
}

Gtk::Label *label(const char *cls) {
    auto *l = Gtk::manage(new Gtk::Label());
    l->set_xalign(0.0f);
    if (cls) l->get_style_context()->add_class(cls);
    return l;
}

}  // namespace

// One message, with the date and "New messages" lines that go above it.
class MessageRow : public Gtk::ListBoxRow {
public:
    std::string key;
    std::string sig;
    ChatMessage msg;
    std::string shown;    // what the bubble says
    std::string name;     // the sender's
    Gtk::Label *body = nullptr;
};

struct ChatView::Item {
    const ChatMessage *msg = nullptr;
    std::string key;      // the same for the message in every history
    std::string sig;      // changes when anything it shows does
    std::string name;
    std::string color;
    bool        header = false;    // the sender's name over the bubble
    bool        grouped = false;   // close under the sender's previous one
    std::string day;               // a date line above; empty for none
    bool        divider = false;
    bool        quote = false;     // answers a message
    std::string quoteName;
    std::string quoteText;         // empty: not in the history
};

ChatView::ChatView() : Gtk::Box(Gtk::ORIENTATION_VERTICAL) {
    m_list.set_selection_mode(Gtk::SELECTION_NONE);
    // Few messages sit at the bottom, over the composer, as more will.
    m_list.set_valign(Gtk::ALIGN_END);
    m_list.set_margin_bottom(8);
    m_empty.set_text("No messages yet");
    m_empty.get_style_context()->add_class("cam-dim");
    m_empty.set_margin_top(24);
    m_empty.set_margin_bottom(24);
    m_empty.set_no_show_all(true);   // shown once there is a history to be empty
    m_list.set_placeholder(m_empty);
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.set_vexpand(true);
    m_scroll.get_style_context()->add_class("cam-chat");
    m_scroll.add(m_list);

    auto adj = m_scroll.get_vadjustment();
    adj->signal_value_changed().connect([this] {
        auto a = m_scroll.get_vadjustment();
        m_stick = a->get_value() + a->get_page_size() >= a->get_upper() - 8;
    });
    adj->signal_changed().connect([this] {
        if (m_stick) scrollToBottom();
    });

    // A message's menu, from anywhere on it. Ahead of the text's own: its text
    // can be selected, and a selectable label has a menu of its own.
    m_press = Gtk::GestureMultiPress::create(m_list);
    m_press->set_button(GDK_BUTTON_SECONDARY);
    m_press->set_propagation_phase(Gtk::PHASE_CAPTURE);
    m_press->signal_pressed().connect([this](int, double x, double y) {
        auto *row = dynamic_cast<MessageRow *>(m_list.get_row_at_y((int)y));
        if (!row) return;
        const GdkEvent *trigger = m_press->get_last_event(m_press->get_current_sequence());
        m_press->set_state(Gtk::EVENT_SEQUENCE_CLAIMED);
        popupMenu(*row, trigger, row->body ? linkAt(*row->body, m_list, x, y) : std::string());
    });

    m_error.set_message_type(Gtk::MESSAGE_ERROR);
    m_error.set_show_close_button(true);
    m_errorText.set_xalign(0.0f);
    m_errorText.set_line_wrap(true);
    m_errorText.show();
    if (auto *area = dynamic_cast<Gtk::Container *>(m_error.get_content_area())) area->add(m_errorText);
    m_error.signal_response().connect([this](int) { m_error.hide(); });
    m_error.set_no_show_all(true);

    // Over the messages, for as long as the change waits: no close button.
    m_keyBar.set_message_type(Gtk::MESSAGE_WARNING);
    m_keyText.set_xalign(0.0f);
    m_keyText.set_line_wrap(true);
    m_keyText.show();
    if (auto *area = dynamic_cast<Gtk::Container *>(m_keyBar.get_content_area())) area->add(m_keyText);
    m_keyBar.add_button("_Review…", Gtk::RESPONSE_OK);
    m_keyBar.signal_response().connect([this](int) {
        if (m_haveConv && m_conv.direct) m_signalReviewKey.emit(m_conv.id);
    });
    m_keyBar.set_no_show_all(true);

    m_replyBar.get_style_context()->add_class("cam-replybar");
    m_replyText.set_xalign(0.0f);
    m_replyText.set_ellipsize(Pango::ELLIPSIZE_END);
    m_replyText.show();
    m_replyCancel.set_image_from_icon_name("window-close-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_replyCancel.set_relief(Gtk::RELIEF_NONE);
    m_replyCancel.set_tooltip_text("Cancel the reply (Esc)");
    m_replyCancel.signal_clicked().connect(sigc::mem_fun(*this, &ChatView::cancelReply));
    m_replyCancel.show();
    m_replyBar.pack_start(m_replyText, true, true);
    m_replyBar.pack_start(m_replyCancel, false, false);
    m_replyBar.set_no_show_all(true);

    m_composer.get_style_context()->add_class("cam-composer");
    m_entry.set_hexpand(true);
    g_object_set(m_entry.gobj(), "show-emoji-icon", TRUE, nullptr);
    m_entry.signal_activate().connect(sigc::mem_fun(*this, &ChatView::onSend));
    m_entry.signal_changed().connect(sigc::mem_fun(*this, &ChatView::updateComposer));
    m_entry.signal_key_press_event().connect(
        [this](GdkEventKey *e) {
            if (e->keyval != GDK_KEY_Escape || !m_replyTo) return false;
            cancelReply();
            return true;
        },
        false);
    m_counter.get_style_context()->add_class("cam-counter");
    m_counter.set_tooltip_text("A message holds 200 bytes: a letter outside English "
                               "takes two or more, an emoji four.");
    m_counter.set_no_show_all(true);
    m_send.set_label("Send");
    m_send.get_style_context()->add_class("suggested-action");
    m_send.signal_clicked().connect(sigc::mem_fun(*this, &ChatView::onSend));
    m_composer.pack_start(m_entry, true, true);
    m_composer.pack_start(m_counter, false, false);
    m_composer.pack_start(m_send, false, false);

    pack_start(m_keyBar, false, false);
    pack_start(m_scroll, true, true);
    pack_start(m_error, false, false);
    pack_start(*Gtk::manage(new Gtk::Separator()), false, false);
    pack_start(m_replyBar, false, false);
    pack_start(m_composer, false, false);

    // A theme change between light and dark recolours the names.
    signal_style_updated().connect([this] {
        if (ui::darkTheme(*this) != m_dark) rebuild();
    });
    updateComposer();
}

ChatView::~ChatView() {
    m_rows.clear();
}

void ChatView::showConversation(const corehost::ConversationId &conv, const std::string &name,
                                bool global) {
    m_global = global;
    if (m_haveConv && conv == m_conv) {
        m_name = name;
        setRadioReady(m_radioReady);
        updateKeyBar();
        return;
    }
    if (m_haveConv) m_drafts[{m_conv.direct, m_conv.id}] = m_entry.get_text().raw();
    m_conv = conv;
    m_haveConv = true;
    m_name = name;
    m_history = {};
    m_haveHistory = false;
    m_dividerDecided = false;
    m_dividerKey.clear();
    m_stick = true;
    for (auto &row : m_rows) m_list.remove(*row);
    m_rows.clear();
    m_empty.hide();   // until the history says so
    cancelReply();
    m_error.hide();
    m_entry.set_text(m_drafts[{conv.direct, conv.id}]);
    setRadioReady(m_radioReady);
    updateKeyBar();
}

void ChatView::setKeyChanges(std::set<uint32_t> nodes) {
    m_keyChanges = std::move(nodes);
    updateKeyBar();
}

// The DM screen's warning (src/ui/21_dm.inc).
void ChatView::updateKeyBar() {
    const bool changed = m_haveConv && m_conv.direct && m_keyChanges.count(m_conv.id);
    if (changed) {
        m_keyText.set_text(
            ui::validUtf8(m_name + " is advertising a new encryption key. Messages still use the old one."));
    }
    m_keyBar.set_visible(changed);
}

void ChatView::setHistory(const corehost::ChatHistory &h, bool active) {
    if (!m_haveConv || h.conv != m_conv) return;
    m_history = h;
    m_haveHistory = true;
    m_empty.show();
    showItems(buildItems(active));
}

void ChatView::rebuild() {
    if (m_haveHistory) showItems(buildItems(true));
}

std::vector<ChatView::Item> ChatView::buildItems(bool active) {
    const std::vector<ChatMessage> &msgs = m_history.messages;
    std::vector<Item> items(msgs.size());
    std::unordered_map<uint32_t, const ChatMessage *> byPacket;
    std::unordered_map<std::string, int> keyCount;
    m_dark = ui::darkTheme(*this);

    for (size_t i = 0; i < msgs.size(); i++) {
        const ChatMessage &m = msgs[i];
        Item &it = items[i];
        it.msg = &m;
        if (m.packetId) byPacket.emplace(m.packetId, &m);
        std::string key = m.packetId
            ? "p" + std::to_string(m.packetId) + "/" + std::to_string(m.sender.id)
            : "t" + std::to_string(m.epoch) + "/" + m.text;
        if (const int n = keyCount[key]++) key += "#" + std::to_string(n);
        it.key = std::move(key);
        it.name = m.mine ? "You" : ui::displayName(m.sender, m.label);
        it.color = ui::nameColor(m.sender.id, m_dark);
    }

    if (!m_dividerDecided || (!active && m_dividerKey.empty())) {
        for (const Item &it : items) {
            if (it.msg->fresh && !it.msg->mine && !it.msg->notice) {
                m_dividerKey = it.key;
                break;
            }
        }
        m_dividerDecided = true;
    }

    time_t lastDay = 0;
    const ChatMessage *prev = nullptr;
    for (Item &it : items) {
        const ChatMessage &m = *it.msg;
        if (ui::validTime(m.epoch)) {
            if (!lastDay || !ui::sameDay(lastDay, (time_t)m.epoch)) it.day = ui::dayText((time_t)m.epoch);
            lastDay = (time_t)m.epoch;
        }
        it.divider = !m_dividerKey.empty() && it.key == m_dividerKey;
        it.grouped = prev && !m.notice && !prev->notice && it.day.empty() && !it.divider &&
                     prev->mine == m.mine && (m.mine || (m.sender.id && m.sender.id == prev->sender.id)) &&
                     ui::validTime(m.epoch) && ui::validTime(prev->epoch) && m.epoch >= prev->epoch &&
                     m.epoch - prev->epoch < kGroupSeconds;
        // A conversation with a node needs no names: the window says whose it is.
        it.header = !m.mine && !m.notice && !it.grouped && !m_conv.direct;
        if (m.replyId && !m.notice) {
            it.quote = true;
            const auto found = byPacket.find(m.replyId);
            if (found != byPacket.end()) {
                const ChatMessage &q = *found->second;
                it.quoteName = q.mine ? "You" : ui::displayName(q.sender, q.label);
                it.quoteText = ui::preview(ui::validUtf8(shownText(q)), 80).raw();
            }
        }
        prev = &m;
        it.sig = signature(it);
    }
    return items;
}

std::string ChatView::signature(const Item &it) {
    const ChatMessage &m = *it.msg;
    std::string s;
    auto add = [&s](const std::string &v) {
        s += v;
        s += '\x1f';
    };
    add(it.name);
    add(it.color);
    add(it.day);
    add(it.quoteName);
    add(it.quoteText);
    add(std::string{it.header ? 'h' : '-', it.grouped ? 'g' : '-', it.divider ? 'd' : '-',
                    it.quote ? 'q' : '-', m.mine ? 'm' : '-', m.notice ? 'n' : '-',
                    m.alert ? 'a' : '-'});
    add(m.sender.shortName);
    add(m.clock);
    add(std::to_string(m.epoch));
    add(std::to_string((int)m.via) + "/" + std::to_string((int)m.ack) + "/" + std::to_string(m.severity));
    add(m.text);
    add(m.decoded);
    for (const auto &r : m.reactions) {
        add(r.emoji);
        add(r.mine ? "m" : "-");
        for (const auto &who : r.who) add(who);
        s += '\x1e';
    }
    return s;
}

// Keeps the rows that still show the same thing, so an update moves nothing
// on screen but what changed, and a selection in a message survives it.
void ChatView::showItems(const std::vector<Item> &items) {
    std::unordered_map<std::string, const Item *> wanted;
    for (const Item &it : items) wanted.emplace(it.key, &it);

    std::vector<std::unique_ptr<MessageRow>> kept;
    for (auto &row : m_rows) {
        const auto found = wanted.find(row->key);
        if (found == wanted.end() || found->second->sig != row->sig) {
            m_list.remove(*row);
        } else {
            kept.push_back(std::move(row));
        }
    }
    m_rows.clear();

    std::unordered_map<std::string, size_t> keptAt;
    for (size_t k = 0; k < kept.size(); k++) keptAt.emplace(kept[k]->key, k);
    size_t next = 0;
    for (size_t i = 0; i < items.size(); i++) {
        while (next < kept.size() && !kept[next]) next++;
        if (next < kept.size() && kept[next]->key == items[i].key) {
            m_rows.push_back(std::move(kept[next++]));
            continue;
        }
        // Not next: new, or further down, out of order, to be made again here.
        const auto found = keptAt.find(items[i].key);
        if (found != keptAt.end() && kept[found->second]) {
            m_list.remove(*kept[found->second]);
            kept[found->second].reset();
        }
        auto row = buildRow(items[i]);
        row->show_all();
        m_list.insert(*row, (int)i);
        m_rows.push_back(std::move(row));
    }
    for (; next < kept.size(); next++) {
        if (kept[next]) m_list.remove(*kept[next]);
    }
}

std::unique_ptr<MessageRow> ChatView::buildRow(const Item &it) {
    const ChatMessage &m = *it.msg;
    auto row = std::make_unique<MessageRow>();
    row->key = it.key;
    row->sig = it.sig;
    row->msg = m;
    row->shown = shownText(m);
    row->name = it.name;
    row->set_activatable(false);
    row->set_selectable(false);
    MessageRow *self = row.get();
    row->signal_popup_menu().connect([this, self] {
        popupMenu(*self, nullptr, {});
        return true;
    });

    auto *outer = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL));
    row->add(*outer);
    if (!it.day.empty()) {
        auto *day = label("cam-day");
        day->set_text(ui::validUtf8(it.day));
        day->set_xalign(0.5f);
        outer->pack_start(*day, Gtk::PACK_SHRINK);
    }
    if (it.divider) {
        auto *line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
        line->get_style_context()->add_class("cam-divider");
        auto *before = Gtk::manage(new Gtk::Separator());
        auto *after = Gtk::manage(new Gtk::Separator());
        before->set_valign(Gtk::ALIGN_CENTER);
        after->set_valign(Gtk::ALIGN_CENTER);
        auto *text = Gtk::manage(new Gtk::Label("New messages"));
        line->pack_start(*before, true, true);
        line->pack_start(*text, false, false);
        line->pack_start(*after, true, true);
        outer->pack_start(*line, Gtk::PACK_SHRINK);
    }
    const std::string when = ui::validTime(m.epoch) ? ui::fullTime((time_t)m.epoch, m.clock) : m.clock;

    if (m.notice) {
        auto *notice = label("cam-notice");
        notice->set_text(ui::validUtf8(row->shown));
        notice->set_xalign(0.5f);
        notice->set_justify(Gtk::JUSTIFY_CENTER);
        notice->set_line_wrap(true);
        notice->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
        if (m.alert) notice->get_style_context()->add_class("cam-alert");
        if (!when.empty()) notice->set_tooltip_text(ui::validUtf8(when));
        outer->pack_start(*notice, Gtk::PACK_SHRINK);
        return row;
    }

    auto *line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL));
    line->get_style_context()->add_class("cam-msg");
    if (it.grouped) line->get_style_context()->add_class("cam-grouped");
    outer->pack_start(*line, Gtk::PACK_SHRINK);

    auto *bubble = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
    bubble->get_style_context()->add_class("cam-bubble");
    if (m.mine) bubble->get_style_context()->add_class("cam-mine");
    if (m.severity >= 0 && m.severity <= 3) {
        bubble->get_style_context()->add_class("cam-mecp-" + std::to_string(m.severity));
    }
    // Its own width, up to the row's, on its side.
    bubble->set_hexpand(true);
    bubble->set_halign(m.mine ? Gtk::ALIGN_END : Gtk::ALIGN_START);
    if (m.mine) bubble->set_margin_start(48);
    else bubble->set_margin_end(48);
    line->pack_start(*bubble, true, true);

    if (it.header) {
        std::string markup = "<b><span foreground=\"" + it.color + "\">" + esc(it.name) + "</span></b>";
        std::string extra;
        if (!m.sender.shortName.empty() && m.sender.shortName != it.name) extra = m.sender.shortName;
        if (m.via != core::Transport::Radio) {
            if (!extra.empty()) extra += " · ";
            extra += m.via == core::Transport::Mqtt ? "MQTT" : "chat server";
        }
        if (!extra.empty()) markup += "  <span alpha=\"60%\">" + esc(extra) + "</span>";
        auto *sender = label("cam-sender");
        sender->set_markup(markup);
        sender->set_ellipsize(Pango::ELLIPSIZE_END);
        if (m.sender.id) sender->set_tooltip_text(ui::nodeIdText(m.sender.id));
        bubble->pack_start(*sender, Gtk::PACK_SHRINK);
    }
    if (it.quote) {
        auto *quote = label("cam-quote");
        if (it.quoteText.empty()) {
            quote->set_markup("<i>Reply to an earlier message</i>");
        } else {
            quote->set_markup("<b>" + esc(it.quoteName) + "</b>  " + esc(it.quoteText));
        }
        quote->set_ellipsize(Pango::ELLIPSIZE_END);
        quote->set_single_line_mode(true);
        quote->set_max_width_chars(48);
        bubble->pack_start(*quote, Gtk::PACK_SHRINK);
    }

    auto *body = label(nullptr);
    body->set_markup(ui::linkify(ui::validUtf8(row->shown)));
    body->set_line_wrap(true);
    body->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
    body->set_max_width_chars(64);
    body->set_selectable(true);
    body->set_track_visited_links(false);
    if (!m.decoded.empty()) body->set_tooltip_text(ui::validUtf8(m.text));
    // From the keyboard: the link the text cursor is in.
    body->signal_popup_menu().connect(
        [this, self] {
            popupMenu(*self, nullptr, self->body ? self->body->get_current_uri().raw() : std::string());
            return true;
        },
        false);
    bubble->pack_start(*body, Gtk::PACK_SHRINK);
    row->body = body;

    if (!m.reactions.empty()) {
        auto *chips = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL));
        for (const auto &r : m.reactions) {
            std::string text = r.emoji;
            if (r.who.size() > 1) text += " " + std::to_string(r.who.size());
            std::string who;
            for (const auto &name : r.who) who += (who.empty() ? "" : ", ") + name;
            auto *chip = label("cam-reaction");
            chip->set_text(ui::validUtf8(text));
            chip->set_tooltip_text(ui::validUtf8(who));
            if (r.mine) chip->get_style_context()->add_class("cam-mine");
            chips->pack_start(*chip, Gtk::PACK_SHRINK);
        }
        bubble->pack_start(*chips, Gtk::PACK_SHRINK);
    }

    std::string meta = m.clock;
    std::string tip = when;
    if (m.via == core::Transport::Mqtt) tip += tip.empty() ? "Through MQTT" : "\nThrough MQTT";
    else if (m.via == core::Transport::ChatServer) tip += tip.empty() ? "From the chat server" : "\nFrom the chat server";
    if (m.mine && *ackMark(m.ack)) {
        if (!meta.empty()) meta += "  ";
        meta += ackMark(m.ack);
        tip += (tip.empty() ? "" : "\n") + std::string(ackTip(m.ack));
    }
    if (!meta.empty()) {
        auto *metaLabel = label("cam-meta");
        metaLabel->set_text(ui::validUtf8(meta));
        metaLabel->set_halign(Gtk::ALIGN_END);
        if (m.mine && failed(m.ack)) metaLabel->get_style_context()->add_class("cam-error");
        if (!tip.empty()) metaLabel->set_tooltip_text(ui::validUtf8(tip));
        bubble->pack_start(*metaLabel, Gtk::PACK_SHRINK);
    }
    return row;
}

void ChatView::popupMenu(const MessageRow &row, const GdkEvent *trigger, const std::string &link) {
    m_menu = std::make_unique<Gtk::Menu>();
    m_menu->attach_to_widget(*this);
    auto add = [this](Gtk::Menu &menu, const std::string &text, std::function<void()> fn) {
        auto *item = Gtk::manage(new Gtk::MenuItem(text, true));
        item->signal_activate().connect(std::move(fn));
        menu.append(*item);
    };

    // The selection in the message when there is one, else all of it.
    Glib::ustring copy = ui::validUtf8(row.shown);
    int start = 0, end = 0;
    if (row.body && row.body->get_selection_bounds(start, end) && end > start) {
        copy = row.body->get_text().substr(start, end - start);
    }
    add(*m_menu, "_Copy", [copy] { Gtk::Clipboard::get()->set_text(copy); });
    if (!link.empty()) {
        const Glib::ustring uri = ui::validUtf8(link);
        add(*m_menu, "Copy _Link", [uri] { Gtk::Clipboard::get()->set_text(uri); });
    }

    const ChatMessage &m = row.msg;
    // The DM store keeps no replies or reactions, so neither would show here
    // as it went.
    if (m.packetId && !m.notice && !m_conv.direct) {
        m_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
        const uint32_t pid = m.packetId;
        add(*m_menu, "_Reply", [this, pid, name = row.name, text = row.shown] {
            startReply(pid, name, text);
        });
        if (!m.mine) {
            auto *reactItem = Gtk::manage(new Gtk::MenuItem("R_eact", true));
            auto *reactions = Gtk::manage(new Gtk::Menu());
            for (const char *emoji : kTapbacks) add(*reactions, emoji, [this, pid, emoji] { react(pid, emoji); });
            reactions->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
            add(*reactions, "_Other…", [this, pid] { reactOther(pid); });
            reactItem->set_submenu(*reactions);
            m_menu->append(*reactItem);
        }
    }
    // Message Actions (src/ui/17_nodes_actions.inc): its Message Info, then
    // the sender's node rows. Not on this node's own messages, as there.
    const uint32_t from = m.sender.id;
    if (from && !m.mine && !m.notice) {
        m_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
        if (m.packetId) {
            add(*m_menu, "Message _Info…", [this, from, pid = m.packetId, raw = m.decoded.empty() ? "" : m.text] {
                m_infoFrom = from;
                m_infoPacket = pid;
                m_infoRaw = raw;
                corehost::requestMessageInfo(from, pid);
            });
        }
        if (m_nodeItems) m_nodeItems(*m_menu, from, m_conv.direct && m_conv.id == from);
    }
    m_menu->show_all();
    if (trigger) {
        m_menu->popup_at_pointer(trigger);
    } else {
        m_menu->popup_at_widget(const_cast<MessageRow *>(&row), Gdk::GRAVITY_CENTER,
                                Gdk::GRAVITY_NORTH_WEST, nullptr);
    }
}

void ChatView::startReply(uint32_t packetId, const std::string &name, const std::string &text) {
    m_replyTo = packetId;
    m_replyText.set_markup("Replying to <b>" + esc(name) + "</b>  " +
                           Glib::Markup::escape_text(ui::preview(ui::validUtf8(text), 80)).raw());
    m_replyBar.show();
    focusComposer();
}

void ChatView::cancelReply() {
    m_replyTo = 0;
    m_replyBar.hide();
}

void ChatView::react(uint32_t packetId, const char *emoji) {
    if (!m_haveConv || m_inFlight || !canSend()) return;
    SendRequest req;
    req.id = ++m_nextSendId;
    req.conv = m_conv;
    req.text = emoji;
    req.replyId = packetId;
    req.emoji = 1;
    submit(std::move(req));
}

// Message Actions' "...": any emoji, from GTK's chooser, as the reaction.
void ChatView::reactOther(uint32_t packetId) {
    auto *window = dynamic_cast<Gtk::Window *>(get_toplevel());
    m_otherReaction = std::make_unique<Gtk::Dialog>("React", true);
    Gtk::Dialog &dialog = *m_otherReaction;
    if (window) dialog.set_transient_for(*window);
    // GTK3 draws the chooser popover inside this window, so it must fit.
    dialog.set_default_size(440, 480);
    dialog.add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    dialog.add_button("_React", Gtk::RESPONSE_OK)->get_style_context()->add_class("suggested-action");
    dialog.set_default_response(Gtk::RESPONSE_OK);
    auto *entry = Gtk::manage(new Gtk::Entry());
    g_object_set(entry->gobj(), "show-emoji-icon", TRUE, nullptr);
    entry->set_activates_default(true);
    entry->set_placeholder_text("An emoji");
    entry->set_margin_start(12);
    entry->set_margin_end(12);
    entry->set_margin_top(12);
    entry->set_margin_bottom(6);
    dialog.get_content_area()->pack_start(*entry, false, false);
    auto ok = [entry] {
        const std::string text = entry->get_text().raw();
        return !text.empty() && text.size() <= 16;
    };
    dialog.set_response_sensitive(Gtk::RESPONSE_OK, false);
    entry->signal_changed().connect([&dialog, ok] { dialog.set_response_sensitive(Gtk::RESPONSE_OK, ok()); });
    dialog.signal_response().connect([this, packetId, entry, ok](int response) {
        const std::string text = entry->get_text().raw();
        if (response == Gtk::RESPONSE_OK && ok()) {
            SendRequest req;
            if (m_haveConv && !m_inFlight && canSend()) {
                req.id = ++m_nextSendId;
                req.conv = m_conv;
                req.text = text;
                req.replyId = packetId;
                req.emoji = 1;
                submit(std::move(req));
            }
        }
        Glib::signal_idle().connect_once([this] { m_otherReaction.reset(); });
    });
    dialog.show_all();
    // Straight to the chooser: the entry is only there to hold its pick.
    g_signal_emit_by_name(entry->gobj(), "insert-emoji");
}

void ChatView::showMessageInfo(const corehost::MessageInfo &info) {
    if (info.from != m_infoFrom || info.packetId != m_infoPacket) return;
    m_infoFrom = m_infoPacket = 0;
    std::string body;
    for (const std::string &line : info.lines) body += (body.empty() ? "" : "\n") + line;
    if (!m_infoRaw.empty()) body += "\nSent as: " + m_infoRaw;
    auto *window = dynamic_cast<Gtk::Window *>(get_toplevel());
    m_info = std::make_unique<Gtk::MessageDialog>("Message Info", false, Gtk::MESSAGE_INFO, Gtk::BUTTONS_CLOSE);
    if (window) m_info->set_transient_for(*window);
    m_info->set_secondary_text(ui::validUtf8(body));
    m_info->signal_response().connect([this](int) {
        Glib::signal_idle().connect_once([this] { m_info.reset(); });
    });
    m_info->show();
}

void ChatView::onSend() {
    if (!m_haveConv || m_inFlight || !canSend()) return;
    const std::string text = m_entry.get_text().raw();
    if (blank(text) || text.size() > corehost::kMaxTextBytes) return;
    SendRequest req;
    req.id = ++m_nextSendId;
    req.conv = m_conv;
    req.text = text;
    req.replyId = m_replyTo;
    submit(std::move(req));
}

void ChatView::submit(SendRequest req) {
    m_inFlight = true;
    m_pending = req;
    m_error.hide();
    m_stick = true;
    scrollToBottom();
    updateComposer();
    corehost::send(std::move(req));
}

void ChatView::setSendResult(const SendResult &r) {
    if (!m_inFlight || r.id != m_pending.id) return;
    m_inFlight = false;
    const bool tapback = m_pending.emoji != 0;
    if (r.conv != m_conv) {
        // Sent from a conversation since left: what it was is in its draft.
        const auto draft = m_drafts.find({r.conv.direct, r.conv.id});
        if (r.outcome == SendResult::Outcome::Sent && !tapback && draft != m_drafts.end() &&
            draft->second == m_pending.text) {
            m_drafts.erase(draft);
        }
        updateComposer();
        return;
    }
    switch (r.outcome) {
        case SendResult::Outcome::Sent:
            if (!tapback) {
                // Unless more was typed while it went.
                if (m_entry.get_text().raw() == m_pending.text) m_entry.set_text("");
                cancelReply();
            }
            // Answering is reading: the line has done its job.
            if (!m_dividerKey.empty()) {
                m_dividerKey.clear();
                rebuild();
            }
            break;
        case SendResult::Outcome::ConfirmMayday:
            confirmMayday(m_pending);
            break;
        case SendResult::Outcome::NoRadio:
            showError("The radio is not running, so nothing can be sent.");
            break;
        case SendResult::Outcome::TooLong:
            showError("That is too long to send: a message holds 200 bytes.");
            break;
        case SendResult::Outcome::NoKey:
            showError("No key has been heard from " + m_name + " yet, so the message cannot be "
                      "encrypted. Camillia has asked for it: try again in a minute.");
            break;
        case SendResult::Outcome::Failed:
            showError(tapback ? "The reaction could not be sent." : "The message could not be sent.");
            break;
    }
    updateComposer();
}

// sendComposeMessage()'s confirmation (src/ui/07_compose.inc).
void ChatView::confirmMayday(SendRequest req) {
    auto *top = dynamic_cast<Gtk::Window *>(get_toplevel());
    m_mayday = std::make_unique<Gtk::MessageDialog>("Send a MAYDAY?", false, Gtk::MESSAGE_WARNING,
                                                    Gtk::BUTTONS_NONE, true);
    if (top) m_mayday->set_transient_for(*top);
    m_mayday->set_secondary_text("It tells everyone in range that a life is in danger. "
                                 "Send it only when one is.");
    m_mayday->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    if (auto *send = m_mayday->add_button("_Send MAYDAY", Gtk::RESPONSE_ACCEPT)) {
        send->get_style_context()->add_class("destructive-action");
    }
    m_mayday->set_default_response(Gtk::RESPONSE_CANCEL);
    m_mayday->signal_response().connect([this, req](int response) {
        m_mayday->hide();
        if (response != Gtk::RESPONSE_ACCEPT || req.conv != m_conv) return;
        SendRequest again = req;
        again.id = ++m_nextSendId;
        again.maydayConfirmed = true;
        submit(std::move(again));
    });
    m_mayday->show();
}

void ChatView::showError(const std::string &text) {
    m_errorText.set_text(ui::validUtf8(text));
    m_error.show();
}

void ChatView::setRadioReady(bool ready) {
    m_radioReady = ready;
    const std::string where = m_conv.direct ? m_name : "#" + m_name;
    m_entry.set_placeholder_text(ui::validUtf8(canSend() ? "Message " + where
                                                     : "The radio did not start: nothing can be sent"));
    updateComposer();
}

void ChatView::updateComposer() {
    const std::string text = m_entry.get_text().raw();
    const bool over = text.size() > corehost::kMaxTextBytes;
    m_counter.set_text(std::to_string(text.size()) + " / " + std::to_string(corehost::kMaxTextBytes));
    m_counter.set_visible(text.size() >= kCounterFrom);
    setClass(m_counter, "cam-over", over);
    m_entry.set_sensitive(m_haveConv && canSend());
    m_send.set_sensitive(m_haveConv && canSend() && !m_inFlight && !blank(text) && !over);
}

void ChatView::scrollToBottom() {
    auto adj = m_scroll.get_vadjustment();
    adj->set_value(adj->get_upper() - adj->get_page_size());
}

void ChatView::focusComposer() {
    if (m_entry.is_sensitive()) m_entry.grab_focus_without_selecting();
}
