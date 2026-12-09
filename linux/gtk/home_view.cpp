// SPDX-License-Identifier: GPL-3.0-or-later
#include "home_view.h"

#include <giomm/themedicon.h>
#include <glibmm/markup.h>
#include <gtkmm/listboxrow.h>
#include <gtkmm/viewport.h>
#include <pangomm/layout.h>

#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <initializer_list>

#include "ui_util.h"

namespace {

using Kind = ChartWindow::Kind;

// The LVGL dashboard's chart cards (buildGlanceChartCard()): the Tools charts'
// colours, a coarser grid and no scales.
constexpr uint32_t kPlot = 0x0F2A5C;
constexpr uint32_t kGrid = 0x335D9D;
constexpr double   kGridOpacity = 0.4;
constexpr int      kChartHeight = 64;

// A measure a chart card plots, and its part of the card's reading.
struct Series {
    const char *name;
    uint32_t    color;    // the LVGL series'
    float       lo, hi;   // the chart's range
    int         decimals;
    const char *unit;
};
// Each card's two: channel use and air time, then SNR and RSSI.
constexpr Series kSeries[2][2] = {
    {{"ch", 0x4FD1C5, 0, 100, 0, "%"}, {"air", 0xF6AD55, 0, 100, 0, "%"}},
    {{"snr", 0x68D391, -25, 15, 1, ""}, {"rssi", 0xF687B3, -130, -30, 0, ""}},
};

Kind cardKind(int card) {
    return card == 0 ? Kind::Channel : Kind::Signal;
}

const std::vector<float> &samples(const corehost::ChartsUpdate &u, int card, int series) {
    if (card == 0) return series == 0 ? u.chUtil : u.airUtil;
    return series == 0 ? u.snr : u.rssi;
}

// The wordmark's camellias (glanceAddCamellia()).
constexpr uint32_t kPetal = 0xE0457B;
constexpr uint32_t kHeart = 0xF6C343;

// A node card's rows: as many as its height takes, between these.
constexpr int kNodeRowsMin = 3;
constexpr int kNodeRowsMax = 12;
constexpr int kRowGap = 4;

// The messages listed, as many as the LVGL ticker carries
// (kHomeTickerMaxMsgs), and those kept to list.
constexpr size_t kMessagesShown = 3;
constexpr size_t kMessagesKept = 16;

void setColor(const Cairo::RefPtr<Cairo::Context> &cr, uint32_t rgb, double alpha = 1.0) {
    cr->set_source_rgba(((rgb >> 16) & 0xFF) / 255.0, ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0, alpha);
}

// The middle of the pixel a coordinate falls in, where a line 1 pixel wide is
// sharp.
double crisp(double v) {
    return floor(v) + 0.5;
}

std::string esc(const Glib::ustring &s) {
    return Glib::Markup::escape_text(s).raw();
}

// Only on a change: setting a label lays the page out again.
void setText(Gtk::Label &label, const Glib::ustring &text) {
    if (label.get_text() != text) label.set_text(text);
}

void setMarkup(Gtk::Label &label, const Glib::ustring &markup) {
    if (label.get_label() != markup) label.set_markup(markup);
}

void setGood(Gtk::Widget &w, bool good) {
    auto style = w.get_style_context();
    style->remove_class(good ? "cam-home-bad" : "cam-home-good");
    style->add_class(good ? "cam-home-good" : "cam-home-bad");
}

// The newest sample as the card's reading writes it, "--" when there is none.
std::string reading(const std::vector<float> &v, const Series &s) {
    if (v.empty() || !isfinite(v.back())) return "--";
    float x = v.back();
    if (fabsf(x) < (s.decimals ? 0.05f : 0.5f)) x = 0;   // not "-0"
    char text[24];
    snprintf(text, sizeof text, "%.*f%s", s.decimals, (double)x, s.unit);
    return text;
}

// "12s", "5m", "3h", "2d": how long ago, as the LVGL node cards write it
// (homeDashFormatAge()).
std::string ageText(int32_t ms) {
    const unsigned s = ms <= 0 ? 0 : (unsigned)ms / 1000;
    char text[16];
    if (s < 60)
        snprintf(text, sizeof text, "%us", s);
    else if (s < 3600)
        snprintf(text, sizeof text, "%um", s / 60);
    else if (s < 86400)
        snprintf(text, sizeof text, "%uh", s / 3600);
    else
        snprintf(text, sizeof text, "%ud", s / 86400);
    return text;
}

// The first of these icons that the theme has.
Glib::RefPtr<const Gio::Icon> themedIcon(const std::vector<Glib::ustring> &names) {
    return Gio::ThemedIcon::create(names);
}

Gtk::Label *heading(const char *text) {
    auto *label = Gtk::manage(new Gtk::Label(text));
    label->set_xalign(0.0f);
    label->set_ellipsize(Pango::ELLIPSIZE_END);
    label->get_style_context()->add_class("cam-home-heading");
    return label;
}

// A card that opens what it sums up.
void makeCard(Gtk::Button &card, Gtk::Widget &content, const char *tooltip) {
    card.add(content);
    card.set_relief(Gtk::RELIEF_NONE);
    card.set_focus_on_click(false);
    card.set_tooltip_text(tooltip);
    card.get_style_context()->add_class("cam-home-card");
}

}  // namespace

HomeView::HomeView() {
    set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    add(m_page);
    if (auto *viewport = dynamic_cast<Gtk::Viewport *>(get_child())) viewport->set_shadow_type(Gtk::SHADOW_NONE);
    m_page.get_style_context()->add_class("cam-home");

    // The band: the date, and at the right GPS, the network and the battery,
    // each once the core has said.
    m_band.get_style_context()->add_class("cam-home-band");
    m_date.set_xalign(0.0f);
    m_date.set_ellipsize(Pango::ELLIPSIZE_END);
    m_band.pack_start(m_date, true, true);
    m_gpsIcon.set(themedIcon({"find-location-symbolic", "mark-location-symbolic", "location-services-active-symbolic"}),
                  Gtk::ICON_SIZE_MENU);
    m_gps.pack_start(m_gpsIcon, false, false);
    m_gps.pack_start(m_sats, false, false);
    m_gpsIcon.show();
    m_sats.show();
    for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{&m_gps, &m_network, &m_battery}) {
        w->set_no_show_all(true);
        m_band.pack_start(*w, false, false);
    }
    m_battery.set_tooltip_text("Battery");
    m_page.pack_start(m_band, false, false);

    // The wordmark, a camellia either side, sized to it (measure()).
    m_title.set_text("Camillia");
    m_title.get_style_context()->add_class("cam-home-wordmark");
    m_wordmark.set_halign(Gtk::ALIGN_CENTER);
    m_wordmark.pack_start(m_flowers[0], false, false);
    m_wordmark.pack_start(m_title, false, false);
    m_wordmark.pack_start(m_flowers[1], false, false);
    for (Gtk::DrawingArea &flower : m_flowers) {
        flower.set_valign(Gtk::ALIGN_CENTER);
        flower.signal_draw().connect(
            [area = &flower](const Cairo::RefPtr<Cairo::Context> &cr) { return drawCamellia(cr, *area); });
    }
    m_page.pack_start(m_wordmark, false, false);
    m_page.pack_start(m_rule, false, false);

    // The hero: this node's name over the time, its particulars beside them;
    // and the weather, while there is a reading, which opens Weather.
    m_name.set_xalign(0.0f);
    m_name.set_ellipsize(Pango::ELLIPSIZE_END);
    m_name.get_style_context()->add_class("cam-home-name");
    m_clock.set_xalign(0.0f);
    m_clock.get_style_context()->add_class("cam-home-big");
    m_nodeReading.set_valign(Gtk::ALIGN_CENTER);
    m_nodeReading.pack_start(m_name, false, false);
    m_nodeReading.pack_start(m_clock, false, false);
    m_nodeCell.pack_start(m_nodeReading, true, true);
    m_wxIcon.set_pixel_size(24);
    m_wxSky.set_xalign(0.0f);
    m_wxSky.set_ellipsize(Pango::ELLIPSIZE_END);
    m_wxSky.get_style_context()->add_class("cam-home-sky");
    m_wxSkyRow.pack_start(m_wxIcon, false, false);
    m_wxSkyRow.pack_start(m_wxSky, true, true);
    m_wxTemp.set_xalign(0.0f);
    m_wxTemp.get_style_context()->add_class("cam-home-big");
    m_wxReading.set_valign(Gtk::ALIGN_CENTER);
    m_wxReading.pack_start(m_wxSkyRow, false, false);
    m_wxReading.pack_start(m_wxTemp, false, false);
    m_wxInner.pack_start(m_wxReading, true, true);
    for (Gtk::Label *detail : {&m_nodeDetail, &m_wxDetail}) {
        detail->set_xalign(1.0f);
        detail->set_justify(Gtk::JUSTIFY_RIGHT);
        detail->set_valign(Gtk::ALIGN_CENTER);
        detail->set_ellipsize(Pango::ELLIPSIZE_END);
        detail->get_style_context()->add_class("cam-dim");
        detail->get_style_context()->add_class("cam-home-detail");
    }
    m_nodeCell.pack_start(m_nodeDetail, false, false);
    m_nodeCell.set_valign(Gtk::ALIGN_CENTER);
    m_wxInner.pack_start(m_wxDetail, false, false);
    m_wxButton.add(m_wxInner);
    m_wxButton.set_relief(Gtk::RELIEF_NONE);
    m_wxButton.set_focus_on_click(false);
    m_wxButton.set_tooltip_text("Open Weather");
    m_wxButton.signal_clicked().connect([this] { m_weatherSignal.emit(); });
    m_wxButton.show_all();
    m_wxCell.get_style_context()->add_class("cam-home-wx");
    m_wxCell.set_valign(Gtk::ALIGN_CENTER);
    m_wxCell.pack_start(m_wxButton, true, true);
    m_wxCell.set_no_show_all(true);
    // Halves while both show; the node's the whole width when it is alone.
    m_hero.set_homogeneous(true);
    m_hero.pack_start(m_nodeCell, true, true);
    m_hero.pack_start(m_wxCell, true, true);
    m_page.pack_start(m_hero, false, false);

    // The charts, each opening its window.
    static const char *const kChartHeads[2] = {"CHANNEL UTIL", "SNR / RSSI"};
    static const char *const kChartTips[2] = {"Open Channel Use", "Open SNR / RSSI"};
    for (int i = 0; i < 2; i++) {
        auto *box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
        auto *top = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
        top->pack_start(*heading(kChartHeads[i]), true, true);
        m_chartValues[i].get_style_context()->add_class("cam-home-value");
        top->pack_start(m_chartValues[i], false, false);
        box->pack_start(*top, false, false);
        m_chartAreas[i].set_size_request(-1, kChartHeight);
        m_chartAreas[i].signal_draw().connect([this, i](const Cairo::RefPtr<Cairo::Context> &cr) {
            return drawChart(cr, m_chartAreas[i], cardKind(i));
        });
        box->pack_start(m_chartAreas[i], true, true);
        makeCard(m_chartCards[i], *box, kChartTips[i]);
        m_chartCards[i].signal_clicked().connect([this, i] { m_chartSignal.emit(cardKind(i)); });
        m_charts.pack_start(m_chartCards[i], true, true);
    }
    m_charts.set_homogeneous(true);
    m_page.pack_start(m_charts, false, false);

    // The nodes heard last and longest ago, taking the height there is.
    static const char *const kNodeHeads[2] = {"RECENTLY HEARD", "LONGEST SILENT"};
    for (int i = 0; i < 2; i++) {
        auto *box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
        box->pack_start(*heading(kNodeHeads[i]), false, false);
        m_nodeAreas[i].signal_draw().connect([this, i](const Cairo::RefPtr<Cairo::Context> &cr) {
            return drawNodes(cr, m_nodeAreas[i], m_nodeRows[i]);
        });
        box->pack_start(m_nodeAreas[i], true, true);
        makeCard(m_nodeButtons[i], *box, "Open Nodes");
        m_nodeButtons[i].signal_clicked().connect([this] { m_nodesSignal.emit(); });
        m_nodeCards.pack_start(m_nodeButtons[i], true, true);
    }
    m_nodeCards.set_homogeneous(true);
    m_page.pack_start(m_nodeCards, true, true);

    // The messages not read yet, each opening its conversation.
    m_messageCard.get_style_context()->add_class("cam-home-card");
    m_messageCard.pack_start(*heading("NEW MESSAGES"), false, false);
    m_messageList.set_selection_mode(Gtk::SELECTION_NONE);
    m_messageList.set_activate_on_single_click(true);
    m_messageList.signal_row_activated().connect([this](Gtk::ListBoxRow *row) {
        const int i = row ? row->get_index() : -1;
        if (i < 0 || i >= (int)m_shownRows.size()) return;
        const corehost::ConversationId conv = m_shownRows[i].conv;
        m_conversationSignal.emit(conv);
    });
    m_noMessages.set_text("No new messages");
    m_noMessages.set_xalign(0.0f);
    m_noMessages.get_style_context()->add_class("cam-dim");
    for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{&m_messageList, &m_noMessages}) {
        w->set_no_show_all(true);
        m_messageCard.pack_start(*w, false, false);
    }
    m_page.pack_start(m_messageCard, false, false);

    // The wordmark's flowers and the node cards' rows follow the font.
    m_title.signal_style_updated().connect(sigc::mem_fun(*this, &HomeView::measure));
    m_nodeAreas[0].signal_style_updated().connect(sigc::mem_fun(*this, &HomeView::measure));

    setCharts({});
    showStatus();
    showNodes();
    showMessages();
    showClock();
}

HomeView::~HomeView() {
    setLive(false);
}

void HomeView::on_map() {
    Gtk::ScrolledWindow::on_map();
    setLive(true);
}

void HomeView::on_unmap() {
    setLive(false);
    Gtk::ScrolledWindow::on_unmap();
}

// What it shows of this node and the charts' samples come only while it is
// mapped, as a chart window's do while it is open; the clock and the ages it
// keeps itself.
void HomeView::setLive(bool live) {
    if (live == m_live) return;
    m_live = live;
    if (live) {
        corehost::openHome();
        corehost::openCharts();
        m_timer = Glib::signal_timeout().connect(sigc::mem_fun(*this, &HomeView::tick), 1000);
        measure();
        tick();
    } else {
        corehost::closeHome();
        corehost::closeCharts();
        m_timer.disconnect();
    }
}

bool HomeView::tick() {
    showClock();
    showWeatherAge();
    showNodes();
    return true;
}

void HomeView::setSelf(const corehost::NodeName &self) {
    m_self = self;
    showStatus();
}

void HomeView::setStatus(const corehost::HomeStatus &s, gint64 receivedAt) {
    m_status = s;
    m_statusAt = receivedAt;
    m_haveStatus = true;
    showStatus();
    // The Clock Format setting may have changed.
    showClock();
    showMessages();
}

void HomeView::setCharts(const corehost::ChartsUpdate &u) {
    m_samples = u;
    for (int card = 0; card < 2; card++) {
        std::string markup;
        for (int i = 0; i < 2; i++) {
            const Series &s = kSeries[card][i];
            char swatch[48];
            snprintf(swatch, sizeof swatch, "<span foreground=\"#%06X\">\u25CF</span> ", (unsigned)s.color);
            if (i) markup += "   ";
            markup += swatch + std::string(s.name) + " " + reading(samples(u, card, i), s);
        }
        setMarkup(m_chartValues[card], markup);
        m_chartAreas[card].queue_draw();
    }
}

void HomeView::setNodes(const corehost::NodesChanged &l, gint64 receivedAt) {
    m_heard.clear();
    for (const corehost::NodeInfo &n : l.nodes)
        if (n.name.id != 0 && n.heardMs != 0) m_heard.push_back({ui::displayName(n.name), n.heardMs});
    m_nodesNowMs = l.nowMs;
    m_nodesAt = receivedAt;
    showNodes();
}

void HomeView::setChannels(const std::vector<corehost::ChannelInfo> &channels) {
    m_channels = channels;
    prune(false);
    showMessages();
}

void HomeView::setDirects(const std::vector<corehost::DirectInfo> &directs) {
    m_directs = directs;
    prune(true);
    showMessages();
}

// Kept until its conversation has been read: the core counts it unread after
// this, and the count's event prunes it (prune()).
void HomeView::addMessage(const corehost::TextReceived &t) {
    Message m;
    m.conv = {t.direct, t.direct ? t.from.id : (uint32_t)t.chanIdx};
    m.epoch = t.epoch;
    m.where = t.direct ? "DM" : "#" + t.channel;
    m.sender = ui::displayName(t.from);
    m.text = t.decoded.empty() ? t.text : t.decoded;
    m_messages.push_front(std::move(m));
    while (m_messages.size() > kMessagesKept) m_messages.pop_back();
    showMessages();
}

bool HomeView::unread(const corehost::ConversationId &conv) const {
    if (conv.direct) {
        for (const corehost::DirectInfo &d : m_directs)
            if (d.node.id == conv.id) return d.unread > 0;
        return false;
    }
    for (const corehost::ChannelInfo &c : m_channels)
        if ((uint32_t)c.index == conv.id) return c.unread > 0 && !c.muted;
    return false;
}

void HomeView::prune(bool direct) {
    m_messages.erase(std::remove_if(m_messages.begin(), m_messages.end(),
                                    [&](const Message &m) { return m.conv.direct == direct && !unread(m.conv); }),
                     m_messages.end());
}

std::string HomeView::clockText(time_t when) const {
    struct tm t;
    localtime_r(&when, &t);
    char text[16];
    if (m_haveStatus && m_status.clock12) {
        // Midnight is 12 AM, noon 12 PM (liveFormatClock()).
        const int hour = t.tm_hour % 12 ? t.tm_hour % 12 : 12;
        snprintf(text, sizeof text, "%d:%02d %s", hour, t.tm_min, t.tm_hour < 12 ? "AM" : "PM");
    } else {
        snprintf(text, sizeof text, "%02d:%02d", t.tm_hour, t.tm_min);
    }
    return text;
}

void HomeView::showClock() {
    const time_t now = time(nullptr);
    if (!ui::validTime((uint32_t)now)) {
        setText(m_date, "Date unavailable");
        setText(m_clock, "--:--");
        return;
    }
    struct tm t;
    localtime_r(&now, &t);
    char date[64];
    if (!strftime(date, sizeof date, "%A %-d %B %Y", &t)) date[0] = '\0';
    setText(m_date, ui::validUtf8(date));
    setText(m_clock, clockText(now));
}

void HomeView::showStatus() {
    setText(m_name, ui::validUtf8(m_self.longName.empty() ? "Unknown" : m_self.longName));
    // glanceNodeInfoText()'s: the number, the short name, the version, the role.
    std::string detail = ui::nodeIdText(m_self.id) + "\n" + (m_self.shortName.empty() ? "-" : m_self.shortName);
    if (m_haveStatus) detail += "\n" + m_status.version + "\n" + m_status.role;
    setText(m_nodeDetail, ui::validUtf8(detail));

    using Gps = corehost::HomeStatus::Gps;
    const bool gps = m_haveStatus && m_status.gps != Gps::Off;
    m_gps.set_visible(gps);
    if (gps) {
        const bool fix = m_status.gps == Gps::Fix;
        setGood(m_gps, fix);
        setText(m_sats, std::to_string(m_status.sats));
        const std::string sats = std::to_string(m_status.sats) + (m_status.sats == 1 ? " satellite" : " satellites");
        m_gps.set_tooltip_text(std::string(fix ? "GPS: a fix, " : "GPS: no fix yet, ") + sats);
    }
    m_network.set_visible(m_haveStatus);
    if (m_haveStatus) {
        static const std::vector<Glib::ustring> kOnline{"network-transmit-receive-symbolic", "network-wired-symbolic",
                                                        "network-wireless-symbolic"};
        static const std::vector<Glib::ustring> kOffline{
            "network-offline-symbolic", "network-wired-disconnected-symbolic", "network-wireless-offline-symbolic"};
        m_network.set(themedIcon(m_status.network ? kOnline : kOffline), Gtk::ICON_SIZE_MENU);
        setGood(m_network, m_status.network);
        m_network.set_tooltip_text(m_status.network ? "Network: connected" : "Network: not connected");
    }
    m_battery.set_visible(m_haveStatus && m_status.battery);
    if (m_haveStatus && m_status.battery) setText(m_battery, ui::validUtf8(m_status.batteryText));

    const bool weather = m_haveStatus && m_status.weather;
    m_wxCell.set_visible(weather);
    if (!weather) return;
    const corehost::Weather &w = *m_status.weather;
    const Glib::ustring icon = ui::weatherIcon(w.code, w.day);
    if (!icon.empty()) {
        m_wxIcon.set_from_icon_name(icon, Gtk::ICON_SIZE_LARGE_TOOLBAR);
        m_wxIcon.set_pixel_size(24);
    }
    m_wxIcon.set_visible(!icon.empty());
    setText(m_wxSky, ui::validUtf8(w.sky));
    setText(m_wxTemp, ui::validUtf8(ui::degrees(w.temp, w.tempUnit)));
    showWeatherAge();
}

// glanceWeatherText()'s lines after the first, which the hero shows beside
// them: how it feels, the wind, and where and how long ago.
void HomeView::showWeatherAge() {
    if (!m_haveStatus || !m_status.weather) return;
    const corehost::Weather &w = *m_status.weather;
    const gint64 ageMs =
        (gint64)(uint32_t)(m_status.nowMs - w.fetchedMs) + (g_get_monotonic_time() - m_statusAt) / 1000;
    const long minutes = (long)(std::max<gint64>(0, ageMs) / 60000);
    std::string text = "Feels " + ui::degrees(w.feels, w.tempUnit) + ", humidity " + std::to_string(w.humidity) + "%\n";
    if (w.wind == 0)
        text += "Wind calm";
    else
        text += std::string("Wind ") + ui::compass(w.windFrom) + " " + ui::number(w.wind) + " " + w.windUnit;
    if (w.gust > w.wind) text += ", gusts " + ui::number(w.gust);
    text += "\n";
    if (!w.place.empty()) text += w.place + ", ";
    text += minutes < 1 ? std::string("just now") : std::to_string(minutes) + " min ago";
    setText(m_wxDetail, ui::validUtf8(text));
}

// homeDashCollectNodes()'s: the nodes heard, the latest first in one card and
// the earliest in the other, each as long as a card could take.
void HomeView::showNodes() {
    const uint32_t now = m_nodesNowMs + (uint32_t)((g_get_monotonic_time() - m_nodesAt) / 1000);
    std::vector<std::pair<int32_t, const Heard *>> aged;
    for (const Heard &n : m_heard) aged.push_back({std::max<int32_t>(0, (int32_t)(now - n.heardMs)), &n});
    for (int card = 0; card < 2; card++) {
        const bool oldest = card == 1;
        std::stable_sort(aged.begin(), aged.end(), [oldest](const auto &a, const auto &b) {
            return oldest ? a.first > b.first : a.first < b.first;
        });
        std::vector<NodeRow> rows;
        for (size_t i = 0; i < aged.size() && i < (size_t)kNodeRowsMax; i++)
            rows.push_back({aged[i].second->name, ageText(aged[i].first)});
        if (rows == m_nodeRows[card]) continue;
        m_nodeRows[card] = std::move(rows);
        m_nodeAreas[card].queue_draw();
    }
}

void HomeView::showMessages() {
    // The newest first, of those whose conversations are still unread.
    std::vector<ShownRow> rows;
    std::vector<corehost::ConversationId> listed;
    for (const Message &m : m_messages) {
        if (!unread(m.conv)) continue;
        if (std::find(listed.begin(), listed.end(), m.conv) == listed.end()) listed.push_back(m.conv);
        if (rows.size() >= kMessagesShown) continue;
        const std::string when = ui::validTime(m.epoch) ? clockText((time_t)m.epoch) + " " : std::string();
        rows.push_back({"<span alpha=\"55%\">" + esc(ui::validUtf8(when + m.where)) + "</span> <b>" +
                            esc(ui::validUtf8(m.sender)) + "</b>: " + esc(ui::preview(ui::validUtf8(m.text), 200)),
                        m.conv});
    }
    // Then a conversation unread with none of its messages here, its own
    // pushed out by the kMessagesKept since: how many, where the LVGL's list
    // would say there are none.
    auto count = [&](const corehost::ConversationId &conv, const std::string &name, int n) {
        if (rows.size() >= kMessagesShown || std::find(listed.begin(), listed.end(), conv) != listed.end()) return;
        rows.push_back({"<b>" + esc(ui::validUtf8(name)) + "</b>: " + std::to_string(n) +
                            (n == 1 ? " new message" : " new messages"),
                        conv});
    };
    for (const corehost::ChannelInfo &c : m_channels)
        if (c.unread > 0 && !c.muted) count({false, (uint32_t)c.index}, "#" + c.name, c.unread);
    for (const corehost::DirectInfo &d : m_directs)
        if (d.unread > 0) count({true, d.node.id}, ui::displayName(d.node, d.label), d.unread);

    m_messageList.set_visible(!rows.empty());
    m_noMessages.set_visible(rows.empty());
    if (rows == m_shownRows) return;
    m_shownRows = std::move(rows);
    m_rowWidgets.clear();   // each leaving the list
    for (const ShownRow &r : m_shownRows) {
        auto *label = Gtk::manage(new Gtk::Label);
        label->set_markup(r.markup);
        label->set_xalign(0.0f);
        label->set_ellipsize(Pango::ELLIPSIZE_END);
        auto row = std::make_unique<Gtk::ListBoxRow>();
        row->add(*label);
        row->show_all();
        m_messageList.add(*row);
        m_rowWidgets.push_back(std::move(row));
    }
}

void HomeView::measure() {
    int w = 0, h = 0;
    m_title.get_layout()->get_pixel_size(w, h);
    // glanceAddCamellia()'s size: just over half the wordmark's line, half of
    // that from it.
    const int d = std::max(10, h * 55 / 100);
    for (Gtk::DrawingArea &flower : m_flowers) flower.set_size_request(d, d);
    m_wordmark.set_spacing(d / 2);
    m_nodeAreas[0].create_pango_layout("Hg")->get_pixel_size(w, h);
    for (Gtk::DrawingArea &area : m_nodeAreas) area.set_size_request(-1, kNodeRowsMin * (h + kRowGap));
}

bool HomeView::drawChart(const Cairo::RefPtr<Cairo::Context> &cr, Gtk::DrawingArea &area, Kind kind) {
    const int card = kind == Kind::Channel ? 0 : 1;
    const int w = area.get_allocated_width();
    const int h = area.get_allocated_height();
    if (w < 8 || h < 8) return true;
    setColor(cr, kPlot);
    cr->paint();
    // The grid: lines along at the top, the middle and the bottom, across at
    // thirds (lv_chart_set_div_line_count(chart, 3, 4)); those at the edges
    // are the border's.
    cr->set_line_width(1);
    setColor(cr, kGrid, kGridOpacity);
    cr->move_to(1, crisp(h / 2.0));
    cr->line_to(w - 1, crisp(h / 2.0));
    for (int i = 1; i < 3; i++) {
        cr->move_to(crisp(w * i / 3.0), 1);
        cr->line_to(crisp(w * i / 3.0), h - 1);
    }
    cr->stroke();
    setColor(cr, kGrid);
    cr->rectangle(0.5, 0.5, w - 1, h - 1);
    cr->stroke();

    // The samples as ChartWindow draws them: the newest at the right edge,
    // those off the scale at its end, broken where one is not a number.
    const double cx0 = 3, cx1 = w - 3, cy0 = 3, cy1 = h - 3;
    cr->save();
    cr->rectangle(1, 1, w - 2, h - 2);
    cr->clip();
    cr->set_line_width(2);
    cr->set_line_join(Cairo::LINE_JOIN_ROUND);
    cr->set_line_cap(Cairo::LINE_CAP_ROUND);
    for (int i = 0; i < 2; i++) {
        const Series &s = kSeries[card][i];
        const std::vector<float> &v = samples(m_samples, card, i);
        const int n = std::min((int)v.size(), corehost::kChartSamples);
        const int first = (int)v.size() - n;
        const auto finite = [&](int j) { return j >= 0 && j < n && isfinite(v[first + j]); };
        const auto x = [&](int j) {
            return cx0 + (cx1 - cx0) * (corehost::kChartSamples - n + j) / (corehost::kChartSamples - 1);
        };
        const auto y = [&](int j) {
            const float c = std::min(std::max(v[first + j], s.lo), s.hi);
            return cy1 - (cy1 - cy0) * (c - s.lo) / (s.hi - s.lo);
        };
        setColor(cr, s.color);
        for (int j = 0; j < n; j++) {
            if (!finite(j)) continue;
            if (finite(j - 1))
                cr->line_to(x(j), y(j));
            else
                cr->move_to(x(j), y(j));
        }
        cr->stroke();
        for (int j = 0; j < n; j++) {
            if (!finite(j) || finite(j - 1) || finite(j + 1)) continue;
            cr->arc(x(j), y(j), 2, 0, 2 * M_PI);
            cr->fill();
        }
    }
    cr->restore();
    return true;
}

bool HomeView::drawNodes(const Cairo::RefPtr<Cairo::Context> &cr, Gtk::DrawingArea &area,
                         const std::vector<NodeRow> &rows) {
    const int w = area.get_allocated_width();
    const int h = area.get_allocated_height();
    const Gdk::RGBA ink = area.get_style_context()->get_color(area.get_state_flags());
    const auto setInk = [&](double alpha) {
        cr->set_source_rgba(ink.get_red(), ink.get_green(), ink.get_blue(), ink.get_alpha() * alpha);
    };
    auto name = area.create_pango_layout("Hg");
    int tw = 0, th = 0;
    name->get_pixel_size(tw, th);
    const int rowH = th + kRowGap;
    name->set_single_paragraph_mode(true);
    name->set_ellipsize(Pango::ELLIPSIZE_END);
    if (rows.empty()) {
        // Said, as the LVGL card says it, rather than left blank.
        name->set_text("Nothing heard yet");
        name->set_width(std::max(1, w) * PANGO_SCALE);
        setInk(0.55);
        cr->move_to(0, 0);
        name->show_in_cairo_context(cr);
        return true;
    }
    auto age = area.create_pango_layout("");
    const int fit = std::min({(int)rows.size(), std::max(1, h / rowH), kNodeRowsMax});
    for (int i = 0; i < fit; i++) {
        const double y = i * rowH;
        int aw = 0, ah = 0;
        age->set_text(rows[i].second);
        age->get_pixel_size(aw, ah);
        setInk(0.55);
        cr->move_to(w - aw, y);
        age->show_in_cairo_context(cr);
        name->set_text(ui::validUtf8(rows[i].first));
        name->set_width(std::max(1, w - aw - 8) * PANGO_SCALE);
        setInk(1.0);
        cr->move_to(0, y);
        name->show_in_cairo_context(cr);
    }
    return true;
}

bool HomeView::drawCamellia(const Cairo::RefPtr<Cairo::Context> &cr, Gtk::DrawingArea &area) {
    const double w = area.get_allocated_width();
    const double h = area.get_allocated_height();
    // Five petals at 72° steps from straight up, round a gold middle.
    static const double kDir[5][2] = {{0, -1}, {0.951, -0.309}, {0.588, 0.809}, {-0.588, 0.809}, {-0.951, -0.309}};
    const double d = std::min(w, h);
    const double cx = w / 2, cy = h / 2;
    const double petal = d * 0.52;
    const double reach = d / 2 - petal / 2;
    setColor(cr, kPetal);
    for (const auto &v : kDir) {
        cr->arc(cx + v[0] * reach, cy + v[1] * reach, petal / 2, 0, 2 * M_PI);
        cr->fill();
    }
    setColor(cr, kHeart);
    cr->arc(cx, cy, d * 0.17, 0, 2 * M_PI);
    cr->fill();
    return true;
}
