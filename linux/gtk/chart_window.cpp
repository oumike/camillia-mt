// SPDX-License-Identifier: GPL-3.0-or-later
#include "chart_window.h"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <pangomm/fontdescription.h>
#include <pangomm/layout.h>

#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <string>

namespace {

constexpr int kDefaultWidth = 600;
constexpr int kDefaultHeight = 440;

// The LVGL screens' colours (src/ui/19_charts_home.inc).
constexpr uint32_t kCanvas = 0x0E285B;   // the screen
constexpr uint32_t kPlot = 0x0F2A5C;     // the chart
constexpr uint32_t kGrid = 0x335D9D;     // its border and grid, and the minor ticks
constexpr uint32_t kTick = 0xA7C7FF;     // the major ticks and their labels
constexpr double   kGridOpacity = 0.4;

// The chart's room, in pixels: around it, between the plot's border and the
// samples, and from a scale's ticks to their labels.
constexpr int kMargin = 12;
constexpr int kPad = 6;
constexpr int kMajorTick = 4;
constexpr int kMinorTick = 2;
constexpr int kLabelGap = 3;

// A scale's range and its five labels, bottom to top.
struct Scale {
    float       lo, hi;
    const char *labels[5];
};

constexpr Scale kSnrScale{-25, 15, {"-25", "-15", "-5", "5", "15"}};
constexpr Scale kRssiScale{-130, -30, {"-130", "-105", "-80", "-55", "-30"}};
constexpr Scale kPercentScale{0, 100, {"0%", "25%", "50%", "75%", "100%"}};

struct Measure {
    const char *name;
    const char *tooltip;
    uint32_t    color;      // its line's, the LVGL series'
    int         decimals;   // a value's, as the LVGL stats write it
    const char *unit;       // after the number
    bool        lowest;     // the LVGL stats give its lowest
    bool        right;      // charted against the scale on the right
    Scale       scale;
};

constexpr Measure kSignal[2] = {
    {"SNR", "How far above the noise each packet came in", 0x68D391, 1, " dB", true, false, kSnrScale},
    {"RSSI", "How strong each packet came in", 0xF687B3, 0, " dBm", true, true, kRssiScale},
};
constexpr Measure kChannel[2] = {
    {"Channel use", "How busy the node reporting it found the channel", 0x4FD1C5, 1, "%", false, false,
     kPercentScale},
    {"Air time", "How much of the last hour the node reporting it spent transmitting", 0xF6AD55, 1, "%", false,
     false, kPercentScale},
};

const Measure *measures(ChartWindow::Kind kind) {
    return kind == ChartWindow::Kind::Signal ? kSignal : kChannel;
}

void setColor(const Cairo::RefPtr<Cairo::Context> &cr, uint32_t rgb, double alpha = 1.0) {
    cr->set_source_rgba(((rgb >> 16) & 0xFF) / 255.0, ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0, alpha);
}

// The middle of the pixel a coordinate falls in, where a line 1 pixel wide is
// sharp.
double crisp(double v) {
    return floor(v) + 0.5;
}

std::string formatValue(const Measure &m, float v) {
    // Not "-0.0".
    if (fabsf(v) < (m.decimals ? 0.05f : 0.5f)) v = 0;
    char text[32];
    snprintf(text, sizeof text, "%.*f%s", m.decimals, (double)v, m.unit);
    return text;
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

}  // namespace

ChartWindow::ChartWindow(Gtk::Window &parent, Kind kind) : m_kind(kind) {
    const char *title = kind == Kind::Signal ? "SNR / RSSI" : "Channel Use";
    set_title(title);
    set_transient_for(parent);
    m_header.set_title(title);
    m_header.set_show_close_button(true);
    set_titlebar(m_header);

    m_chart.set_size_request(240, 140);
    m_chart.signal_draw().connect(sigc::mem_fun(*this, &ChartWindow::onDraw));

    // A row a measure: its colour on the chart, its name and its numbers.
    const Measure *ms = measures(kind);
    const bool lowest = ms[0].lowest;
    m_nowHead.set_text("Now");
    m_nowHead.set_tooltip_text("The newest sample");
    m_averageHead.set_text("Average");
    m_lowestHead.set_text("Lowest");
    m_highestHead.set_text("Highest");
    for (Gtk::Label *head : {&m_averageHead, &m_lowestHead, &m_highestHead})
        head->set_tooltip_text("Of the samples charted");
    int column = 2;
    for (Gtk::Label *head : {&m_nowHead, &m_averageHead, &m_lowestHead, &m_highestHead}) {
        if (head == &m_lowestHead && !lowest) continue;
        head->get_style_context()->add_class("cam-chart-head");
        head->set_xalign(1.0f);
        m_stats.attach(*head, column++, 0);
    }
    for (int i = 0; i < kMeasures; i++) {
        Row &row = m_rows[i];
        char swatch[64];
        snprintf(swatch, sizeof swatch, "<span foreground=\"#%06X\">\u25CF</span>", (unsigned)ms[i].color);
        row.swatch.set_markup(swatch);
        row.name.set_text(ms[i].name);
        row.name.set_tooltip_text(ms[i].tooltip);
        row.name.set_xalign(0.0f);
        row.name.set_hexpand(true);
        m_stats.attach(row.swatch, 0, i + 1);
        m_stats.attach(row.name, 1, i + 1);
        column = 2;
        for (Gtk::Label *cell : {&row.now, &row.average, &row.lowest, &row.highest}) {
            if (cell == &row.lowest && !lowest) continue;
            cell->set_xalign(1.0f);
            m_stats.attach(*cell, column++, i + 1);
        }
    }
    m_stats.set_column_spacing(24);
    m_stats.set_row_spacing(4);
    m_stats.set_margin_start(kMargin + 4);
    m_stats.set_margin_end(kMargin + 4);
    m_stats.set_margin_bottom(kMargin + 2);

    m_box.get_style_context()->add_class("cam-chart");
    m_box.pack_start(m_chart, true, true);
    m_box.pack_start(m_stats, false, false);
    add(m_box);

    // Closed, it is only hidden.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    // The core sends the charts only while one is open, all of them as it opens.
    signal_show().connect([] { corehost::openCharts(); });
    signal_hide().connect([] { corehost::closeCharts(); });
    signal_key_press_event().connect(sigc::mem_fun(*this, &ChartWindow::onKey), false);

    showSamples();
    int width = kDefaultWidth, height = kDefaultHeight;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        height = std::min(height, area.get_height() * 9 / 10);
    }
    set_default_size(width, height);
    show_all_children();
}

void ChartWindow::setUpdate(const corehost::ChartsUpdate &u) {
    const std::vector<float> &a = m_kind == Kind::Signal ? u.snr : u.chUtil;
    const std::vector<float> &b = m_kind == Kind::Signal ? u.rssi : u.airUtil;
    if (a == m_samples[0] && b == m_samples[1]) return;
    m_samples[0] = a;
    m_samples[1] = b;
    showSamples();
}

void ChartWindow::showSamples() {
    // One sample of each measure comes from each packet, or each report.
    const int n = (int)m_samples[0].size();
    const bool signal = m_kind == Kind::Signal;
    std::string subtitle;
    if (n == 0) {
        subtitle = signal ? "No packets heard yet" : "No device telemetry heard yet";
    } else if (n >= corehost::kChartSamples) {
        subtitle = std::string("The last ") + std::to_string(corehost::kChartSamples) +
                   (signal ? " packets heard" : " telemetry reports heard");
    } else {
        subtitle = std::to_string(n) + (signal ? " packet" : " telemetry report") + (n == 1 ? "" : "s") +
                   " heard since Camillia started";
    }
    m_header.set_subtitle(subtitle);

    const Measure *ms = measures(m_kind);
    for (int i = 0; i < kMeasures; i++) {
        Row &row = m_rows[i];
        // What came off the air may not be a number: charted as a gap, and
        // left out here.
        const std::vector<float> &v = m_samples[i];
        float sum = 0, lo = 0, hi = 0;
        int count = 0;
        for (float s : v) {
            if (!isfinite(s)) continue;
            lo = count ? std::min(lo, s) : s;
            hi = count ? std::max(hi, s) : s;
            sum += s;
            count++;
        }
        const bool haveNow = !v.empty() && isfinite(v.back());
        row.now.set_text(haveNow ? formatValue(ms[i], v.back()) : "--");
        row.average.set_text(count ? formatValue(ms[i], sum / count) : "--");
        row.lowest.set_text(count ? formatValue(ms[i], lo) : "--");
        row.highest.set_text(count ? formatValue(ms[i], hi) : "--");
    }
    m_chart.queue_draw();
}

bool ChartWindow::onDraw(const Cairo::RefPtr<Cairo::Context> &cr) {
    const Measure *ms = measures(m_kind);
    const int width = m_chart.get_allocated_width();
    const int height = m_chart.get_allocated_height();
    setColor(cr, kCanvas);
    cr->paint();

    // The scales' labels a size down, as on the LVGL screens.
    Pango::FontDescription font = m_chart.get_pango_context()->get_font_description();
    if (font.get_size_is_absolute())
        font.set_absolute_size(font.get_size() * 0.85);
    else
        font.set_size(font.get_size() * 85 / 100);
    auto layout = m_chart.create_pango_layout("");
    layout->set_font_description(font);
    // The room each side's labels take: the left's, and the right's.
    int labelW[2] = {0, 0}, labelH = 0;
    for (int i = 0; i < kMeasures; i++) {
        for (const char *label : ms[i].scale.labels) {
            int w = 0, h = 0;
            layout->set_text(label);
            layout->get_pixel_size(w, h);
            labelW[ms[i].right] = std::max(labelW[ms[i].right], w);
            labelH = std::max(labelH, h);
        }
    }
    const int scaleW = kMajorTick + kLabelGap;
    // The plot's box, its border included, and within it where the samples go.
    const int bx0 = kMargin + (labelW[0] ? labelW[0] + scaleW : 0);
    const int bx1 = width - kMargin - (labelW[1] ? labelW[1] + scaleW : 0);
    const int by0 = std::max(kMargin, labelH / 2 - kPad);
    const int by1 = height - by0;
    const double cx0 = bx0 + 1 + kPad, cx1 = bx1 - 1 - kPad;
    const double cy0 = by0 + 1 + kPad, cy1 = by1 - 1 - kPad;
    if (cx1 - cx0 < 20 || cy1 - cy0 < 20) return true;

    // The box, and the grid across it: five lines along, at the scales' labels,
    // and six across.
    setColor(cr, kPlot);
    cr->rectangle(bx0, by0, bx1 - bx0, by1 - by0);
    cr->fill();
    cr->set_line_width(1);
    setColor(cr, kGrid, kGridOpacity);
    for (int i = 0; i < 5; i++) {
        const double y = crisp(cy0 + (cy1 - cy0) * i / 4);
        cr->move_to(bx0 + 1, y);
        cr->line_to(bx1 - 1, y);
    }
    for (int i = 0; i < 6; i++) {
        const double x = crisp(cx0 + (cx1 - cx0) * i / 5);
        cr->move_to(x, by0 + 1);
        cr->line_to(x, by1 - 1);
    }
    cr->stroke();
    setColor(cr, kGrid);
    cr->rectangle(bx0 + 0.5, by0 + 0.5, bx1 - bx0 - 1, by1 - by0 - 1);
    cr->stroke();

    // The scales: nine ticks, every other one labelled, for the first measure
    // charted against each side.
    for (int side = 0; side < 2; side++) {
        const Measure *m = nullptr;
        for (int i = 0; i < kMeasures && !m; i++)
            if ((int)ms[i].right == side) m = &ms[i];
        if (!m) continue;
        for (int j = 0; j <= 8; j++) {
            const double y = crisp(cy1 - (cy1 - cy0) * j / 8);
            const bool major = j % 2 == 0;
            const int length = major ? kMajorTick : kMinorTick;
            setColor(cr, major ? kTick : kGrid);
            cr->move_to(side ? bx1 : bx0 - length, y);
            cr->line_to(side ? bx1 + length : bx0, y);
            cr->stroke();
            if (!major) continue;
            int w = 0, h = 0;
            layout->set_text(m->scale.labels[j / 2]);
            layout->get_pixel_size(w, h);
            cr->move_to(side ? bx1 + scaleW : bx0 - scaleW - w, floor(y - h / 2.0));
            layout->show_in_cairo_context(cr);
        }
    }

    // The samples, the newest at the right edge, those off the scale at its
    // end, a line a measure, broken where one is not a number.
    cr->save();
    cr->rectangle(bx0 + 1, by0 + 1, bx1 - bx0 - 2, by1 - by0 - 2);
    cr->clip();
    cr->set_line_width(2);
    cr->set_line_join(Cairo::LINE_JOIN_ROUND);
    cr->set_line_cap(Cairo::LINE_CAP_ROUND);
    bool any = false;
    for (int i = 0; i < kMeasures; i++) {
        const std::vector<float> &v = m_samples[i];
        const Scale &scale = ms[i].scale;
        const int n = std::min((int)v.size(), corehost::kChartSamples);
        const int first = (int)v.size() - n;
        const auto finite = [&](int j) { return j >= 0 && j < n && isfinite(v[first + j]); };
        const auto x = [&](int j) {
            return cx0 + (cx1 - cx0) * (corehost::kChartSamples - n + j) / (corehost::kChartSamples - 1);
        };
        const auto y = [&](int j) {
            const float s = std::min(std::max(v[first + j], scale.lo), scale.hi);
            return cy1 - (cy1 - cy0) * (s - scale.lo) / (scale.hi - scale.lo);
        };
        setColor(cr, ms[i].color);
        for (int j = 0; j < n; j++) {
            if (!finite(j)) continue;
            any = true;
            if (finite(j - 1))
                cr->line_to(x(j), y(j));
            else
                cr->move_to(x(j), y(j));
        }
        cr->stroke();
        // A sample with none beside it, which no line reaches: a dot, so the
        // first one shows.
        for (int j = 0; j < n; j++) {
            if (!finite(j) || finite(j - 1) || finite(j + 1)) continue;
            cr->arc(x(j), y(j), 2, 0, 2 * M_PI);
            cr->fill();
        }
    }
    cr->restore();

    if (!any) {
        auto note = m_chart.create_pango_layout(
            m_kind == Kind::Signal
                ? "Each packet heard adds a point to each line, the newest on the right."
                : "Each device telemetry report heard adds a point to each line, the newest on the right.");
        note->set_width(std::max(40, bx1 - bx0 - 4 * kMargin) * PANGO_SCALE);
        note->set_wrap(Pango::WRAP_WORD);
        note->set_alignment(Pango::ALIGN_CENTER);
        int w = 0, h = 0;
        note->get_pixel_size(w, h);
        setColor(cr, kTick);
        cr->move_to(bx0 + 2 * kMargin, floor((by0 + by1 - h) / 2.0));
        note->show_in_cairo_context(cr);
    }
    return true;
}

bool ChartWindow::onKey(GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if ((e->keyval == GDK_KEY_Escape && mods == 0) ||
        (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W))) {
        hide();
        return true;
    }
    return false;
}
