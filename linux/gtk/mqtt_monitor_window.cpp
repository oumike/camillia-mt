// SPDX-License-Identifier: GPL-3.0-or-later
#include "mqtt_monitor_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <glibmm/miscutils.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/frame.h>
#include <gtkmm/separator.h>

#include <stdio.h>

#include <algorithm>
#include <initializer_list>
#include <numeric>
#include <string>
#include <vector>

#include "ui_util.h"

namespace {

using corehost::MqttMonitorUpdate;
using corehost::MqttScanNote;
using corehost::MqttSendResult;
using Blocked = MqttMonitorUpdate::Blocked;

constexpr int kDefaultWidth = 480;   // the header bar's three buttons and the title between them
constexpr int kDefaultHeight = 460;
constexpr unsigned kNoticeSeconds = 6;   // how long a note that went well stays, as in NodeView
// The channels a summary names: the LVGL screen's kMqttSendTopN.
constexpr size_t kSendTopN = 5;

// The LVGL screen's scan lengths (kMqttScanDurations), in its order.
struct ScanLength {
    uint32_t    ms;
    const char *label;
};
constexpr ScanLength kScanLengths[] = {
    {60000, "1 minute"},     {300000, "5 minutes"}, {600000, "10 minutes"}, {900000, "15 minutes"},
    {1800000, "30 minutes"}, {3600000, "1 hour"},   {7200000, "2 hours"},   {21600000, "6 hours"},
};

const char *const kSendTip = "Send the five busiest channels to a channel of the mesh (S)";

// PrefsWindow's: what the panels leave of the screen.
bool workArea(Gdk::Rectangle &area) {
    auto display = Gdk::Display::get_default();
    if (!display) return false;
    auto monitor = display->get_primary_monitor();
    if (!monitor && display->get_n_monitors() > 0) monitor = display->get_monitor(0);
    if (!monitor) return false;
    monitor->get_workarea(area);
    return true;
}

// beaconsFormatSpan() (src/ui/20_beacons_mqtt.inc), coarse on purpose: "45s",
// "12m", "2h5m", "3d". A summary says how long it counted this way, as the
// LVGL screen's does.
std::string spanText(uint32_t ms) {
    const unsigned long s = ms / 1000;
    char out[32];
    if (s < 60) snprintf(out, sizeof(out), "%lus", s);
    else if (s < 3600) snprintf(out, sizeof(out), "%lum", s / 60);
    else if (s < 86400) snprintf(out, sizeof(out), "%luh%lum", s / 3600, s % 3600 / 60);
    else snprintf(out, sizeof(out), "%lud", s / 86400);
    return out;
}

// mqttMonitorFormatCount(): a count at the cap is at least that many.
std::string countText(uint32_t n) {
    return std::to_string(n) + (n >= corehost::kMqttCountMax ? "+" : "");
}

std::string plural(uint32_t n, const char *one, const char *many) {
    return countText(n) + " " + (n == 1 ? one : many);
}

std::string secondsText(long s) {
    return std::to_string(s) + (s == 1 ? " second" : " seconds");
}

std::string scanLengthText(uint32_t ms) {
    for (const ScanLength &l : kScanLengths)
        if (l.ms == ms) return l.label;
    return spanText(ms);
}

// A path as people write it: ~ for the home folder, as Preferences shows one.
std::string shownPath(const std::string &path) {
    const std::string home = Glib::get_home_dir();
    const size_t n = home.size();
    if (n > 1 && path.compare(0, n, home) == 0 && (path.size() == n || path[n] == '/')) return "~" + path.substr(n);
    return path;
}

// mqttMonBuildSendText(): "MQTT msh/US/MI 12m: KAM-NET 42, CFW 18", the busiest
// channels first, a tie in the order they were first seen, and whole entries
// only, as many as a text's 200 bytes hold. The names' bytes as they came, as
// the LVGL screen sends them.
std::string summaryText(const MqttMonitorUpdate &u, uint32_t countedMs) {
    std::string text = "MQTT " + u.root + " " + spanText(countedMs) + ":";
    std::vector<size_t> order(u.channels.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(),
                     [&u](size_t a, size_t b) { return u.channels[a].count > u.channels[b].count; });
    for (size_t i = 0; i < order.size() && i < kSendTopN; i++) {
        const corehost::MqttChannelCount &c = u.channels[order[i]];
        const std::string entry = (i == 0 ? " " : ", ") + c.channel + " " + countText(c.count);
        if (text.size() + entry.size() > corehost::kMaxTextBytes) break;
        text += entry;
    }
    return text;
}

// Why nothing can arrive, and what can be done about it; no title when
// something can.
struct Problem {
    std::string title;
    std::string advice;
    bool        waiting = false;   // it may come by itself
};

Problem problemFor(const MqttMonitorUpdate &u) {
    switch (u.blocked) {
    case Blocked::None: break;
    case Blocked::NoMemory:
        return {"Not enough memory", "There was none for the channel table, so nothing is counted. Reset tries again."};
    case Blocked::BridgeOff:
        return {"The MQTT Bridge is off",
                "The monitor counts what the bridge receives. Turn it on in Preferences, under MQTT."};
    case Blocked::NoNetwork:
        return {"No network", "This computer has no network connection, so the broker cannot be reached."};
    case Blocked::Connecting:
        return {u.server.empty() ? std::string("Connecting to the broker") : "Connecting to " + u.server,
                "Nothing arrives until the bridge has a session with the broker.", true};
    }
    return {};
}

// The same, under channels counted before it happened.
std::string issueFor(Blocked blocked) {
    switch (blocked) {
    case Blocked::None:
    case Blocked::NoMemory: break;
    case Blocked::BridgeOff: return "The MQTT Bridge is off: nothing more can come.";
    case Blocked::NoNetwork: return "No network: nothing more can come.";
    case Blocked::Connecting: return "Not connected to the broker: nothing more comes until it is.";
    }
    return {};
}

void wrapped(Gtk::Label &label) {
    label.set_xalign(0.0f);
    label.set_line_wrap(true);
    label.set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
}

// Wrapped at a set width: a dialog is as tall as its labels are at its
// narrowest, which leaves room to spare under them at its own width.
void fixedWrap(Gtk::Label &label, int chars) {
    wrapped(label);
    label.set_width_chars(chars);
    label.set_max_width_chars(chars);
}

Gtk::Label *dimLabel(const std::string &text) {
    auto *label = Gtk::manage(new Gtk::Label(ui::validUtf8(text)));
    fixedWrap(*label, 44);
    label->get_style_context()->add_class("cam-dim");
    return label;
}

void setText(Gtk::Label &label, const Glib::ustring &text) {
    if (label.get_text() != text) label.set_text(text);
}

void setTooltip(Gtk::Widget &w, const Glib::ustring &text) {
    if (w.get_tooltip_text() != text) w.set_tooltip_text(text);
}

}  // namespace

MqttMonitorWindow::MqttMonitorWindow(Gtk::Window &parent) {
    set_title("MQTT Monitor");
    set_transient_for(parent);
    m_header.set_title("MQTT Monitor");
    m_header.set_show_close_button(true);
    m_scan.set_label("Scan\u2026");
    m_scan.set_tooltip_text("Count for a set time, saving the count as it goes if you like (W)");
    m_scan.signal_clicked().connect(sigc::mem_fun(*this, &MqttMonitorWindow::openScan));
    m_send.set_label("Send\u2026");
    m_send.set_tooltip_text(kSendTip);
    m_send.signal_clicked().connect(sigc::mem_fun(*this, &MqttMonitorWindow::openSend));
    m_reset.set_label("Reset");
    m_reset.set_tooltip_text("Count again from nothing, ending a scan (C)");
    m_reset.signal_clicked().connect(sigc::mem_fun(*this, &MqttMonitorWindow::reset));
    m_header.pack_start(m_scan);
    m_header.pack_start(m_send);
    m_header.pack_end(m_reset);
    set_titlebar(m_header);

    // NodeView's: a note over the table.
    m_notice.set_show_close_button(true);
    wrapped(m_noticeText);
    m_noticeText.set_selectable(true);   // a file's path
    m_noticeText.set_can_focus(false);
    m_noticeText.show();
    if (auto *area = dynamic_cast<Gtk::Container *>(m_notice.get_content_area())) area->add(m_noticeText);
    m_notice.signal_response().connect([this](int) { m_notice.hide(); });

    buildTable();
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.add(m_tree);

    m_emptyTitle.get_style_context()->add_class("cam-mqtt-empty-title");
    m_emptyTitle.set_line_wrap(true);
    m_emptyTitle.set_justify(Gtk::JUSTIFY_CENTER);
    m_emptyText.get_style_context()->add_class("cam-dim");
    m_emptyText.set_line_wrap(true);
    m_emptyText.set_justify(Gtk::JUSTIFY_CENTER);
    m_emptyText.set_max_width_chars(40);
    m_empty.get_style_context()->add_class("cam-mqtt-empty");
    m_empty.set_valign(Gtk::ALIGN_CENTER);
    m_empty.pack_start(m_spinner, false, false);
    m_empty.pack_start(m_emptyTitle, false, false);
    m_empty.pack_start(m_emptyText, false, false);
    m_stack.add(m_scroll);
    m_stack.add(m_empty);

    m_issue.get_style_context()->add_class("cam-mqtt-issue");
    wrapped(m_issue);
    m_progress.set_show_text(true);
    m_status.get_style_context()->add_class("cam-dim");
    wrapped(m_status);
    m_footer.get_style_context()->add_class("cam-mqtt-status");
    m_footer.pack_start(m_issue, false, false);
    m_footer.pack_start(m_progress, false, false);
    m_footer.pack_start(m_status, false, false);

    m_body.pack_start(m_notice, false, false);
    m_body.pack_start(m_stack, true, true);
    m_body.pack_start(m_rule, false, false);
    m_body.pack_start(m_footer, false, false);
    add(m_body);

    // Closed, it is only hidden, to count from nothing when it opens again.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    // It counts only while it is open, as the LVGL screen does: the core frees
    // the count when it closes, ending a scan, after the scan's last write.
    signal_show().connect([this] {
        clearCount();
        corehost::openMqttMonitor();
        m_timer = Glib::signal_timeout().connect_seconds(sigc::mem_fun(*this, &MqttMonitorWindow::tick), 1);
    });
    signal_hide().connect([this] {
        m_timer.disconnect();
        m_noticeTimer.disconnect();
        m_notice.hide();
        if (m_dialog) m_dialog->hide();
        corehost::closeMqttMonitor();
    });
    signal_key_press_event().connect(sigc::mem_fun(*this, &MqttMonitorWindow::onKey), false);

    int width = kDefaultWidth, height = kDefaultHeight;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        height = std::min(height, area.get_height() * 3 / 4);
    }
    set_default_size(width, height);
    show_all_children();
    for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{&m_notice, &m_spinner, &m_emptyText, &m_issue,
                                                               &m_progress, &m_status, &m_rule, &m_footer})
        w->set_no_show_all(true);
    clearCount();
}

MqttMonitorWindow::~MqttMonitorWindow() {
    m_timer.disconnect();
    m_noticeTimer.disconnect();
}

void MqttMonitorWindow::buildTable() {
    m_store = Gtk::ListStore::create(m_cols);
    m_sort = Gtk::TreeModelSort::create(m_store);
    using Iter = Gtk::TreeModel::iterator;
    // `dir`: the sort's direction, which GTK applies to what this returns; a
    // tie stays in the order first seen either way, as in NodeView.
    const auto byOrder = [this](const Iter &a, const Iter &b, int dir) {
        const int x = (*a)[m_cols.order], y = (*b)[m_cols.order];
        return (x < y ? -1 : x > y ? 1 : 0) * dir;
    };
    m_sort->set_sort_func(m_cols.order, [byOrder](const Iter &a, const Iter &b) { return byOrder(a, b, 1); });
    m_sort->set_sort_func(m_cols.channelKey, [this, byOrder](const Iter &a, const Iter &b) {
        const std::string x = (*a)[m_cols.channelKey], y = (*b)[m_cols.channelKey];
        const int c = x.compare(y);
        return c ? (c < 0 ? -1 : 1) : byOrder(a, b, sortDirection());
    });
    m_sort->set_sort_func(m_cols.countKey, [this, byOrder](const Iter &a, const Iter &b) {
        const guint x = (*a)[m_cols.countKey], y = (*b)[m_cols.countKey];
        return x != y ? (x < y ? -1 : 1) : byOrder(a, b, sortDirection());
    });
    // The LVGL screen's order: first seen, first.
    m_sort->set_sort_column(m_cols.order, Gtk::SORT_ASCENDING);
    m_tree.set_model(m_sort);
    m_tree.set_enable_search(false);   // W, S and C are the window's

    auto *seen = Gtk::manage(new Gtk::TreeViewColumn());
    auto *seenCell = Gtk::manage(new Gtk::CellRendererText());
    seenCell->property_xalign() = 1.0f;
    seen->pack_start(*seenCell, true);
    seen->add_attribute(seenCell->property_text(), m_cols.seen);
    auto *seenHead = Gtk::manage(new Gtk::Label("#"));
    seenHead->set_tooltip_text("The order the channels were first seen in");
    seenHead->show();
    seen->set_widget(*seenHead);
    seen->set_alignment(1.0f);
    seen->set_sort_column(m_cols.order);
    m_tree.append_column(*seen);

    auto *channel = Gtk::manage(new Gtk::TreeViewColumn("Channel"));
    auto *channelCell = Gtk::manage(new Gtk::CellRendererText());
    channelCell->property_ellipsize() = Pango::ELLIPSIZE_END;
    channel->pack_start(*channelCell, true);
    channel->add_attribute(channelCell->property_text(), m_cols.channel);
    channel->set_expand(true);
    channel->set_resizable(true);
    channel->set_sort_column(m_cols.channelKey);
    m_tree.append_column(*channel);

    auto *count = Gtk::manage(new Gtk::TreeViewColumn("Messages"));
    auto *countCell = Gtk::manage(new Gtk::CellRendererText());
    countCell->property_xalign() = 1.0f;
    count->pack_start(*countCell, true);
    count->add_attribute(countCell->property_text(), m_cols.count);
    count->set_alignment(1.0f);
    count->set_sort_column(m_cols.countKey);
    m_tree.append_column(*count);
}

int MqttMonitorWindow::sortDirection() {
    int column = 0;
    Gtk::SortType order = Gtk::SORT_ASCENDING;
    m_sort->get_sort_column_id(column, order);
    return order == Gtk::SORT_DESCENDING ? -1 : 1;
}

// Nothing counted: as it opens, until the core answers, which it is about to.
void MqttMonitorWindow::clearCount() {
    m_haveUpdate = false;
    m_update = {};
    m_rows.clear();
    m_store->clear();
    m_header.set_subtitle("");
    m_notice.hide();
    for (Gtk::Button *b : {&m_scan, &m_send, &m_reset}) b->set_sensitive(false);
    m_spinner.stop();
    m_spinner.hide();
    m_emptyTitle.set_text("");
    m_emptyText.hide();
    m_stack.set_visible_child(m_empty);
    m_rule.hide();
    m_footer.hide();
}

void MqttMonitorWindow::setUpdate(const MqttMonitorUpdate &u, gint64 receivedAt) {
    // The count of a monitor closed since.
    if (!get_visible()) return;
    syncRows(u.channels);
    m_update = u;
    m_haveUpdate = true;
    // The core's clock to this one, as NodeView maps it.
    m_startedMono = receivedAt - (gint64)(uint32_t)(u.nowMs - u.startedMs) * 1000;
    m_sendReadyMono = receivedAt + (gint64)u.sendWaitMs * 1000;
    m_header.set_subtitle(ui::validUtf8(u.root + "/2/e/#"));
    m_scan.set_sensitive(true);
    m_reset.set_sensitive(true);
    if (u.channels.empty()) {
        showEmpty(u);
    } else {
        m_spinner.stop();
        m_stack.set_visible_child(m_scroll);
    }
    // Why nothing more can come, under what came before.
    const std::string issue = u.channels.empty() ? std::string() : issueFor(u.blocked);
    setText(m_issue, issue);
    m_issue.set_visible(!issue.empty());
    setTooltip(m_status, u.offList ? "Only 32 channels are listed: the messages on any others are counted together, "
                                     "and in the total"
                                   : "");
    setTooltip(m_progress, u.saving ? ui::validUtf8("Saving to " + shownPath(u.savePath)) : "Not saved");
    // With nothing counted, the page says why nothing comes, as the LVGL
    // screen's status line does in place of its tally: the tally would only
    // time the wait. A scan's progress still shows.
    const bool idle = u.channels.empty() && u.blocked != Blocked::None;
    m_status.set_visible(!idle);
    const bool footer = u.scanning || !idle;
    m_rule.set_visible(footer);
    m_footer.set_visible(footer);
    tick();
}

// The rows stay, as the LVGL screen's cells do, while the channels are the
// ones they show: only the counts change, and a new channel comes last.
void MqttMonitorWindow::syncRows(const std::vector<corehost::MqttChannelCount> &channels) {
    bool same = channels.size() >= m_rows.size();
    for (size_t i = 0; same && i < m_rows.size(); i++) same = channels[i].channel == m_update.channels[i].channel;
    if (!same) {
        m_rows.clear();
        m_store->clear();
    }
    for (size_t i = 0; i < channels.size(); i++) {
        const corehost::MqttChannelCount &c = channels[i];
        if (i < m_rows.size()) {
            Gtk::TreeRow row = *m_rows[i];
            const guint have = row[m_cols.countKey];
            if (have != c.count) {
                row[m_cols.count] = countText(c.count);
                row[m_cols.countKey] = c.count;
            }
            continue;
        }
        const Gtk::TreeIter it = m_store->append();
        Gtk::TreeRow row = *it;
        row[m_cols.order] = (int)i;
        row[m_cols.seen] = std::to_string(i + 1);
        const Glib::ustring name = ui::validUtf8(c.channel);
        row[m_cols.channel] = name;
        gchar *key = g_utf8_collate_key(name.casefold().c_str(), -1);
        row[m_cols.channelKey] = std::string(key);
        g_free(key);
        row[m_cols.count] = countText(c.count);
        row[m_cols.countKey] = c.count;
        m_rows.push_back(it);
    }
}

void MqttMonitorWindow::showEmpty(const MqttMonitorUpdate &u) {
    Problem p = problemFor(u);
    if (p.title.empty()) {
        p.title = "No messages yet";
        p.advice = "Channels are listed here as messages arrive on them, in the order they are first seen, with "
                   "how many each has had.";
    }
    m_spinner.set_visible(p.waiting);
    if (p.waiting) m_spinner.start();
    else m_spinner.stop();
    setText(m_emptyTitle, ui::validUtf8(p.title));
    setText(m_emptyText, ui::validUtf8(p.advice));
    m_emptyText.show();
    m_stack.set_visible_child(m_empty);
}

uint32_t MqttMonitorWindow::countedMs() const {
    return (uint32_t)std::max<gint64>(0, (g_get_monotonic_time() - m_startedMono) / 1000);
}

bool MqttMonitorWindow::tick() {
    if (!m_haveUpdate) return true;
    const uint32_t counted = countedMs();
    // channels · messages · how long, so a message count has a denominator. A
    // scan's progress bar says how long.
    std::string status = plural((uint32_t)m_update.channels.size(), "channel", "channels") + " \u00b7 " +
                         plural(m_update.total, "message", "messages");
    if (!m_update.scanning) status += " \u00b7 " + spanText(counted);
    if (m_update.offList) status += " \u00b7 " + countText(m_update.offList) + " on unlisted channels";
    setText(m_status, status);
    m_progress.set_visible(m_update.scanning);
    if (m_update.scanning) {
        const uint32_t window = m_update.scanWindowMs;
        m_progress.set_fraction(window ? std::min(1.0, (double)counted / window) : 1.0);
        const Glib::ustring text = "Scanning \u00b7 " + spanText(std::min(counted, window)) + " of " +
                                   scanLengthText(window) + (m_update.saving ? " \u00b7 saving" : "");
        if (m_progress.get_text() != text) m_progress.set_text(text);
    }
    const std::string why = sendBlocked();
    m_send.set_sensitive(why.empty());
    setTooltip(m_send, why.empty() ? kSendTip : why);
    return true;
}

// The LVGL screen's checks, in its order.
std::string MqttMonitorWindow::sendBlocked() const {
    if (!m_haveUpdate) return "Nothing has been counted yet.";
    const gint64 waitUs = m_sendReadyMono - g_get_monotonic_time();
    if (waitUs > 0) {
        return "A summary went under a minute ago: another can go in " +
               secondsText((long)((waitUs + G_USEC_PER_SEC - 1) / G_USEC_PER_SEC)) + ".";
    }
    if (m_update.channels.empty()) return "Nothing has been counted yet, so there is nothing to send.";
    if (std::none_of(m_channels.begin(), m_channels.end(), [](const corehost::ChannelInfo &c) { return !c.global; }))
        return "There is no channel to send it on.";
    return {};
}

void MqttMonitorWindow::setChannels(const std::vector<corehost::ChannelInfo> &channels) {
    m_channels = channels;
    tick();
}

// mqttScanDurationApply()'s question: how long, and whether to save.
void MqttMonitorWindow::openScan() {
    if (!m_haveUpdate) return;
    auto dialog = std::make_unique<Gtk::Dialog>("Scan", *this, Gtk::DIALOG_MODAL | Gtk::DIALOG_USE_HEADER_BAR);
    dialog->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    Gtk::Button *start = dialog->add_button("_Start", Gtk::RESPONSE_ACCEPT);
    start->get_style_context()->add_class("suggested-action");
    dialog->set_default_response(Gtk::RESPONSE_ACCEPT);

    auto *page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));
    page->get_style_context()->add_class("cam-mqtt-dialog");
    auto *lengthRow = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
    auto *lengthLabel = Gtk::manage(new Gtk::Label("Scan _for", true));
    auto *lengths = Gtk::manage(new Gtk::ComboBoxText());
    int active = 1;   // 5 minutes
    for (int i = 0; i < (int)G_N_ELEMENTS(kScanLengths); i++) {
        if (kScanLengths[i].ms == m_scanWindowMs) active = i;
        lengths->append(kScanLengths[i].label);
    }
    lengths->set_active(active);
    lengthLabel->set_mnemonic_widget(*lengths);
    lengthRow->pack_start(*lengthLabel, false, false);
    lengthRow->pack_start(*lengths, true, true);
    page->pack_start(*lengthRow, false, false);

    auto *save = Gtk::manage(new Gtk::CheckButton("Save _while scanning", true));
    save->set_active(m_saveScan);
    page->pack_start(*save, false, false);
    page->pack_start(*dimLabel("To a new file in " + shownPath(m_update.saveDir) +
                               ", rewritten as messages come, so a scan cut short still leaves what it had."),
                     false, false);
    page->pack_start(*dimLabel(std::string("The count starts again from nothing, so it covers just the scan; "
                                           "when the scan ends, counting goes on.") +
                               (m_update.scanning ? " The scan running now ends first." : "")),
                     false, false);
    dialog->get_content_area()->pack_start(*page, true, true);

    dialog->signal_response().connect([this, lengths, save](int response) {
        m_dialog->hide();
        const int row = lengths->get_active_row_number();
        if (response != Gtk::RESPONSE_ACCEPT || row < 0 || row >= (int)G_N_ELEMENTS(kScanLengths)) return;
        m_scanWindowMs = kScanLengths[row].ms;
        m_saveScan = save->get_active();
        corehost::startMqttScan(m_scanWindowMs, m_saveScan);
    });
    page->show_all();
    // Enter starts: the list takes Enter for itself.
    start->grab_focus();
    m_dialog = std::move(dialog);
    m_dialog->present();
}

// The LVGL screen's picker and its confirmation, as one: the channel, and the
// text that goes, as it goes. It is the text shown, not one made again as it
// is sent, as the LVGL screen's is.
void MqttMonitorWindow::openSend() {
    if (!m_haveUpdate) return;
    const std::string why = sendBlocked();
    if (!why.empty()) {
        showNotice(why, false);
        return;
    }
    const std::string text = summaryText(m_update, countedMs());
    auto dialog =
        std::make_unique<Gtk::Dialog>("Send Summary", *this, Gtk::DIALOG_MODAL | Gtk::DIALOG_USE_HEADER_BAR);
    dialog->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    Gtk::Button *send = dialog->add_button("_Send", Gtk::RESPONSE_ACCEPT);
    send->get_style_context()->add_class("suggested-action");
    dialog->set_default_response(Gtk::RESPONSE_ACCEPT);

    auto *page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));
    page->get_style_context()->add_class("cam-mqtt-dialog");
    auto *channelRow = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
    auto *channelLabel = Gtk::manage(new Gtk::Label("C_hannel", true));
    auto *channels = Gtk::manage(new Gtk::ComboBoxText());
    std::vector<int> slots;
    int active = 0;
    for (const corehost::ChannelInfo &c : m_channels) {
        if (c.global) continue;   // the summary goes on the radio
        if (c.index == m_sendChannel) active = (int)slots.size();
        slots.push_back(c.index);
        channels->append(ui::validUtf8(c.name));
    }
    channels->set_active(active);
    channelLabel->set_mnemonic_widget(*channels);
    channelRow->pack_start(*channelLabel, false, false);
    channelRow->pack_start(*channels, true, true);
    page->pack_start(*channelRow, false, false);

    page->pack_start(*dimLabel("It goes to everyone on the channel, as a message of yours reading:"), false, false);
    auto *frame = Gtk::manage(new Gtk::Frame());
    auto *message = Gtk::manage(new Gtk::Label(ui::validUtf8(text)));
    fixedWrap(*message, 40);   // in from the notes by the frame
    message->set_selectable(true);
    message->set_can_focus(false);
    message->property_margin() = 8;
    frame->add(*message);
    page->pack_start(*frame, false, false);
    page->pack_start(*dimLabel("One summary a minute, at most."), false, false);
    dialog->get_content_area()->pack_start(*page, true, true);

    dialog->signal_response().connect([this, channels, slots, text](int response) {
        m_dialog->hide();
        const int row = channels->get_active_row_number();
        if (response != Gtk::RESPONSE_ACCEPT || row < 0 || row >= (int)slots.size()) return;
        m_sendChannel = slots[row];
        corehost::sendMqttSummary(m_sendChannel, text);
    });
    page->show_all();
    // Enter sends, as on the LVGL screen: the list takes Enter for itself.
    send->grab_focus();
    m_dialog = std::move(dialog);
    m_dialog->present();
}

void MqttMonitorWindow::reset() {
    if (m_haveUpdate) corehost::resetMqttMonitor();
}

void MqttMonitorWindow::showScanNote(const MqttScanNote &n) {
    using Kind = MqttScanNote::Kind;
    using SaveError = MqttScanNote::SaveError;
    if (n.kind == Kind::NotSaving) {
        std::string why;
        switch (n.error) {
        case SaveError::NoStorage: why = "there is no storage for it."; break;
        case SaveError::NoFreeName: why = "every file name for this second is taken."; break;
        case SaveError::None:
        case SaveError::CannotWrite: why = shownPath(n.path) + " could not be written."; break;
        }
        showNotice("Scanning, but not saving: " + why, true);
        return;
    }
    // A scan ended by closing the window is worth a note there only for its
    // file.
    if (!get_visible() && n.path.empty()) return;
    std::string text = n.kind == Kind::Done ? "Scan done (" + scanLengthText(n.windowMs) + ")." : "Scan ended early.";
    bool error = false;
    if (!n.path.empty()) {
        if (n.error == SaveError::None) {
            text += " Saved to " + shownPath(n.path) + ".";
        } else {
            text += " Its last count could not be written to " + shownPath(n.path) + ".";
            error = true;
        }
    }
    showNotice(text, error);
}

void MqttMonitorWindow::showSendResult(const MqttSendResult &r) {
    using Outcome = MqttSendResult::Outcome;
    std::string name = "channel " + std::to_string(r.channel);
    for (const corehost::ChannelInfo &c : m_channels)
        if (c.index == r.channel) name = c.name;
    switch (r.outcome) {
    case Outcome::Sent: showNotice("Summary sent to " + name + ".", false); break;
    case Outcome::Failed: showNotice("The summary could not be sent to " + name + ".", true); break;
    case Outcome::NoRadio: showNotice("The summary was not sent: the radio is not running.", true); break;
    case Outcome::Wait:
        showNotice("The summary was not sent: one went under a minute ago. Try again in " +
                       secondsText((long)r.waitS) + ".",
                   true);
        break;
    }
}

// A note over the table: one that went well goes by itself; an error stays
// until closed. Closed, the main window's.
void MqttMonitorWindow::showNotice(const std::string &text, bool error) {
    if (!get_visible()) {
        m_signalNote.emit("MQTT Monitor: " + text, error);
        return;
    }
    m_noticeTimer.disconnect();
    m_noticeText.set_text(ui::validUtf8(text));
    m_notice.set_message_type(error ? Gtk::MESSAGE_ERROR : Gtk::MESSAGE_INFO);
    m_notice.show();
    if (!error) {
        m_noticeTimer = Glib::signal_timeout().connect_seconds(
            [this] {
                m_notice.hide();
                return false;
            },
            kNoticeSeconds);
    }
}

bool MqttMonitorWindow::onKey(GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if ((e->keyval == GDK_KEY_Escape && mods == 0) ||
        (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W))) {
        hide();
        return true;
    }
    // W, S and C, as the LVGL screen has them.
    if (mods != 0 && mods != GDK_SHIFT_MASK) return false;
    switch (gdk_keyval_to_lower(e->keyval)) {
    case GDK_KEY_w: openScan(); return true;
    case GDK_KEY_s: openSend(); return true;
    case GDK_KEY_c: reset(); return true;
    default: return false;
    }
}
