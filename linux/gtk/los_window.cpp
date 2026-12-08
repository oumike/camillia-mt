// SPDX-License-Identifier: GPL-3.0-or-later
#include "los_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <glib.h>
#include <pangomm/fontdescription.h>
#include <pangomm/layout.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>

#include <algorithm>
#include <string>
#include <vector>

#include "ui_util.h"

namespace {

using corehost::LosProfile;
using State = corehost::LosUpdate::State;
using Verdict = LosProfile::Verdict;

constexpr int kDefaultWidth = 480;
constexpr int kPlotHeight = 180;

// The LVGL plot's colours (src/ui/16_node_locate.inc).
constexpr uint32_t kCanvas = 0x0B0D0F;
constexpr uint32_t kTerrain = 0x6FBF73;
constexpr uint32_t kBlocked = 0xD7574E;   // and the tightest point
constexpr uint32_t kMarginal = 0xC8A030;
constexpr uint32_t kClear = 0x4DA8FF;
// Its scales, which it has none of.
constexpr uint32_t kGrid = 0x262C33;
constexpr uint32_t kTick = 0x9AA5B1;

// The plot's room, in pixels: around it, from a scale to its labels, and
// about the most between a scale's lines.
constexpr int kMargin = 10;
constexpr int kLabelGap = 6;
constexpr int kHeightSpacing = 40;
constexpr int kDistanceSpacing = 90;
// The lower edge of the Fresnel zone's share the terrain must keep out of
// (los.cpp's 0.6), drawn through this many points.
constexpr double kFresnelShare = 0.6;
constexpr int    kFresnelPoints = 64;

constexpr double kFeetPerMetre = 3.28084;
constexpr double kMetresPerMile = 1609.344;

std::string fmt(const char *format, ...) G_GNUC_PRINTF(1, 2);
std::string fmt(const char *format, ...) {
    char buf[64];
    va_list ap;
    va_start(ap, format);
    vsnprintf(buf, sizeof buf, format, ap);
    va_end(ap);
    return buf;
}

uint32_t verdictColor(Verdict v) {
    return v == Verdict::Blocked ? kBlocked : v == Verdict::Marginal ? kMarginal : kClear;
}

void setColor(const Cairo::RefPtr<Cairo::Context> &cr, uint32_t rgb, double alpha = 1.0) {
    cr->set_source_rgba(((rgb >> 16) & 0xFF) / 255.0, ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0, alpha);
}

// The middle of the pixel a coordinate falls in, where a line 1 pixel wide is
// sharp.
double crisp(double v) {
    return floor(v) + 0.5;
}

// About range / count, made 1, 2 or 5 times a power of ten: no smaller, so
// there are no more than count steps.
double niceStep(double range, int count) {
    if (!(range > 0) || count < 1) return 1;
    const double raw = range / count;
    const double magnitude = pow(10.0, floor(log10(raw)));
    const double r = raw / magnitude;
    return (r <= 1 ? 1 : r <= 2 ? 2 : r <= 5 ? 5 : 10) * magnitude;
}

// A scale's label, to the decimals its step needs, with a true minus sign.
std::string scaleLabel(double v, double step, const char *unit) {
    const int decimals = step >= 1 ? 0 : (int)ceil(-log10(step) - 1e-9);
    if (fabs(v) < step / 1000) v = 0;
    return (v < 0 ? "\u2212" : "") + fmt("%.*f %s", decimals, fabs(v), unit);
}

// "906.875 MHz", "915 MHz".
std::string mhzText(double mhz) {
    std::string s = fmt("%.3f", mhz);
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s + " MHz";
}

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

// Why there is no profile, and what can be done about it. Each names the thing
// that can be changed, as the LVGL screen's do.
struct Problem {
    std::string title;
    std::string advice;
};

Problem problemFor(State state, int code, const std::string &name) {
    switch (state) {
    case State::Fetching:
    case State::Done: break;
    case State::NoNode: return {"Node not found", name + " is no longer on the node list."};
    case State::NoPeerPosition:
        return {"No position from " + name,
                "It has not sent where it is. Request Position, in its menu, asks it to."};
    case State::NoPosition:
        return {"This node has no position yet",
                "The path starts where this node is, which takes a GPS fix or a fixed position under Location in "
                "Preferences."};
    case State::SamePlace:
        return {"No path to look at", "This node and " + name + " are at the same position."};
    case State::NoServer:
        return {"No elevation server",
                "Set one under Mesh Services in Preferences. Line of Sight is off while there is none."};
    case State::BadServer:
        return {"Elevation server address not usable",
                "It must start with http://, with a host name or address after it. Camillia has no TLS client, so "
                "https:// cannot be used."};
    case State::NoNetwork: return {"No network", "This computer has no network connection."};
    case State::Unreachable:
        return {"Elevation server unreachable",
                "Nothing answered at its address, or the connection broke. Check the address, and that the server "
                "is running."};
    case State::TimedOut:
        return {"Elevation server timed out",
                "It did not answer within 20 seconds. Its elevation source may be slow or down; try again later."};
    case State::ServerError:
        return {"Elevation server error",
                "It answered HTTP " + std::to_string(code) + ". " +
                    (code >= 500 ? "Its elevation source may be down, or over its quota; try again later."
                                 : "Check the address.")};
    case State::BadReply:
        return {"Not an elevation server",
                "Something answered at its address, but not with elevations: a captive portal, or a proxy pointed "
                "at the wrong service."};
    case State::TooSparse:
        return {"Too little elevation data",
                "The server had heights for less than a third of this path, too little to judge it by. Elevation "
                "data can have gaps over water, and far north and south."};
    case State::Failed:
        return {"Could not fetch the terrain",
                "Camillia could not start the fetch (" + std::to_string(code) + "). Try again."};
    }
    return {};
}

void wrapped(Gtk::Label &label) {
    label.set_xalign(0.0f);
    label.set_line_wrap(true);
    label.set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
}

}  // namespace

LosWindow::LosWindow(Gtk::Window &parent) {
    set_title("Line of Sight");
    set_transient_for(parent);
    m_header.set_title("Line of Sight");
    m_header.set_show_close_button(true);
    m_refresh.set_image_from_icon_name("view-refresh-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_refresh.set_tooltip_text("Refresh (F5)");
    m_refresh.signal_clicked().connect(sigc::mem_fun(*this, &LosWindow::fetch));
    m_header.pack_start(m_refresh);
    set_titlebar(m_header);

    m_verdict.get_style_context()->add_class("cam-los-verdict");
    wrapped(m_verdict);
    wrapped(m_detail);
    m_plot.set_size_request(240, kPlotHeight);
    m_plot.signal_draw().connect(sigc::mem_fun(*this, &LosWindow::onDraw));

    // NodeView's fields, a key and its value a row.
    static const char *const keyTexts[kFactCount] = {"Distance", "Bearing", "Antennas", "Frequency"};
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
    m_keys[kBearing].set_tooltip_text("From this node, clockwise from north");
    m_keys[kAntennas].set_tooltip_text("How high both antennas are taken to be, as the device takes them");
    m_keys[kFrequency].set_tooltip_text("The radio's, which the size of the Fresnel zone follows");

    m_refreshing.set_text("Refreshing\u2026");
    m_refreshing.get_style_context()->add_class("cam-dim");
    m_refreshing.set_xalign(0.0f);

    m_page.get_style_context()->add_class("cam-los-page");
    m_page.pack_start(m_verdict, false, false);
    m_page.pack_start(m_detail, false, false);
    m_page.pack_start(m_plot, false, false);
    m_page.pack_start(m_facts, false, false);
    m_page.pack_start(m_refreshing, false, false);
    m_scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    m_scroll.add(m_page);

    m_emptyTitle.get_style_context()->add_class("cam-los-empty-title");
    m_emptyTitle.set_line_wrap(true);
    m_emptyTitle.set_justify(Gtk::JUSTIFY_CENTER);
    m_emptyText.get_style_context()->add_class("cam-dim");
    m_emptyText.set_line_wrap(true);
    m_emptyText.set_justify(Gtk::JUSTIFY_CENTER);
    m_emptyText.set_max_width_chars(40);
    m_empty.get_style_context()->add_class("cam-los-empty");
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
    // Hidden, nothing more is wanted of the fetch, which runs on to its end.
    signal_hide().connect([this] {
        if (m_token) corehost::cancelLineOfSight(m_token);
        m_token = 0;
        m_fetching = false;
        m_spinner.stop();
    });
    signal_key_press_event().connect(sigc::mem_fun(*this, &LosWindow::onKey), false);

    int width = kDefaultWidth, maxHeight = 480;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        maxHeight = area.get_height() * 3 / 4;
    }
    // As tall as a profile, as Weather is as tall as a reading, up to most of
    // the screen, and scrolled past that.
    set_default_size(width, -1);
    m_scroll.set_propagate_natural_height(true);
    m_scroll.set_max_content_height(maxHeight);
    show_all_children();
    for (Gtk::Widget *w : std::initializer_list<Gtk::Widget *>{&m_refreshing, &m_spinner, &m_emptyText})
        w->set_no_show_all(true);
}

void LosWindow::open(uint32_t nodeId, const std::string &name) {
    if (nodeId != m_nodeId) m_profile.reset();
    m_nodeId = nodeId;
    m_name = name;
    m_header.set_subtitle(ui::validUtf8(name));
    fetch();
    present();
    // Hidden, it kept its size, which a profile under "Refreshing" can need
    // more than.
    growToFit();
}

// No cache, as on the device: each opening fetches, as each refresh does.
void LosWindow::fetch() {
    if (!m_nodeId) return;
    m_token = corehost::lineOfSight(m_nodeId);
    m_fetching = true;
    m_refresh.set_sensitive(false);
    // The profile shown stays, until what comes takes its place.
    if (m_profile) {
        m_refreshing.show();
        m_stack.set_visible_child(m_scroll);
        growToFit();
    } else {
        showEmpty("Analyzing the terrain", "", true);
    }
}

void LosWindow::setUpdate(const corehost::LosUpdate &u) {
    if (!m_token || u.token != m_token) return;
    m_fetching = u.state == State::Fetching;
    m_refresh.set_sensitive(!m_fetching);
    // As fetch() has shown it.
    if (m_fetching) return;
    m_refreshing.hide();
    if (u.state == State::Done && u.profile) {
        m_profile = u.profile;
        m_imperial = u.imperial;
        showProfile();
        return;
    }
    // Not the last one fetched, under why there is no new one: the path, or
    // the server, may be another now.
    m_profile.reset();
    const Problem problem = problemFor(u.state, u.code, m_name);
    showEmpty(problem.title, problem.advice, false);
}

void LosWindow::showProfile() {
    const LosProfile &p = *m_profile;
    const char *verdict = p.verdict == Verdict::Blocked    ? "No line of sight"
                          : p.verdict == Verdict::Marginal ? "Marginal line of sight"
                                                           : "Line of sight";
    m_verdict.set_markup(fmt("<span foreground=\"#%06X\">\u25CF</span> ", (unsigned)verdictColor(p.verdict)) +
                         verdict);
    switch (p.verdict) {
    case Verdict::Clear:
        m_detail.set_text("The line between the antennas clears the terrain by " + heightText(p.minClearM) +
                          " at the closest point.");
        break;
    case Verdict::Marginal:
        m_detail.set_text("The line between the antennas clears the terrain by " + heightText(p.minClearM) +
                          ", but the terrain cuts into the Fresnel zone around it, " + heightText(p.fresnelM) +
                          " in radius at the worst point.");
        break;
    case Verdict::Blocked:
        m_detail.set_text("The terrain rises " + heightText(-p.minClearM) +
                          " above the line between the antennas, " + distanceText(p.worstAlongM) + " from here.");
        break;
    }
    m_values[kDistance].set_text(distanceText(p.distanceM));
    m_values[kBearing].set_text(fmt("%ld\u00b0 %s", lround(p.bearingDeg) % 360, p.compass.c_str()));
    const std::string self = heightText(p.antennaSelfM), peer = heightText(p.antennaPeerM);
    m_values[kAntennas].set_text(self == peer ? self + " above the ground at each end"
                                              : self + " above the ground here, " + peer + " there");
    m_values[kFrequency].set_text(mhzText(p.freqMhz));
    m_plot.set_tooltip_text(ui::validUtf8("The terrain from here to " + m_name +
                                          ", the curve of the earth included, under the line between the antennas. "
                                          "Dashed: as close below it as the terrain can come for a clear path."));
    m_plot.queue_draw();
    m_spinner.stop();
    m_stack.set_visible_child(m_scroll);
    growToFit();
}

void LosWindow::showEmpty(const std::string &title, const std::string &text, bool waiting) {
    m_spinner.set_visible(waiting);
    if (waiting) m_spinner.start();
    else m_spinner.stop();
    m_emptyTitle.set_text(ui::validUtf8(title));
    m_emptyText.set_text(ui::validUtf8(text));
    m_emptyText.set_visible(!text.empty());
    m_stack.set_visible_child(m_empty);
}

// GTK leaves a shown window's size alone: it grows to show what came, rather
// than leaving it to be scrolled to, as Weather does. The page is measured at
// the window's width, as the scrolled window does not measure it so.
void LosWindow::growToFit() {
    if (!get_mapped()) return;
    int minHeight = 0, height = 0;
    m_page.get_preferred_height_for_width(m_stack.get_allocated_width(), minHeight, height);
    const int missing = std::min(height, m_scroll.get_max_content_height()) - m_stack.get_allocated_height();
    if (missing > 0) {
        int w = 0, h = 0;
        get_size(w, h);
        resize(w, h + missing);
    }
}

bool LosWindow::onDraw(const Cairo::RefPtr<Cairo::Context> &cr) {
    const int width = m_plot.get_allocated_width();
    const int height = m_plot.get_allocated_height();
    // The LVGL plot's box, its corners rounded as they are.
    const double r = 4;
    cr->begin_new_sub_path();
    cr->arc(width - r, r, r, -M_PI / 2, 0);
    cr->arc(width - r, height - r, r, 0, M_PI / 2);
    cr->arc(r, height - r, r, M_PI / 2, M_PI);
    cr->arc(r, r, r, M_PI, 3 * M_PI / 2);
    cr->close_path();
    setColor(cr, kCanvas);
    cr->fill();
    if (!m_profile || m_profile->terrainM.size() < 2 || !(m_profile->distanceM > 0)) return true;
    const LosProfile &p = *m_profile;
    const int    n = (int)p.terrainM.size();
    const double D = p.distanceM;
    const double lambda = p.freqMhz > 1 ? 300.0 / p.freqMhz : 0;
    // At f of the way: the line between the antennas, and the edge below it.
    const auto sight = [&](double f) { return p.selfM + f * (p.peerM - p.selfM); };
    const auto edge = [&](double f) {
        const double d1 = f * D, d2 = (1 - f) * D;
        return sight(f) - kFresnelShare * sqrt(std::max(0.0, lambda * d1 * d2 / D));
    };

    // Heights in the units shown, the scale spanning all that is drawn, as the
    // LVGL plot's spans the terrain and both antennas.
    const double heightScale = m_imperial ? kFeetPerMetre : 1.0;
    const char  *heightUnit = m_imperial ? "ft" : "m";
    double lo = std::min(p.selfM, p.peerM), hi = std::max(p.selfM, p.peerM);
    for (float t : p.terrainM) {
        lo = std::min(lo, (double)t);
        hi = std::max(hi, (double)t);
    }
    for (int k = 1; k < kFresnelPoints; k++) lo = std::min(lo, edge((double)k / kFresnelPoints));
    lo *= heightScale;
    hi *= heightScale;
    // Distances in miles or kilometres, or for a path shorter than one, feet
    // or metres.
    const bool        longPath = D >= (m_imperial ? kMetresPerMile : 1000.0);
    const double      distanceScale = m_imperial ? (longPath ? 1 / kMetresPerMile : kFeetPerMetre)
                                                 : (longPath ? 0.001 : 1.0);
    const char       *distanceUnit = m_imperial ? (longPath ? "mi" : "ft") : (longPath ? "km" : "m");
    const double      span = D * distanceScale;

    // The scales' labels a size down, as on the charts.
    Pango::FontDescription font = m_plot.get_pango_context()->get_font_description();
    if (font.get_size_is_absolute())
        font.set_absolute_size(font.get_size() * 0.85);
    else
        font.set_size(font.get_size() * 85 / 100);
    auto layout = m_plot.create_pango_layout("0");
    layout->set_font_description(font);
    int labelW = 0, labelH = 0;
    layout->get_pixel_size(labelW, labelH);

    // The heights' lines, on whole steps from below the lowest to above the
    // highest, and the room their labels take at the left.
    const double y0 = kMargin + labelH / 2.0, y1 = height - kMargin - labelH - kLabelGap;
    const double heightStep = niceStep(hi - lo, std::max(1, (int)((y1 - y0) / kHeightSpacing)));
    lo = floor(lo / heightStep) * heightStep;
    hi = std::max(ceil(hi / heightStep) * heightStep, lo + heightStep);
    const int heightLines = (int)lround((hi - lo) / heightStep);
    labelW = 0;
    for (int i = 0; i <= heightLines; i++) {
        int w = 0, h = 0;
        layout->set_text(scaleLabel(lo + i * heightStep, heightStep, heightUnit));
        layout->get_pixel_size(w, h);
        labelW = std::max(labelW, w);
    }
    const double x0 = kMargin + labelW + kLabelGap, x1 = width - kMargin;
    if (x1 - x0 < 40 || y1 - y0 < 30) return true;
    const auto X = [&](double f) { return x0 + f * (x1 - x0); };
    const auto Y = [&](double metres) { return y1 - (metres * heightScale - lo) / (hi - lo) * (y1 - y0); };

    cr->set_line_width(1);
    for (int i = 0; i <= heightLines; i++) {
        const double y = crisp(y1 - (y1 - y0) * i / heightLines);
        setColor(cr, kGrid);
        cr->move_to(x0, y);
        cr->line_to(x1, y);
        cr->stroke();
        int w = 0, h = 0;
        layout->set_text(scaleLabel(lo + i * heightStep, heightStep, heightUnit));
        layout->get_pixel_size(w, h);
        setColor(cr, kTick);
        cr->move_to(x0 - kLabelGap - w, floor(y - h / 2.0));
        layout->show_in_cairo_context(cr);
    }
    // The distances' lines, from here, labelled under the plot: the first from
    // its line, the last up to it, inside the box.
    const double distanceStep = niceStep(span, std::max(1, (int)((x1 - x0) / kDistanceSpacing)));
    for (int i = 0; i * distanceStep <= span * (1 + 1e-9); i++) {
        const double x = crisp(X(i * distanceStep / span));
        setColor(cr, kGrid);
        cr->move_to(x, y0);
        cr->line_to(x, y1);
        cr->stroke();
        int w = 0, h = 0;
        layout->set_text(scaleLabel(i * distanceStep, distanceStep, distanceUnit));
        layout->get_pixel_size(w, h);
        setColor(cr, kTick);
        cr->move_to(floor(std::min(std::max(x - w / 2.0, x0), x1 - w)), y1 + kLabelGap);
        layout->show_in_cairo_context(cr);
    }

    // The terrain, filled down to the bottom of the plot.
    cr->set_line_join(Cairo::LINE_JOIN_ROUND);
    cr->set_line_cap(Cairo::LINE_CAP_ROUND);
    const auto terrainPath = [&] {
        for (int i = 0; i < n; i++) {
            const double x = X((double)i / (n - 1)), y = Y(p.terrainM[i]);
            if (i) cr->line_to(x, y);
            else cr->move_to(x, y);
        }
    };
    terrainPath();
    cr->line_to(X(1), y1);
    cr->line_to(X(0), y1);
    cr->close_path();
    setColor(cr, kTerrain, 0.25);
    cr->fill();
    terrainPath();
    cr->set_line_width(2);
    setColor(cr, kTerrain);
    cr->stroke();

    // The Fresnel zone's edge, dashed, and the line between the antennas over
    // it, in the verdict's colour.
    const uint32_t color = verdictColor(p.verdict);
    for (int k = 0; k <= kFresnelPoints; k++) {
        const double f = (double)k / kFresnelPoints;
        if (k) cr->line_to(X(f), Y(edge(f)));
        else cr->move_to(X(f), Y(edge(f)));
    }
    cr->set_line_width(1);
    cr->set_dash(std::vector<double>{4.0, 4.0}, 0);
    setColor(cr, color, 0.8);
    cr->stroke();
    cr->unset_dash();
    cr->move_to(X(0), Y(p.selfM));
    cr->line_to(X(1), Y(p.peerM));
    cr->set_line_width(2);
    setColor(cr, color);
    cr->stroke();

    // The tightest point, which is the whole answer to "where", as the LVGL
    // plot marks it.
    if (p.verdict != Verdict::Clear && p.worstIndex >= 0 && p.worstIndex < n) {
        cr->arc(X((double)p.worstIndex / (n - 1)), Y(p.terrainM[p.worstIndex]), 3.5, 0, 2 * M_PI);
        setColor(cr, kBlocked);
        cr->fill();
    }
    return true;
}

bool LosWindow::onKey(GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if ((e->keyval == GDK_KEY_Escape && mods == 0) ||
        (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W))) {
        hide();
        return true;
    }
    // F5 and Ctrl+R, and R, as Weather has them.
    if ((e->keyval == GDK_KEY_F5 && mods == 0) ||
        ((e->keyval == GDK_KEY_r || e->keyval == GDK_KEY_R) &&
         (mods == 0 || mods == GDK_SHIFT_MASK || mods == GDK_CONTROL_MASK))) {
        if (!m_fetching) fetch();
        return true;
    }
    return false;
}

// NodeView's.
std::string LosWindow::distanceText(double metres) const {
    if (m_imperial) {
        const double feet = metres * kFeetPerMetre;
        if (feet < 1000) return fmt("%.0f ft", feet);
        const double miles = metres / kMetresPerMile;
        return miles < 10 ? fmt("%.1f mi", miles) : fmt("%.0f mi", miles);
    }
    if (metres < 1000) return fmt("%.0f m", metres);
    return metres < 10000 ? fmt("%.1f km", metres / 1000.0) : fmt("%.0f km", metres / 1000.0);
}

// "35 m"; under half of one, "less than 1 m".
std::string LosWindow::heightText(double metres) const {
    const double v = m_imperial ? metres * kFeetPerMetre : metres;
    const char  *unit = m_imperial ? "ft" : "m";
    if (fabs(v) < 0.5) return std::string("less than 1 ") + unit;
    return fmt("%.0f %s", v, unit);
}
