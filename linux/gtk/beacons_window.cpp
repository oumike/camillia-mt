// SPDX-License-Identifier: GPL-3.0-or-later
#include "beacons_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <gtkmm/listboxrow.h>

#include <ctype.h>
#include <stdio.h>

#include <algorithm>
#include <string>

#include "ui_util.h"

namespace {

constexpr int kDefaultWidth = 520;
constexpr int kDefaultHeight = 560;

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

std::string plural(long n, const char *one, const char *many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

// "Just now", "5 minutes ago": NodeView's, for when a node was heard.
std::string ageText(gint64 heardMono) {
    const gint64 s = std::max<gint64>(0, (g_get_monotonic_time() - heardMono) / G_USEC_PER_SEC);
    if (s < 60) return "Just now";
    if (s < 3600) return plural((long)(s / 60), "minute", "minutes") + " ago";
    if (s < 86400) return plural((long)(s / 3600), "hour", "hours") + " ago";
    return plural((long)(s / 86400), "day", "days") + " ago";
}

// "2 h 5 min". Coarse, as the LVGL screen has it: beacons come minutes to
// hours apart.
std::string spanText(uint32_t ms) {
    const uint32_t s = ms / 1000;
    if (s < 60) return std::to_string(s) + " s";
    if (s < 3600) return std::to_string(s / 60) + " min";
    if (s < 86400) {
        const uint32_t min = s % 3600 / 60;
        return std::to_string(s / 3600) + " h" + (min ? " " + std::to_string(min) + " min" : "");
    }
    return plural((long)(s / 86400), "day", "days");
}

// What a beacon offers: whichever of a channel, a preset, a region and a slot
// it carried. Nothing is an answer too.
std::string offerText(const corehost::HeardBeacon &b) {
    std::vector<std::string> parts;
    if (b.hasChannel) {
        std::string channel = b.channel.empty() ? "an unnamed channel" : "#" + b.channel;
        // AEAD: a channel set up here with its name and key, but not AEAD,
        // would not hear it.
        if (b.channelKey && b.aead) channel += " (with its key, AEAD)";
        else if (b.channelKey) channel += " (with its key)";
        else if (b.aead) channel += " (AEAD)";
        parts.push_back(channel);
    }
    if (!b.preset.empty()) parts.push_back(b.preset);
    if (!b.region.empty()) parts.push_back(b.region);
    if (b.hasSlot) parts.push_back("slot " + std::to_string(b.slot));
    if (parts.empty()) return "Offers nothing";
    std::string out = "Offers ";
    for (size_t i = 0; i < parts.size(); i++) out += (i ? " \u00b7 " : "") + parts[i];
    return out;
}

std::string signalText(const corehost::HeardBeacon &b) {
    char buf[64];
    snprintf(buf, sizeof(buf), "SNR %.1f dB \u00b7 RSSI %.0f dBm \u00b7 ", (double)b.snr, (double)b.rssi);
    std::string out = buf;
    // "Direct" is a claim only a known hop count makes, as in Nodes.
    if (b.hops < 0) out += "hops not known";
    else if (b.hops == 0) out += "direct";
    else out += plural(b.hops, "hop", "hops");
    // The number, unless it is the name already.
    const std::string id = ui::nodeIdText(b.sender.id);
    if (ui::displayName(b.sender) != id) out = id + " \u00b7 " + out;
    return out;
}

// "Last sent today at 14:32."
std::string lastSentText(const corehost::OwnBeacon &o) {
    if (!ui::validTime(o.lastEpoch)) return "Not sent yet.";
    std::string day = ui::dayText((time_t)o.lastEpoch);
    if (day == "Today" || day == "Yesterday") day[0] = (char)tolower((unsigned char)day[0]);
    else day = "on " + day;
    return "Last sent " + day + (o.lastClock.empty() ? "" : " at " + o.lastClock) + ".";
}

}  // namespace

// A beacon heard: who sent it and when, what it says and offers, and how it
// came.
class BeaconCard : public Gtk::ListBoxRow {
public:
    BeaconCard() {
        get_style_context()->add_class("cam-beacon");
        set_activatable(false);
        set_selectable(false);
        m_name.get_style_context()->add_class("cam-beacon-name");
        m_name.set_xalign(0.0f);
        m_name.set_ellipsize(Pango::ELLIPSIZE_END);
        m_age.get_style_context()->add_class("cam-dim");
        m_top.pack_start(m_name, true, true);
        m_top.pack_end(m_age, false, false);
        m_box.pack_start(m_top, false, false);
        for (Gtk::Label *label : {&m_message, &m_offer, &m_signal, &m_repeats}) {
            label->set_xalign(0.0f);
            label->set_line_wrap(true);
            label->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
            m_box.pack_start(*label, false, false);
        }
        m_signal.get_style_context()->add_class("cam-dim");
        m_repeats.get_style_context()->add_class("cam-dim");
        add(m_box);
        show_all();
        m_message.set_no_show_all(true);
        m_repeats.set_no_show_all(true);
    }

    void set(const corehost::HeardBeacon &b, gint64 heardMono) {
        m_heardMono = heardMono;
        m_name.set_text(ui::validUtf8(ui::displayName(b.sender)));
        // Wrapped, not cut short: the one thing its sender wrote by hand.
        m_message.set_text(ui::validUtf8("\u201c" + b.message + "\u201d"));
        m_message.set_visible(!b.message.empty());
        m_offer.set_text(ui::validUtf8(offerText(b)));
        m_signal.set_text(ui::validUtf8(signalText(b)));
        // How far apart it has come: when it is worth looking again.
        if (b.count > 1) m_repeats.set_text("Heard " + plural(b.count, "time", "times") + ", about " +
                                            spanText(b.gapMs) + " apart");
        m_repeats.set_visible(b.count > 1);
        tick();
    }

    void tick() {
        const std::string age = ageText(m_heardMono);
        if (m_age.get_text() != age) m_age.set_text(age);
    }

private:
    gint64     m_heardMono = 0;
    Gtk::Box   m_box{Gtk::ORIENTATION_VERTICAL, 2};
    Gtk::Box   m_top{Gtk::ORIENTATION_HORIZONTAL, 12};
    Gtk::Label m_name;
    Gtk::Label m_age;
    Gtk::Label m_message;
    Gtk::Label m_offer;
    Gtk::Label m_signal;
    Gtk::Label m_repeats;
};

BeaconsWindow::BeaconsWindow(Gtk::Window &parent) {
    set_title("Beacons");
    set_transient_for(parent);
    m_header.set_title("Beacons");
    m_header.set_show_close_button(true);
    m_clear.set_label("Clear");
    m_clear.set_tooltip_text("Forget the beacons heard");
    m_clear.set_sensitive(false);
    m_clear.signal_clicked().connect([] { corehost::clearBeacons(); });
    m_header.pack_end(m_clear);
    set_titlebar(m_header);

    m_own.get_style_context()->add_class("cam-beacon-own");
    m_own.set_xalign(0.0f);
    m_own.set_line_wrap(true);
    m_own.set_line_wrap_mode(Pango::WRAP_WORD_CHAR);

    m_emptyTitle.get_style_context()->add_class("cam-beacon-empty-title");
    m_emptyText.get_style_context()->add_class("cam-dim");
    m_emptyText.set_line_wrap(true);
    m_emptyText.set_justify(Gtk::JUSTIFY_CENTER);
    m_emptyText.set_max_width_chars(48);
    m_empty.get_style_context()->add_class("cam-beacon-empty");
    m_empty.set_valign(Gtk::ALIGN_CENTER);
    m_empty.pack_start(m_emptyTitle, false, false);
    m_empty.pack_start(m_emptyText, false, false);
    m_empty.show_all();
    m_list.set_placeholder(m_empty);
    m_list.set_selection_mode(Gtk::SELECTION_NONE);
    m_list.set_header_func(sigc::ptr_fun(ui::rowSeparators));
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.add(m_list);

    m_box.pack_start(m_own, false, false);
    m_box.pack_start(m_separator, false, false);
    m_box.pack_start(m_scroll, true, true);
    add(m_box);

    // Closed, it is only hidden, to open again as it was left.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    // The clocks run only while they can be seen.
    signal_show().connect([this] {
        tick();
        m_timer = Glib::signal_timeout().connect_seconds(sigc::mem_fun(*this, &BeaconsWindow::tick), 1);
    });
    signal_hide().connect([this] { m_timer.disconnect(); });
    signal_key_press_event().connect(sigc::mem_fun(*this, &BeaconsWindow::onKey), false);

    int width = kDefaultWidth, height = kDefaultHeight;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        height = std::min(height, area.get_height() * 9 / 10);
    }
    set_default_size(width, height);
    show_all_children();
}

BeaconsWindow::~BeaconsWindow() {
    m_timer.disconnect();
    m_cards.clear();
}

void BeaconsWindow::setBeacons(const corehost::BeaconsChanged &ev, gint64 receivedAt) {
    m_beacons = ev;
    m_dueMono = receivedAt + (gint64)ev.own.nextInMs * 1000;
    // The cards in place, so the list keeps where it was scrolled to.
    while (m_cards.size() > ev.heard.size()) {
        m_list.remove(*m_cards.back());
        m_cards.pop_back();
    }
    while (m_cards.size() < ev.heard.size()) {
        m_cards.push_back(std::make_unique<BeaconCard>());
        m_list.add(*m_cards.back());
    }
    for (size_t i = 0; i < ev.heard.size(); i++) {
        // The core's clock to this one, as NodeView maps it.
        const gint64 heardMono = receivedAt - (gint64)(uint32_t)(ev.nowMs - ev.heard[i].heardMs) * 1000;
        m_cards[i]->set(ev.heard[i], heardMono);
    }
    m_clear.set_sensitive(!ev.heard.empty());

    if (!ev.listening) m_header.set_subtitle("Not listening");
    else if (ev.heard.empty()) m_header.set_subtitle("Listening");
    else m_header.set_subtitle("Listening \u00b7 " + std::to_string(ev.heard.size()) + " heard");
    // Two silences, and which one it is is the point: nothing to hear, or
    // not listening.
    if (ev.listening) {
        m_emptyTitle.set_text("No beacons heard yet");
        m_emptyText.set_text("A beacon is heard only while its sender has retuned to this node's channel, preset "
                             "and region, and it comes again on that node's own schedule, minutes to hours "
                             "apart. Those heard stay here until cleared.");
    } else {
        m_emptyTitle.set_text("Not listening");
        m_emptyText.set_text("Listen, under Mesh Services in Preferences, lists the beacons other meshes send. "
                             "A beacon is only shown here, never applied to the radio.");
    }
    showOwn();
}

void BeaconsWindow::showOwn() {
    using State = corehost::OwnBeacon::State;
    const corehost::OwnBeacon &own = m_beacons.own;
    // When the next try is, to the minute, as it counts down.
    std::string in = "now";
    const gint64 left = m_dueMono - g_get_monotonic_time();
    if ((own.state == State::Waiting || own.state == State::HeldAirtime) && left > 0) {
        const gint64 minutes = (left + 60 * G_USEC_PER_SEC - 1) / (60 * G_USEC_PER_SEC);
        in = "in " + (minutes < 60 ? std::to_string(minutes) + " min" : spanText((uint32_t)(minutes * 60000)));
    }
    std::string text;
    switch (own.state) {
    case State::Off:
        text = "Your own beacon is off. Broadcast, under Mesh Services in Preferences, sends one.";
        break;
    case State::Licensed: text = "Your own beacon is off while licensed."; break;
    case State::NoRadio: text = "Your own beacon is not sent: the radio is not running."; break;
    case State::Hidden: text = "Your own beacon is not sent while the role is Client (hidden)."; break;
    case State::Waiting: text = "Your own beacon goes to " + own.target + " " + in + ". " + lastSentText(own); break;
    case State::HeldScan: text = "Your own beacon is held while a Discovery scan has the radio."; break;
    case State::HeldAirtime:
        text = "Your own beacon is held: this node has had its share of airtime in " + own.region +
               ". It tries again " + in + ".";
        break;
    case State::HeldPreset:
        text = "Your own beacon is not sent: " + own.target + " is not available in " + own.region + ".";
        break;
    }
    if (m_own.get_text() != text) m_own.set_text(ui::validUtf8(text));
}

bool BeaconsWindow::tick() {
    for (auto &card : m_cards) card->tick();
    showOwn();
    return true;
}

bool BeaconsWindow::onKey(GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if ((e->keyval == GDK_KEY_Escape && mods == 0) ||
        (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W))) {
        hide();
        return true;
    }
    return false;
}
