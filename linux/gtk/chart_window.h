// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's charts, the LVGL Tools screen's SNR/RSSI and ChUtil
// (src/ui/19_charts_home.inc), from the core's corehost::ChartsUpdate: two
// measures, the last 60 samples of each, the newest on the right, against the
// LVGL screens' scales and in their colours, on their dark canvas whatever the
// theme. Under the chart, each measure's newest sample, and the average and
// the highest of those charted, and for SNR and RSSI the lowest.
#include <cairomm/context.h>
#include <gtkmm/box.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/grid.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/label.h>
#include <gtkmm/window.h>

#include <vector>

#include "core_host.h"

class ChartWindow : public Gtk::Window {
public:
    enum class Kind {
        Signal,    // SNR/RSSI: SNR and RSSI
        Channel,   // ChUtil: channel use and air time
    };

    ChartWindow(Gtk::Window &parent, Kind kind);

    // From the core, while it is open.
    void setUpdate(const corehost::ChartsUpdate &u);

private:
    static constexpr int kMeasures = 2;
    // A measure's row under the chart.
    struct Row {
        Gtk::Label swatch, name, now, average, lowest, highest;
    };

    void showSamples();
    bool onDraw(const Cairo::RefPtr<Cairo::Context> &cr);
    bool onKey(GdkEventKey *e);

    Kind             m_kind;
    Gtk::HeaderBar   m_header;
    Gtk::Box         m_box{Gtk::ORIENTATION_VERTICAL};
    Gtk::DrawingArea m_chart;
    Gtk::Grid        m_stats;
    Gtk::Label       m_nowHead, m_averageHead, m_lowestHead, m_highestHead;
    Row              m_rows[kMeasures];
    std::vector<float> m_samples[kMeasures];   // oldest first
};
