// SPDX-License-Identifier: GPL-3.0-or-later
#include "discovery_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <glibmm/miscutils.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/frame.h>

#include <stdio.h>

#include <algorithm>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "ui_util.h"

namespace {

using corehost::DiscoveryNode;
using corehost::DiscoveryNote;
using corehost::DiscoveryPreset;
using corehost::DiscoveryUpdate;
using Run = DiscoveryUpdate::Run;
using Gps = DiscoveryUpdate::Gps;

constexpr int kDefaultWidth = 560;   // the header bar's four buttons and the title between them
constexpr int kDefaultHeight = 460;
constexpr unsigned kNoticeSeconds = 6;   // how long a note that went well stays, as in NodeView
constexpr int kPresetListHeight = 260;   // the scan dialog's presets, before they scroll

// The LVGL screen's run lengths (kDiscoveryDurations), in its order.
struct RunLength {
    uint32_t    ms;
    const char *label;
};
constexpr RunLength kRunLengths[] = {
    {30000, "30 seconds"},  {60000, "1 minute"},    {120000, "2 minutes"},   {300000, "5 minutes"},
    {600000, "10 minutes"}, {900000, "15 minutes"}, {1800000, "30 minutes"}, {3600000, "1 hour"},
    {7200000, "2 hours"},   {21600000, "6 hours"},
};

const char *const kSweepTip = "Ask the mesh who is there, then list who answers (W)";
const char *const kScanTip = "Listen on another preset for a while: the radio retunes there and back (P)";
const char *const kNoPresetTip = "This radio and region have no other preset to scan";
const char *const kNoPresetText = "This radio and region have no other preset to scan.";
const char *const kClearTip =
    "Count from now: the groups fill again as nodes are heard, and the neighbor reports are dropped (C)";
const char *const kSaveTip = "Save the groups and the neighbor reports to a new file (S)";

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
// "12m", "2h5m".
std::string spanText(uint32_t ms) {
    const unsigned long s = ms / 1000;
    char out[32];
    if (s < 60) snprintf(out, sizeof(out), "%lus", s);
    else if (s < 3600) snprintf(out, sizeof(out), "%lum", s / 60);
    else snprintf(out, sizeof(out), "%luh%lum", s / 3600, s % 3600 / 60);
    return out;
}

std::string runLengthText(uint32_t ms) {
    for (const RunLength &l : kRunLengths)
        if (l.ms == ms) return l.label;
    return spanText(ms);
}

std::string countText(size_t n, const char *one, const char *many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

// "-7.5 dB": this node's own reading to the tenth, a neighbor's to the whole
// dB, as the LVGL screen gives them.
std::string dbText(float snr, int decimals) {
    char out[24];
    snprintf(out, sizeof(out), "%.*f dB", decimals, (double)snr);
    return out;
}

// A path as people write it: ~ for the home folder, as Preferences shows one.
std::string shownPath(const std::string &path) {
    const std::string home = Glib::get_home_dir();
    const size_t n = home.size();
    if (n > 1 && path.compare(0, n, home) == 0 && (path.size() == n || path[n] == '/')) return "~" + path.substr(n);
    return path;
}

// A node in full: its name and number, or its number alone when that is its
// name.
std::string fullName(const corehost::NodeName &n) {
    const std::string name = ui::displayName(n);
    const std::string id = ui::nodeIdText(n.id);
    return name == id ? id : name + " (" + id + ")";
}

// Where a scan leaves the radio.
std::string homeText(const DiscoveryUpdate &u) {
    return u.ownPreset.empty() ? std::string("its own settings") : u.ownPreset;
}

// "MediumFast · SF9 · 250 kHz": the primary channel it listens for there, and
// what the radio is set to.
std::string presetDetail(const DiscoveryPreset &p) {
    char bw[24];
    if (p.bwKHz == (float)(int)p.bwKHz) snprintf(bw, sizeof(bw), "%d kHz", (int)p.bwKHz);
    else snprintf(bw, sizeof(bw), "%.1f kHz", (double)p.bwKHz);
    return p.channelName + " \u00b7 SF" + std::to_string((unsigned)p.sf) + " \u00b7 " + bw;
}

// discoveryWardriveFormat(): whether sightings are being placed, and how much
// the log holds.
std::string wardriveText(const DiscoveryUpdate &u) {
    std::string text = "Wardriving: ";
    switch (u.gps) {
    case Gps::Off: text += "GPS off"; break;
    case Gps::NoFix: text += "no GPS fix"; break;
    case Gps::Fix: text += "GPS fix, " + countText(u.sats, "satellite", "satellites"); break;
    }
    if (u.logFull) return text + " \u00b7 the log is full";
    return text + " \u00b7 " + countText(u.logNodes, "node", "nodes") + ", " +
           countText(u.logLines, "line", "lines") + " logged";
}

std::string subtitleFor(const DiscoveryUpdate &u) {
    // The scan's finds alone, not the whole node list, while the groups are
    // a scan's. LVGL's "%s: %d node(s) heard" less the preset, which the scan
    // note under the header names and the header has no room for.
    if (u.scanView) {
        size_t heard = u.direct.size() + u.unknown.size();
        for (const std::vector<DiscoveryNode> &h : u.hops) heard += h.size();
        return countText(heard, "node", "nodes") + " heard";
    }
    return countText((size_t)u.nodes, "node", "nodes") + " \u00b7 " + countText((size_t)u.reports, "report", "reports");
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

// A run's length, picked from the LVGL screen's, with `ms` picked first: a
// row of `page`.
Gtk::ComboBoxText *addLength(Gtk::Box &page, uint32_t ms) {
    auto *row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
    auto *label = Gtk::manage(new Gtk::Label("Listen _for", true));
    auto *lengths = Gtk::manage(new Gtk::ComboBoxText());
    int active = 0;
    for (int i = 0; i < (int)G_N_ELEMENTS(kRunLengths); i++) {
        if (kRunLengths[i].ms == ms) active = i;
        lengths->append(kRunLengths[i].label);
    }
    lengths->set_active(active);
    label->set_mnemonic_widget(*lengths);
    row->pack_start(*label, false, false);
    row->pack_start(*lengths, true, true);
    page.pack_start(*row, false, false);
    return lengths;
}

// Whether a run saves as it goes, and where to: rows of `page`.
Gtk::CheckButton *addSave(Gtk::Box &page, bool active, const std::string &dir) {
    auto *save = Gtk::manage(new Gtk::CheckButton("Save _while discovering", true));
    save->set_active(active);
    page.pack_start(*save, false, false);
    page.pack_start(*dimLabel("To a new file in " + shownPath(dir) +
                              ", rewritten as nodes are heard, so a run cut short still leaves what it had."),
                    false, false);
    return save;
}

std::unique_ptr<Gtk::Dialog> runDialog(Gtk::Window &parent, const char *title, Gtk::Button *&start) {
    auto dialog = std::make_unique<Gtk::Dialog>(title, parent, Gtk::DIALOG_MODAL | Gtk::DIALOG_USE_HEADER_BAR);
    dialog->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    start = dialog->add_button("_Start", Gtk::RESPONSE_ACCEPT);
    start->get_style_context()->add_class("suggested-action");
    dialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    return dialog;
}

}  // namespace

DiscoveryWindow::DiscoveryWindow(Gtk::Window &parent) {
    set_title("Discovery");
    set_transient_for(parent);
    m_header.set_title("Discovery");
    m_header.set_show_close_button(true);
    m_sweep.set_label("Sweep\u2026");
    m_sweep.set_tooltip_text(kSweepTip);
    m_sweep.signal_clicked().connect([this] { ask(false); });
    m_scan.set_label("Scan\u2026");
    m_scan.set_tooltip_text(kScanTip);
    m_scan.signal_clicked().connect([this] { ask(true); });
    m_save.set_label("Save");
    m_save.set_tooltip_text(kSaveTip);
    m_save.signal_clicked().connect(sigc::mem_fun(*this, &DiscoveryWindow::save));
    m_clear.set_label("Clear");
    m_clear.set_tooltip_text(kClearTip);
    m_clear.signal_clicked().connect(sigc::mem_fun(*this, &DiscoveryWindow::stopOrClear));
    m_header.pack_start(m_sweep);
    m_header.pack_start(m_scan);
    m_header.pack_end(m_clear);
    m_header.pack_end(m_save);
    set_titlebar(m_header);

    // NodeView's: a note over the groups.
    m_notice.set_show_close_button(true);
    wrapped(m_noticeText);
    m_noticeText.set_selectable(true);   // a file's path
    m_noticeText.set_can_focus(false);
    m_noticeText.show();
    if (auto *area = dynamic_cast<Gtk::Container *>(m_notice.get_content_area())) area->add(m_noticeText);
    m_notice.signal_response().connect([this](int) { m_notice.hide(); });

    m_scanNote.get_style_context()->add_class("cam-dim");
    wrapped(m_scanNote);
    m_scanNote.set_margin_bottom(12);
    m_page.get_style_context()->add_class("cam-disc-page");
    m_page.pack_start(m_scanNote, false, false);
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.add(m_page);

    m_progress.set_show_text(true);
    m_wardrive.get_style_context()->add_class("cam-dim");
    wrapped(m_wardrive);
    m_footer.get_style_context()->add_class("cam-disc-status");
    m_footer.pack_start(m_progress, false, false);
    m_footer.pack_start(m_wardrive, false, false);

    m_body.pack_start(m_notice, false, false);
    m_body.pack_start(m_scroll, true, true);
    m_body.pack_start(m_rule, false, false);
    m_body.pack_start(m_footer, false, false);
    add(m_body);

    // Closed, it is only hidden, to list from the core's groups again when it
    // opens.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    // The core tells it only while it is open, as the LVGL screen is drawn;
    // closing it brings the radio home from a scan.
    signal_show().connect([this] {
        clearView();
        corehost::openDiscovery();
        m_timer = Glib::signal_timeout().connect_seconds(sigc::mem_fun(*this, &DiscoveryWindow::tick), 1);
    });
    signal_hide().connect([this] {
        m_timer.disconnect();
        m_noticeTimer.disconnect();
        m_notice.hide();
        if (m_dialog) m_dialog->hide();
        // Shown again, it is in front only once a scan is.
        if (get_modal()) set_modal(false);
        corehost::closeDiscovery();
    });
    signal_key_press_event().connect(sigc::mem_fun(*this, &DiscoveryWindow::onKey), false);

    int width = kDefaultWidth, height = kDefaultHeight;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        height = std::min(height, area.get_height() * 3 / 4);
    }
    set_default_size(width, height);
    show_all_children();
    for (Gtk::Widget *w :
         std::initializer_list<Gtk::Widget *>{&m_notice, &m_scanNote, &m_rule, &m_footer, &m_progress, &m_wardrive})
        w->set_no_show_all(true);
    clearView();
}

DiscoveryWindow::~DiscoveryWindow() {
    m_timer.disconnect();
    m_noticeTimer.disconnect();
}

// discoveryBuildColumns()'s groups, in its order: Direct, each hop count heard
// and Distance unknown (Multi-hop's None when there is neither), Heard about,
// and with the MQTT Bridge on, Via MQTT. A hop count no node is at has no
// heading, as there.
std::vector<DiscoveryWindow::Group> DiscoveryWindow::groupsFor(const DiscoveryUpdate &u) {
    const auto nodeRow = [](const DiscoveryNode &n) {
        RowText r;
        r.id = n.name.id;
        r.name = ui::displayName(n.name);
        // Its number, unless the name is that already.
        const std::string full = fullName(n.name);
        if (full != r.name) r.nameTip = full;
        return r;
    };
    const auto addNodes = [&nodeRow](Group &g, const std::vector<DiscoveryNode> &nodes) {
        for (const DiscoveryNode &n : nodes) g.rows.push_back(nodeRow(n));
    };
    const auto none = [](Group &g) {
        if (g.rows.empty()) g.rows.push_back({0, "None", {}, {}, {}});
    };

    std::vector<Group> groups;
    Group direct{"Direct", {}};
    for (const DiscoveryNode &n : u.direct) {
        RowText r = nodeRow(n);
        r.detail = dbText(n.snr, 1);
        r.detailTip = "The signal-to-noise ratio it was last heard at";
        direct.rows.push_back(std::move(r));
    }
    none(direct);
    groups.push_back(std::move(direct));

    bool multiHop = false;
    for (size_t h = 0; h < u.hops.size(); h++) {
        if (u.hops[h].empty()) continue;
        Group g{countText(h + 1, "hop", "hops"), {}};
        addNodes(g, u.hops[h]);
        groups.push_back(std::move(g));
        multiHop = true;
    }
    if (!u.unknown.empty()) {
        Group g{"Distance unknown", {}};
        addNodes(g, u.unknown);
        groups.push_back(std::move(g));
        multiHop = true;
    }
    if (!multiHop) {
        Group g{"Multi-hop", {}};
        none(g);
        groups.push_back(std::move(g));
    }

    Group about{"Heard about", {}};
    for (const DiscoveryNode &n : u.heardAbout) {
        RowText r = nodeRow(n);
        // The reporter by its short name, as there: the row's second half.
        r.detail = "via " + ui::chipText(n.via) + " \u00b7 " + dbText(n.snr, 0);
        r.detailTip = "In the neighbor report of " + fullName(n.via) + ", at the signal-to-noise ratio it heard";
        about.rows.push_back(std::move(r));
    }
    none(about);
    groups.push_back(std::move(about));

    if (u.mqtt && !u.scanView) {
        Group g{"Via MQTT", {}};
        addNodes(g, u.viaMqtt);
        none(g);
        groups.push_back(std::move(g));
    }
    return groups;
}

void DiscoveryWindow::fillRow(const RowWidgets &w, const RowText &t) {
    setText(*w.name, ui::validUtf8(t.name));
    setTooltip(*w.name, ui::validUtf8(t.nameTip));
    setText(*w.detail, ui::validUtf8(t.detail));
    setTooltip(*w.detail, ui::validUtf8(t.detailTip));
    w.detail->set_visible(!t.detail.empty());
}

void DiscoveryWindow::clearView() {
    m_haveUpdate = false;
    m_update = {};
    m_header.set_subtitle("");
    m_notice.hide();
    removeGroups();
    m_scanNote.hide();
    m_rule.hide();
    m_footer.hide();
    syncButtons();
}

void DiscoveryWindow::removeGroups() {
    m_rows.clear();
    m_lists.clear();
    m_shown.clear();
    if (!m_groups) return;
    m_page.remove(*m_groups);
    m_groups.reset();
}

bool DiscoveryWindow::onListEdge(Gtk::ListBox &list, Gtk::DirectionType direction) {
    if (direction != Gtk::DIR_UP && direction != Gtk::DIR_DOWN) return false;
    const auto at = std::find(m_lists.begin(), m_lists.end(), &list);
    if (at == m_lists.end()) return false;
    const bool down = direction == Gtk::DIR_DOWN;
    if (down ? at + 1 != m_lists.end() : at != m_lists.begin()) {
        (*(down ? at + 1 : at - 1))->child_focus(direction);
        return true;
    }
    // The first group's heading, or the room under the last row.
    const Glib::RefPtr<Gtk::Adjustment> adj = m_scroll.get_vadjustment();
    adj->set_value(down ? adj->get_upper() - adj->get_page_size() : adj->get_lower());
    return true;
}

void DiscoveryWindow::setUpdate(const DiscoveryUpdate &u, gint64 receivedAt) {
    // The groups of a Discovery closed since.
    if (!get_visible()) return;
    m_update = u;
    m_haveUpdate = true;
    // The core's clock to this one, as NodeView maps it.
    m_startedMono = receivedAt - (gint64)(uint32_t)(u.nowMs - u.startedMs) * 1000;
    showGroups(groupsFor(u));
    m_header.set_subtitle(ui::validUtf8(subtitleFor(u)));

    std::string scanNote;
    if (u.run == Run::Scan) {
        scanNote = "Listening on " + u.runPreset + ": only what is heard there is listed.";
    } else if (u.scanView) {
        scanNote = "What was heard on " + u.scanPreset +
                   " in the scan. Clear, or a sweep, lists this node's own mesh again.";
    }
    setText(m_scanNote, ui::validUtf8(scanNote));
    m_scanNote.set_visible(!scanNote.empty());

    // In front while the radio is away from its mesh, as the LVGL screen's
    // modal is: closing it brings the radio home.
    const bool scanning = u.run == Run::Scan;
    if (get_modal() != scanning) set_modal(scanning);
    syncButtons();

    const bool running = u.run != Run::None;
    m_progress.set_visible(running);
    setTooltip(m_progress, u.saving ? ui::validUtf8("Saving to " + shownPath(u.savePath)) : "Not saved");
    m_wardrive.set_visible(u.wardrive);
    if (u.wardrive) setText(m_wardrive, ui::validUtf8(wardriveText(u)));
    m_rule.set_visible(running || u.wardrive);
    m_footer.set_visible(running || u.wardrive);
    tick();
}

void DiscoveryWindow::showGroups(std::vector<Group> groups) {
    bool same = m_groups && groups.size() == m_shown.size();
    for (size_t g = 0; same && g < groups.size(); g++) {
        same = groups[g].heading == m_shown[g].heading && groups[g].rows.size() == m_shown[g].rows.size();
        for (size_t r = 0; same && r < groups[g].rows.size(); r++) same = groups[g].rows[r].id == m_shown[g].rows[r].id;
    }
    if (same) {
        size_t i = 0;
        for (const Group &g : groups)
            for (const RowText &t : g.rows) fillRow(m_rows[i++], t);
        m_shown = std::move(groups);
        return;
    }

    // Where the focus was: on a node, kept on it wherever it went, or else in
    // a group, kept in that.
    bool hadFocus = false;
    uint32_t focusId = 0;
    std::string focusGroup;
    Gtk::Widget *focus = get_focus();
    if (focus && m_groups && focus->is_ancestor(*m_groups)) {
        hadFocus = true;
        for (const RowWidgets &w : m_rows) {
            if (focus != w.row && !focus->is_ancestor(*w.row)) continue;
            focusId = w.id;
            focusGroup = m_shown[w.group].heading;
            break;
        }
    }
    const double scrolled = m_scroll.get_vadjustment()->get_value();
    removeGroups();

    m_groups = std::make_unique<Gtk::Box>(Gtk::ORIENTATION_VERTICAL);
    for (size_t g = 0; g < groups.size(); g++) {
        auto *heading = Gtk::manage(new Gtk::Label(ui::validUtf8(groups[g].heading)));
        heading->set_xalign(0.0f);
        heading->get_style_context()->add_class("cam-disc-group");
        if (g == 0) heading->get_style_context()->add_class("cam-first");
        auto *frame = Gtk::manage(new Gtk::Frame);
        auto *list = Gtk::manage(new Gtk::ListBox);
        list->set_selection_mode(Gtk::SELECTION_NONE);
        list->set_header_func(sigc::ptr_fun(ui::rowSeparators));
        // keynav-failed, which gtkmm 3 has no signal for.
        g_signal_connect(list->gobj(), "keynav-failed",
                         G_CALLBACK(+[](GtkListBox *box, GtkDirectionType d, gpointer self) -> gboolean {
                             return static_cast<DiscoveryWindow *>(self)->onListEdge(*Glib::wrap(box),
                                                                                    (Gtk::DirectionType)d);
                         }),
                         this);
        m_lists.push_back(list);
        frame->add(*list);
        m_groups->pack_start(*heading, false, false);
        m_groups->pack_start(*frame, false, false);
        for (const RowText &t : groups[g].rows) {
            // Focusable, so the keyboard reads down the list, but nothing to
            // activate.
            auto *row = Gtk::manage(new Gtk::ListBoxRow);
            row->set_activatable(false);
            row->get_style_context()->add_class("cam-disc-row");
            auto *box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
            auto *name = Gtk::manage(new Gtk::Label);
            name->set_xalign(0.0f);
            name->set_ellipsize(Pango::ELLIPSIZE_END);
            if (t.id == 0) name->get_style_context()->add_class("cam-dim");
            auto *detail = Gtk::manage(new Gtk::Label);
            detail->set_xalign(1.0f);
            detail->get_style_context()->add_class("cam-dim");
            box->pack_start(*name, true, true);
            box->pack_end(*detail, false, false);
            row->add(*box);
            list->add(*row);
            m_rows.push_back({row, name, detail, g, t.id});
        }
    }
    m_page.pack_start(*m_groups, false, false);
    m_groups->show_all();
    size_t i = 0;
    for (const Group &g : groups)
        for (const RowText &t : g.rows) fillRow(m_rows[i++], t);
    m_shown = std::move(groups);

    if (hadFocus) {
        Gtk::ListBoxRow *to = nullptr;
        for (const RowWidgets &w : m_rows) {
            if (focusId != 0 && w.id == focusId) {
                to = w.row;
                break;
            }
        }
        for (size_t k = 0; !to && k < m_rows.size(); k++)
            if (m_shown[m_rows[k].group].heading == focusGroup) to = m_rows[k].row;
        if (!to && !m_rows.empty()) to = m_rows.front().row;
        if (to) to->grab_focus();
    }
    // After the focus, which would scroll to a row not yet placed.
    m_scroll.get_vadjustment()->set_value(scrolled);
}

void DiscoveryWindow::syncButtons() {
    const bool running = m_haveUpdate && m_update.run != Run::None;
    m_sweep.set_sensitive(m_haveUpdate && !running);
    m_scan.set_sensitive(m_haveUpdate && !running && !m_update.presets.empty());
    setTooltip(m_scan, m_haveUpdate && m_update.presets.empty() ? kNoPresetTip : kScanTip);
    m_save.set_sensitive(m_haveUpdate);
    m_clear.set_sensitive(m_haveUpdate);
    const Glib::ustring label = running ? "Cancel" : "Clear";
    if (m_clear.get_label() != label) m_clear.set_label(label);
    Glib::ustring tip = kClearTip;
    if (running && m_update.run == Run::Sweep) tip = "End the sweep, keeping what it heard (C)";
    else if (running) tip = ui::validUtf8("End the scan, keeping what it heard: the radio goes back to " +
                                          homeText(m_update) + " (C)");
    setTooltip(m_clear, tip);
}

bool DiscoveryWindow::tick() {
    if (!m_haveUpdate || m_update.run == Run::None) return true;
    const uint32_t window = m_update.windowMs;
    const uint32_t elapsed = (uint32_t)std::max<gint64>(0, (g_get_monotonic_time() - m_startedMono) / 1000);
    m_progress.set_fraction(window ? std::min(1.0, (double)elapsed / window) : 1.0);
    const std::string what = m_update.run == Run::Scan ? "Scanning " + m_update.runPreset : std::string("Sweeping");
    const Glib::ustring text = ui::validUtf8(what + " \u00b7 " + spanText(std::min(elapsed, window)) + " of " +
                                             runLengthText(window) + (m_update.saving ? " \u00b7 saving" : ""));
    if (m_progress.get_text() != text) m_progress.set_text(text);
    return true;
}

void DiscoveryWindow::showNote(const DiscoveryNote &n) {
    using File = DiscoveryNote::File;
    std::string text = n.text;
    const char *gap = text.empty() ? "" : " ";
    if (n.file == File::Saved) text += gap + ("Saved to " + shownPath(n.path) + ".");
    else if (n.file == File::NotWritten) text += gap + ("The file " + shownPath(n.path) + " could not be written.");
    showNotice(text, n.error);
}

void DiscoveryWindow::mayRun(const corehost::DiscoveryMayRun &m) {
    if (!get_visible() || !m_haveUpdate) return;
    // A second answer, to a key pressed twice.
    if (m_dialog && m_dialog->get_visible()) {
        m_dialog->present();
        return;
    }
    if (m.scan) openScan();
    else openSweep();
}

void DiscoveryWindow::ask(bool scan) {
    if (!m_haveUpdate) return;
    if (scan && m_update.presets.empty()) {
        showNotice(kNoPresetText, false);
        return;
    }
    corehost::askDiscoveryRun(scan);
}

// The LVGL screen's length picker, and its Save toggle, for a sweep.
void DiscoveryWindow::openSweep() {
    Gtk::Button *start = nullptr;
    std::unique_ptr<Gtk::Dialog> dialog = runDialog(*this, "Sweep", start);
    auto *page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));
    page->get_style_context()->add_class("cam-disc-dialog");
    Gtk::ComboBoxText *lengths = addLength(*page, m_sweepMs);
    Gtk::CheckButton *save = addSave(*page, m_saveRun, m_update.saveDir);
    page->pack_start(*dimLabel("One NodeInfo request goes to the mesh, answered from up to 3 hops away; the nodes "
                               "that answer are listed as they are heard. One sweep a minute, at most."),
                     false, false);
    dialog->get_content_area()->pack_start(*page, true, true);

    dialog->signal_response().connect([this, lengths, save](int response) {
        m_dialog->hide();
        const int row = lengths->get_active_row_number();
        if (response != Gtk::RESPONSE_ACCEPT || row < 0 || row >= (int)G_N_ELEMENTS(kRunLengths)) return;
        m_sweepMs = kRunLengths[row].ms;
        m_saveRun = save->get_active();
        corehost::startDiscoverySweep(m_sweepMs, m_saveRun);
    });
    page->show_all();
    // Enter starts.
    start->grab_focus();
    m_dialog = std::move(dialog);
    m_dialog->present();
}

// The LVGL screen's preset picker, then its length picker, as one.
void DiscoveryWindow::openScan() {
    if (m_update.presets.empty()) {
        showNotice(kNoPresetText, false);
        return;
    }
    Gtk::Button *start = nullptr;
    std::unique_ptr<Gtk::Dialog> dialog = runDialog(*this, "Scan a Preset", start);
    auto *page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));
    page->get_style_context()->add_class("cam-disc-dialog");

    auto *heading = Gtk::manage(new Gtk::Label("_Preset", true));
    heading->set_xalign(0.0f);
    auto *list = Gtk::manage(new Gtk::ListBox);
    list->set_selection_mode(Gtk::SELECTION_BROWSE);
    // A click picks; a double click, or Enter, starts.
    list->set_activate_on_single_click(false);
    list->set_header_func(sigc::ptr_fun(ui::rowSeparators));
    std::vector<uint8_t> indices;
    Gtk::ListBoxRow *picked = nullptr;
    for (const DiscoveryPreset &p : m_update.presets) {
        auto *row = Gtk::manage(new Gtk::ListBoxRow);
        row->get_style_context()->add_class("cam-disc-preset");
        auto *box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
        auto *name = Gtk::manage(new Gtk::Label(ui::validUtf8(p.name)));
        name->set_xalign(0.0f);
        auto *detail = Gtk::manage(new Gtk::Label(ui::validUtf8(presetDetail(p))));
        detail->set_xalign(0.0f);
        detail->get_style_context()->add_class("cam-dim");
        box->pack_start(*name, false, false);
        box->pack_start(*detail, false, false);
        row->add(*box);
        list->add(*row);
        // The one last scanned, else the first.
        if (!picked || (int)p.index == m_scanPreset) picked = row;
        indices.push_back(p.index);
    }
    list->select_row(*picked);
    heading->set_mnemonic_widget(*list);
    auto *scroll = Gtk::manage(new Gtk::ScrolledWindow);
    scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    scroll->set_propagate_natural_height(true);
    scroll->set_max_content_height(kPresetListHeight);
    scroll->add(*list);
    auto *frame = Gtk::manage(new Gtk::Frame);
    frame->add(*scroll);
    auto *presetBox = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
    presetBox->pack_start(*heading, false, false);
    presetBox->pack_start(*frame, false, false);
    page->pack_start(*presetBox, false, false);

    Gtk::ComboBoxText *lengths = addLength(*page, m_scanMs);
    Gtk::CheckButton *save = addSave(*page, m_saveRun, m_update.saveDir);
    // The cost, before it is paid, as the LVGL picker says it.
    page->pack_start(*dimLabel("While it scans, this node hears nothing of its own mesh, and finds only nodes that "
                               "share its primary channel's key. The radio goes back to " +
                               homeText(m_update) +
                               " when the time is up, on Cancel, or when Discovery closes; until then Discovery "
                               "stays in front."),
                     false, false);
    dialog->get_content_area()->pack_start(*page, true, true);

    Gtk::Dialog *raw = dialog.get();
    list->signal_row_activated().connect([raw](Gtk::ListBoxRow *) { raw->response(Gtk::RESPONSE_ACCEPT); });
    dialog->signal_response().connect([this, list, lengths, save, indices](int response) {
        m_dialog->hide();
        const Gtk::ListBoxRow *row = list->get_selected_row();
        const int at = row ? row->get_index() : -1;
        const int length = lengths->get_active_row_number();
        if (response != Gtk::RESPONSE_ACCEPT || at < 0 || at >= (int)indices.size() || length < 0 ||
            length >= (int)G_N_ELEMENTS(kRunLengths))
            return;
        m_scanPreset = indices[at];
        m_scanMs = kRunLengths[length].ms;
        m_saveRun = save->get_active();
        corehost::startPresetScan(indices[at], m_scanMs, m_saveRun);
    });
    page->show_all();
    // The arrows pick and Enter starts, from the preset picked.
    picked->grab_focus();
    m_dialog = std::move(dialog);
    m_dialog->present();
}

void DiscoveryWindow::stopOrClear() {
    if (m_haveUpdate) corehost::stopOrClearDiscovery();
}

void DiscoveryWindow::save() {
    if (m_haveUpdate) corehost::saveDiscovery();
}

void DiscoveryWindow::showNotice(const std::string &text, bool error) {
    if (!get_visible()) {
        m_signalNote.emit("Discovery: " + text, error);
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

bool DiscoveryWindow::onKey(GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if ((e->keyval == GDK_KEY_Escape && mods == 0) ||
        (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W))) {
        hide();
        return true;
    }
    // W, P, C and S, as the LVGL screen has them, whether or not the button
    // is there to press: the core says why not.
    if (mods != 0 && mods != GDK_SHIFT_MASK) return false;
    switch (gdk_keyval_to_lower(e->keyval)) {
    case GDK_KEY_w: ask(false); return true;
    case GDK_KEY_p: ask(true); return true;
    case GDK_KEY_c: stopOrClear(); return true;
    case GDK_KEY_s: save(); return true;
    default: return false;
    }
}
