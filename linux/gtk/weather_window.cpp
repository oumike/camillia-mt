// SPDX-License-Identifier: GPL-3.0-or-later
#include "weather_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <gtkmm/icontheme.h>

#include <stdio.h>

#include <algorithm>
#include <string>
#include <vector>

#include "ui_util.h"

namespace {

using State = corehost::WeatherUpdate::State;

constexpr int kDefaultWidth = 400;
constexpr int kDefaultMaxHeight = 480;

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

// "Fetched just now", "Fetched 5 minutes ago".
std::string fetchedText(gint64 fetchedMono) {
    const gint64 s = std::max<gint64>(0, (g_get_monotonic_time() - fetchedMono) / G_USEC_PER_SEC);
    if (s < 60) return "Fetched just now";
    if (s < 3600) return "Fetched " + plural((long)(s / 60), "minute", "minutes") + " ago";
    if (s < 86400) return "Fetched " + plural((long)(s / 3600), "hour", "hours") + " ago";
    return "Fetched " + plural((long)(s / 86400), "day", "days") + " ago";
}

// A whole number, with a true minus sign.
std::string number(int v) {
    return v < 0 ? "\u2212" + std::to_string(-(long long)v) : std::to_string(v);
}

// "21°C". The server says "C" or "F" (tools/weather-proxy), which the LVGL
// screen, with no degree sign in its fonts, shows as it is.
std::string degrees(int v, const std::string &unit) {
    return number(v) + (unit == "C" || unit == "F" ? "\u00b0" : "") + unit;
}

// The point of the compass the wind comes from: the LVGL screen's
// weatherCompass().
const char *compass(int deg) {
    static const char *const points[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return points[(std::max(deg, 0) + 22) / 45 % 8];
}

// The theme's icon for a WMO weather code, at night where the theme has one
// for it; empty when it has none.
Glib::ustring iconFor(int code, bool day) {
    const char *base = nullptr;
    if (code == 0) base = "weather-clear";
    else if (code == 1 || code == 2) base = "weather-few-clouds";
    else if (code == 3) base = "weather-overcast";
    else if (code == 45 || code == 48) base = "weather-fog";
    else if (code >= 51 && code <= 57) base = "weather-showers-scattered";   // drizzle
    else if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) base = "weather-showers";
    else if ((code >= 71 && code <= 77) || code == 85 || code == 86) base = "weather-snow";
    else if (code >= 95 && code <= 99) base = "weather-storm";
    if (!base) return {};
    std::vector<std::string> names;
    if (!day) {
        names.push_back(std::string(base) + "-night-symbolic");
        names.push_back(std::string(base) + "-night");
    }
    names.push_back(std::string(base) + "-symbolic");
    names.push_back(base);
    auto theme = Gtk::IconTheme::get_default();
    if (!theme) return {};
    for (const std::string &name : names)
        if (theme->has_icon(name)) return name;
    return {};
}

// Why there is no reading, or no new one, and what can be done about it.
struct Problem {
    const char *title = nullptr;
    std::string advice;
};

Problem problemFor(State state, int httpStatus) {
    switch (state) {
    case State::Fetching:
    case State::Fetched: break;
    case State::NoServer:
        return {"No weather server", "Set one under Mesh Services in Preferences. Weather is off while there is none."};
    case State::BadServer:
        return {"Weather server address not usable",
                "It must start with http://, with a host name or address after it. Camillia has no TLS client, so "
                "https:// cannot be used."};
    case State::NoNetwork: return {"No network", "This computer has no network connection."};
    case State::NoPosition:
        return {"No position yet",
                "The weather is fetched for where this node is, which takes a GPS fix or a fixed position under "
                "Location in Preferences."};
    case State::Unresolved:
        return {"Weather server not found",
                "Its name does not resolve: check the address, and DNS on the network. Camillia waits a while "
                "before asking again, unless the address changes."};
    case State::Unreachable:
        return {"Weather server unreachable",
                "Nothing answered at its address. Check the address, and that the server is running."};
    case State::ServerError:
        return {"Weather server error", "It answered HTTP " + std::to_string(httpStatus) + ". " +
                                            (httpStatus >= 500 ? "Its weather source may be down; try again later."
                                                               : "Check the address.")};
    case State::BadReply:
        return {"Not a weather server",
                "Something answered at its address, but not with a weather reading: a captive portal, or a server "
                "that is not a Camillia weather proxy."};
    }
    return {};
}

void wrapped(Gtk::Label &label) {
    label.set_xalign(0.0f);
    label.set_line_wrap(true);
    label.set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
}

}  // namespace

WeatherWindow::WeatherWindow(Gtk::Window &parent) {
    set_title("Weather");
    set_transient_for(parent);
    m_header.set_title("Weather");
    m_header.set_show_close_button(true);
    m_refresh.set_image_from_icon_name("view-refresh-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_refresh.set_tooltip_text("Refresh (F5)");
    m_refresh.signal_clicked().connect(sigc::mem_fun(*this, &WeatherWindow::refresh));
    m_header.pack_start(m_refresh);
    set_titlebar(m_header);

    m_icon.set_pixel_size(64);
    m_icon.set_valign(Gtk::ALIGN_CENTER);
    m_temp.get_style_context()->add_class("cam-weather-temp");
    m_temp.set_xalign(0.0f);
    m_temp.set_selectable(true);
    m_temp.set_can_focus(false);
    m_sky.get_style_context()->add_class("cam-weather-sky");
    wrapped(m_sky);
    m_heroText.set_valign(Gtk::ALIGN_CENTER);
    m_heroText.pack_start(m_temp, false, false);
    m_heroText.pack_start(m_sky, false, false);
    m_hero.pack_start(m_icon, false, false);
    m_hero.pack_start(m_heroText, true, true);

    // NodeView's fields, a key and its value a row.
    static const char *const keyTexts[kFactCount] = {"Feels like", "Humidity", "Wind", "Gusting"};
    m_facts.set_column_spacing(12);
    m_facts.set_row_spacing(4);
    for (int f = 0; f < kFactCount; f++) {
        m_keys[f].set_text(keyTexts[f]);
        m_keys[f].set_xalign(0.0f);
        m_keys[f].set_valign(Gtk::ALIGN_START);
        m_keys[f].get_style_context()->add_class("cam-field-key");
        m_values[f].set_xalign(0.0f);
        m_values[f].set_hexpand(true);
        m_values[f].set_line_wrap(true);
        m_values[f].set_selectable(true);
        m_values[f].set_can_focus(false);
        m_facts.attach(m_keys[f], 0, f, 1, 1);
        m_facts.attach(m_values[f], 1, f, 1, 1);
    }

    m_where.get_style_context()->add_class("cam-dim");
    wrapped(m_where);
    m_where.set_tooltip_text("The position the weather was fetched for, rounded to about a kilometre before it "
                             "was sent");
    m_issue.get_style_context()->add_class("cam-weather-issue");
    wrapped(m_issue);
    m_issueText.get_style_context()->add_class("cam-dim");
    wrapped(m_issueText);
    m_status.pack_start(m_where, false, false);
    m_status.pack_start(m_issue, false, false);
    m_status.pack_start(m_issueText, false, false);

    m_page.get_style_context()->add_class("cam-weather-page");
    m_page.pack_start(m_hero, false, false);
    m_page.pack_start(m_rule, false, false);
    m_page.pack_start(m_facts, false, false);
    m_page.pack_start(m_status, false, false);
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.add(m_page);

    m_emptyTitle.get_style_context()->add_class("cam-weather-empty-title");
    m_emptyTitle.set_line_wrap(true);
    m_emptyTitle.set_justify(Gtk::JUSTIFY_CENTER);
    m_emptyText.get_style_context()->add_class("cam-dim");
    m_emptyText.set_line_wrap(true);
    m_emptyText.set_justify(Gtk::JUSTIFY_CENTER);
    m_emptyText.set_max_width_chars(40);
    m_empty.get_style_context()->add_class("cam-weather-empty");
    m_empty.set_valign(Gtk::ALIGN_CENTER);
    m_empty.pack_start(m_spinner, false, false);
    m_empty.pack_start(m_emptyTitle, false, false);
    m_empty.pack_start(m_emptyText, false, false);

    m_stack.add(m_scroll);
    m_stack.add(m_empty);
    add(m_stack);

    // Closed, it is only hidden, to open again as it was left.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    // Opening it asks for the weather, which the core answers from the last
    // reading while that is recent enough. The age runs only while it can be
    // seen.
    signal_show().connect([this] {
        corehost::fetchWeather(false);
        tick();
        m_timer = Glib::signal_timeout().connect_seconds(sigc::mem_fun(*this, &WeatherWindow::tick), 1);
    });
    signal_hide().connect([this] { m_timer.disconnect(); });
    signal_key_press_event().connect(sigc::mem_fun(*this, &WeatherWindow::onKey), false);

    int width = kDefaultWidth, maxHeight = kDefaultMaxHeight;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        maxHeight = area.get_height() * 3 / 4;
    }
    // As tall as a reading, as SetupDialog is as tall as its page, up to most
    // of the screen, and scrolled past that.
    set_default_size(width, -1);
    m_scroll.set_propagate_natural_height(true);
    m_scroll.set_max_content_height(maxHeight);
    show_all_children();
    for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{&m_icon, &m_issue, &m_issueText, &m_spinner,
                                                               &m_emptyText})
        w->set_no_show_all(true);
    // Until the core answers: it is about to.
    setWeather(corehost::WeatherUpdate{}, g_get_monotonic_time());
}

WeatherWindow::~WeatherWindow() {
    m_timer.disconnect();
}

void WeatherWindow::setWeather(const corehost::WeatherUpdate &u, gint64 receivedAt) {
    m_fetching = u.state == State::Fetching;
    m_refresh.set_sensitive(!m_fetching);
    const Problem problem = problemFor(u.state, u.httpStatus);
    if (u.reading) {
        // The core's clock to this one, as NodeView maps it.
        m_fetchedMono = receivedAt - (gint64)(uint32_t)(u.nowMs - u.reading->fetchedMs) * 1000;
        showReading(*u.reading);
        // A reading kept when a refresh fails is still the last true one; under
        // it, with its age, why it was not refreshed.
        m_issue.set_visible(!m_fetching && problem.title != nullptr);
        if (problem.title) m_issue.set_text(problem.title);
        m_issueText.set_text(m_fetching ? "Refreshing\u2026" : problem.advice);
        m_issueText.set_visible(m_fetching || problem.title != nullptr);
        m_spinner.stop();
        m_stack.set_visible_child(m_scroll);
    } else {
        m_header.set_subtitle("");
        const bool waiting = m_fetching || problem.title == nullptr;
        m_spinner.set_visible(waiting);
        if (waiting) m_spinner.start();
        else m_spinner.stop();
        m_emptyTitle.set_text(waiting ? "Fetching the weather" : problem.title);
        m_emptyText.set_text(problem.advice);
        m_emptyText.set_visible(!waiting);
        m_stack.set_visible_child(m_empty);
    }
    tick();
    // A problem under a reading can need more height than the window opened
    // with, and GTK leaves a shown window's size alone: it grows to show it,
    // rather than leaving it to be scrolled to. The page is measured at the
    // window's width, as the scrolled window does not measure it so.
    if (get_mapped() && m_stack.get_visible_child() == &m_scroll) {
        int minHeight = 0, height = 0;
        m_page.get_preferred_height_for_width(m_stack.get_allocated_width(), minHeight, height);
        const int missing = std::min(height, m_scroll.get_max_content_height()) - m_stack.get_allocated_height();
        if (missing > 0) {
            int w = 0, h = 0;
            get_size(w, h);
            resize(w, h + missing);
        }
    }
}

void WeatherWindow::showReading(const corehost::Weather &w) {
    m_header.set_subtitle(ui::validUtf8(w.place));
    const Glib::ustring icon = iconFor(w.code, w.day);
    if (!icon.empty()) {
        m_icon.set_from_icon_name(icon, Gtk::ICON_SIZE_DIALOG);
        m_icon.set_pixel_size(64);
    }
    m_icon.set_visible(!icon.empty());
    m_temp.set_text(ui::validUtf8(degrees(w.temp, w.tempUnit)));
    m_sky.set_text(ui::validUtf8(w.sky));
    // "Feels like" here rather than beside the temperature, as the LVGL
    // screen has it: two temperatures in the headline make neither the answer.
    m_values[kFeels].set_text(ui::validUtf8(degrees(w.feels, w.tempUnit)));
    m_values[kHumidity].set_text(number(w.humidity) + "%");
    m_values[kWind].set_text(
        ui::validUtf8(w.wind == 0 ? "Calm" : number(w.wind) + " " + w.windUnit + " from " + compass(w.windFrom)));
    m_values[kGust].set_text(ui::validUtf8(number(w.gust) + " " + w.windUnit));
    m_lat = w.lat;
    m_lon = w.lon;
}

bool WeatherWindow::tick() {
    char where[48];
    snprintf(where, sizeof(where), "%.2f, %.2f \u00b7 ", m_lat, m_lon);
    const std::string text = where + fetchedText(m_fetchedMono);
    if (m_where.get_text() != text) m_where.set_text(text);
    return true;
}

void WeatherWindow::refresh() {
    if (!m_fetching) corehost::fetchWeather(true);
}

bool WeatherWindow::onKey(GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if ((e->keyval == GDK_KEY_Escape && mods == 0) ||
        (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W))) {
        hide();
        return true;
    }
    // F5 and Ctrl+R, and R as the LVGL screen has it.
    if ((e->keyval == GDK_KEY_F5 && mods == 0) ||
        ((e->keyval == GDK_KEY_r || e->keyval == GDK_KEY_R) &&
         (mods == 0 || mods == GDK_SHIFT_MASK || mods == GDK_CONTROL_MASK))) {
        refresh();
        return true;
    }
    return false;
}
