// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_window.h"

#include <cairo.h>
#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <glibmm/main.h>
#include <pangomm/fontdescription.h>
#include <pangomm/layout.h>

#include <math.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "ui_util.h"

namespace {

using corehost::MapTile;
using corehost::MapTileKey;
using Outcome = MapTile::Outcome;

// src/map_tiles.h's and src/ui/16_node_locate.inc's.
constexpr int kTilePx = 256;
constexpr int kZoomMin = 2;
constexpr int kZoomMax = 19;
constexpr int kZoomDefault = 13;   // Locate's: roads
// The node map's location button: this node with the mesh around it.
constexpr int kSelfZoom = 10;
// nodeMapFitAll()'s: close enough for streets, without a lone node at building
// level, and the room kept round the nodes.
constexpr int kFitZoomMax = 15;
constexpr int kFitMargin = 28;
// A node's heat: a blob this many pixels in radius at every zoom, so nodes
// merge as the map zooms out, and its peak, which leaves a lone node mid-ramp,
// two overlapping yellow-orange and three or more red.
constexpr int kHeatR = 18;
constexpr int kHeatPeak = 110;
// The pin: a round head over a short stem, tip down, red outlined in white,
// which keeps it readable over a dark road.
constexpr double   kPinW = 15;
constexpr double   kPinH = 24;
constexpr uint32_t kPinRed = 0xE04A4A;
constexpr uint32_t kWhite = 0xFFFFFF;
constexpr uint32_t kDotRing = 0x101829;   // near-black navy
// Under the tiles, while they come (nodeLocateCanvasBgColor()), and the chips
// over them.
constexpr uint32_t kGroundLight = 0xDCE6F6, kGroundDark = 0x0A1E45;
constexpr uint32_t kChipLight = 0xEAF1FB, kChipDark = 0x0E285B;
constexpr uint32_t kChipTextLight = 0x13243D, kChipTextDark = 0xE8F1FF;
constexpr double   kChipAlpha = 0.7;

// After a pan, how long the view must be still before its tiles are asked for.
constexpr unsigned kSettleMs = 150;
// A tile the server did not give, asked for again after this.
constexpr gint64 kRetryUs = 30 * G_USEC_PER_SEC;
constexpr int kDefaultWidth = 800, kDefaultHeight = 600;
constexpr double kPi = 3.14159265358979323846;

double worldSize(int zoom) {
    return ldexp((double)kTilePx, zoom);
}

// nodeLocateLatLonToWorld(): Web Mercator, in pixels of the world at a zoom.
void latLonToWorld(double lat, double lon, int zoom, double &x, double &y) {
    lat = std::max(-85.05112878, std::min(85.05112878, lat));
    lon = fmod(lon + 180.0, 360.0);
    if (lon < 0.0) lon += 360.0;
    lon -= 180.0;
    const double size = worldSize(zoom);
    const double s = sin(lat * kPi / 180.0);
    x = (lon + 180.0) / 360.0 * size;
    y = (0.5 - log((1.0 + s) / (1.0 - s)) / (4.0 * kPi)) * size;
}

int wrap(int v, int n) {
    v %= n;
    return v < 0 ? v + n : v;
}

// East or west, whichever is nearer, round a world this wide.
double nearer(double dx, double size) {
    if (dx > size * 0.5) dx -= size;
    if (dx < -size * 0.5) dx += size;
    return dx;
}

void setColor(const Cairo::RefPtr<Cairo::Context> &cr, uint32_t rgb, double alpha = 1.0) {
    cr->set_source_rgba(((rgb >> 16) & 0xFF) / 255.0, ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0, alpha);
}

void roundedRect(const Cairo::RefPtr<Cairo::Context> &cr, double x, double y, double w, double h, double r) {
    cr->begin_new_sub_path();
    cr->arc(x + w - r, y + r, r, -kPi / 2, 0);
    cr->arc(x + w - r, y + h - r, r, 0, kPi / 2);
    cr->arc(x + r, y + h - r, r, kPi / 2, kPi);
    cr->arc(x + r, y + r, r, kPi, 3 * kPi / 2);
    cr->close_path();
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

struct PngRead {
    const std::string &png;
    size_t at = 0;
};

cairo_status_t readPng(void *closure, unsigned char *out, unsigned int length) {
    auto *r = static_cast<PngRead *>(closure);
    if (length > r->png.size() - r->at) return CAIRO_STATUS_READ_ERROR;
    memcpy(out, r->png.data() + r->at, length);
    r->at += length;
    return CAIRO_STATUS_SUCCESS;
}

// None for a PNG that is not a whole tile.
Cairo::RefPtr<Cairo::ImageSurface> decode(const std::string &png) {
    PngRead r{png};
    cairo_surface_t *s = cairo_image_surface_create_from_png_stream(readPng, &r);
    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS || cairo_image_surface_get_width(s) != kTilePx ||
        cairo_image_surface_get_height(s) != kTilePx) {
        cairo_surface_destroy(s);
        return {};
    }
    return Cairo::RefPtr<Cairo::ImageSurface>(new Cairo::ImageSurface(s, true));
}

// nodeMapBuildKernel(): a quartic falloff, soft at the edge without a
// Gaussian's long tail.
const std::vector<uint8_t> &heatKernel() {
    static const std::vector<uint8_t> kernel = [] {
        const int side = 2 * kHeatR + 1;
        std::vector<uint8_t> k((size_t)side * side);
        const float r2 = (float)(kHeatR * kHeatR);
        for (int y = -kHeatR; y <= kHeatR; y++) {
            for (int x = -kHeatR; x <= kHeatR; x++) {
                float f = 1.0f - (float)(x * x + y * y) / r2;
                f = f > 0.0f ? f * f : 0.0f;
                k[(size_t)(y + kHeatR) * side + (x + kHeatR)] = (uint8_t)lroundf(f * (float)kHeatPeak);
            }
        }
        return k;
    }();
    return kernel;
}

// nodeMapHeatColor(): blue, cyan, green, yellow and red at 0, 64, 128, 192 and
// 255.
void heatColor(int v, int &r, int &g, int &b) {
    static constexpr int kStops[5][3] = {
        {48, 96, 255}, {0, 224, 255}, {64, 236, 72}, {255, 224, 0}, {255, 48, 32},
    };
    const int seg = v >= 255 ? 3 : v / 64;
    const int t = v >= 255 ? 64 : v - seg * 64;
    r = kStops[seg][0] + (kStops[seg + 1][0] - kStops[seg][0]) * t / 64;
    g = kStops[seg][1] + (kStops[seg + 1][1] - kStops[seg][1]) * t / 64;
    b = kStops[seg][2] + (kStops[seg + 1][2] - kStops[seg][2]) * t / 64;
}

}  // namespace

MapWindow::MapWindow(Gtk::Window &parent) {
    set_transient_for(parent);
    m_header.set_show_close_button(true);
    m_zoomOut.set_image_from_icon_name("zoom-out-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_zoomOut.set_tooltip_text("Zoom Out (\u2212)");
    m_zoomOut.signal_clicked().connect(
        [this] { zoomBy(-1, m_area.get_allocated_width() / 2.0, m_area.get_allocated_height() / 2.0); });
    m_zoomIn.set_image_from_icon_name("zoom-in-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_zoomIn.set_tooltip_text("Zoom In (+)");
    m_zoomIn.signal_clicked().connect(
        [this] { zoomBy(1, m_area.get_allocated_width() / 2.0, m_area.get_allocated_height() / 2.0); });
    m_zoomLabel.set_width_chars(2);
    m_zoomLabel.set_tooltip_text("Zoom level");
    m_zoomBox.set_spacing(6);
    m_zoomBox.pack_start(m_zoomOut, false, false);
    m_zoomBox.pack_start(m_zoomLabel, false, false);
    m_zoomBox.pack_start(m_zoomIn, false, false);
    m_header.pack_start(m_zoomBox);
    m_recentre.set_image_from_icon_name("find-location-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_recentre.signal_clicked().connect(sigc::mem_fun(*this, &MapWindow::recentre));
    m_overview.set_image_from_icon_name("zoom-fit-best-symbolic", Gtk::ICON_SIZE_BUTTON);
    m_overview.signal_clicked().connect(sigc::mem_fun(*this, &MapWindow::openingView));
    m_header.pack_end(m_overview);
    m_header.pack_end(m_recentre);
    set_titlebar(m_header);

    m_area.add_events(Gdk::BUTTON_PRESS_MASK | Gdk::BUTTON_RELEASE_MASK | Gdk::BUTTON1_MOTION_MASK |
                      Gdk::SCROLL_MASK | Gdk::SMOOTH_SCROLL_MASK);
    m_area.signal_draw().connect(sigc::mem_fun(*this, &MapWindow::onDraw));
    m_area.signal_button_press_event().connect(sigc::mem_fun(*this, &MapWindow::onPress));
    m_area.signal_button_release_event().connect([this](GdkEventButton *e) {
        if (e->button == 1) m_dragging = false;
        return true;
    });
    m_area.signal_motion_notify_event().connect(sigc::mem_fun(*this, &MapWindow::onMotion));
    m_area.signal_scroll_event().connect(sigc::mem_fun(*this, &MapWindow::onScroll));
    m_area.signal_size_allocate().connect(
        [this](Gtk::Allocation &) {
            if (m_viewPending) openingView();
            else viewChanged(true);
        },
        true);
    add(m_area);

    // Closed, it is only hidden, to open again as it was left.
    signal_delete_event().connect([this](GdkEventAny *) {
        hide();
        return true;
    });
    // Hidden, no more tiles are wanted; one being fetched is kept in the
    // cache.
    signal_hide().connect([this] {
        if (m_token) corehost::cancelMapTiles(m_token);
        m_token = 0;
        m_pending.clear();
        m_noNetwork.clear();
        m_requestTimer.disconnect();
        m_retryTimer.disconnect();
        m_dragging = false;
    });
    signal_key_press_event().connect(sigc::mem_fun(*this, &MapWindow::onKey), false);

    int width = kDefaultWidth, height = kDefaultHeight;
    Gdk::Rectangle area;
    if (workArea(area)) {
        width = std::min(width, area.get_width() * 9 / 10);
        height = std::min(height, area.get_height() * 3 / 4);
    }
    set_default_size(width, height);
    show_all_children();
}

// One window for both, as the device has one map screen: it opens on the
// last one asked for.
void MapWindow::locate(uint32_t nodeId, const std::string &name) {
    m_all = false;
    m_nodeId = nodeId;
    set_title("Locate");
    m_header.set_title("Locate");
    m_header.set_subtitle(ui::validUtf8(name));
    m_recentre.set_tooltip_text("Centre on the Node (H)");
    m_overview.set_tooltip_text("Back to the Node (Space)");
    m_pinHave = false;
    for (const Point &p : m_points) {
        if (p.id != nodeId) continue;
        m_pinHave = true;
        m_pinLat = p.lat;
        m_pinLon = p.lon;
    }
    m_viewPending = true;
    present();
    if (m_viewPending) openingView();
}

void MapWindow::showAll() {
    m_all = true;
    m_nodeId = 0;
    set_title("Node Map");
    m_header.set_title("Node Map");
    showSubtitle();
    m_recentre.set_tooltip_text("Centre on This Node (H)");
    m_overview.set_tooltip_text("Show Every Node (Space)");
    m_pinHave = m_selfHave;
    m_pinLat = m_selfLat;
    m_pinLon = m_selfLon;
    m_heatStale = true;
    m_viewPending = true;
    present();
    if (m_viewPending) openingView();
}

// The pin follows its node, where the device's stays where it opened; the
// view stays where it is.
void MapWindow::setNodes(const corehost::NodesChanged &n) {
    std::vector<Point> points;
    for (const corehost::NodeInfo &node : n.nodes) {
        if (node.hasPosition) points.push_back({node.name.id, node.latI / 1e7, node.lonI / 1e7});
    }
    const bool moved = points.size() != m_points.size() ||
                       !std::equal(points.begin(), points.end(), m_points.begin(), [](const Point &a, const Point &b) {
                           return a.id == b.id && a.lat == b.lat && a.lon == b.lon;
                       });
    m_points = std::move(points);
    m_selfHave = n.selfHasPosition;
    m_selfLat = n.selfLatI / 1e7;
    m_selfLon = n.selfLonI / 1e7;
    if (m_all) {
        m_pinHave = m_selfHave;
        m_pinLat = m_selfLat;
        m_pinLon = m_selfLon;
        showSubtitle();
    } else {
        for (const Point &p : m_points) {
            if (p.id != m_nodeId) continue;
            m_pinHave = true;
            m_pinLat = p.lat;
            m_pinLon = p.lon;
        }
    }
    if (moved) m_heatStale = true;
    if (get_visible()) m_area.queue_draw();
}

// A tile is kept whichever request it answers: one asked for before a pan can
// be wanted again after another.
void MapWindow::setTile(const corehost::MapTile &t) {
    const bool current = m_token && t.token == m_token;
    if (t.outcome == Outcome::Loaded) {
        if (auto surface = decode(t.png)) {
            keep(t.key, std::move(surface));
            m_pending.erase(t.key);
            m_noNetwork.erase(t.key);
            m_failed.erase(t.key);
            if (get_visible()) m_area.queue_draw();
            return;
        }
        printf("[map] tile not decoded z=%d x=%ld y=%ld\n", t.key.zoom, (long)t.key.x, (long)t.key.y);
    }
    if (!current) return;
    if (t.outcome == Outcome::NoNetwork) {
        // Still asked for: it comes once there is a network.
        m_noNetwork.insert(t.key);
    } else {
        m_pending.erase(t.key);
        m_noNetwork.erase(t.key);
        m_failed[t.key] = g_get_monotonic_time();
        retryLater();
    }
    m_area.queue_draw();
}

void MapWindow::openingView() {
    if (!sized()) {
        m_viewPending = true;
        return;
    }
    m_viewPending = false;
    if (m_all) {
        fitAll();
    } else if (m_pinHave) {
        m_zoom = kZoomDefault;
        centreOn(m_pinLat, m_pinLon);
    } else {
        m_zoom = kZoomMin;
        centreOn(0, 0);
    }
}

void MapWindow::recentre() {
    if (!sized()) return;
    if (!m_all) {
        if (m_pinHave) centreOn(m_pinLat, m_pinLon);
        return;
    }
    if (!m_selfHave) {
        fitAll();
        return;
    }
    m_zoom = kSelfZoom;
    centreOn(m_selfLat, m_selfLon);
}

// nodeMapFitAll(): the closest zoom at which every node fits, inside a margin,
// centred on them. As there, a set of nodes either side of the antimeridian
// is framed the long way round.
void MapWindow::fitAll() {
    if (m_points.empty()) {
        // Nothing to frame: this node, else the world.
        if (m_selfHave) {
            m_zoom = kZoomDefault;
            centreOn(m_selfLat, m_selfLon);
        } else {
            m_zoom = kZoomMin;
            centreOn(0, 0);
        }
        return;
    }
    double minX = 0, maxX = 0, minY = 0, maxY = 0;
    for (size_t i = 0; i < m_points.size(); i++) {
        double x = 0, y = 0;
        latLonToWorld(m_points[i].lat, m_points[i].lon, 0, x, y);
        if (i == 0 || x < minX) minX = x;
        if (i == 0 || x > maxX) maxX = x;
        if (i == 0 || y < minY) minY = y;
        if (i == 0 || y > maxY) maxY = y;
    }
    const double fitW = std::max(1, m_area.get_allocated_width() - 2 * kFitMargin);
    const double fitH = std::max(1, m_area.get_allocated_height() - 2 * kFitMargin);
    int zoom = kZoomMin;
    for (int z = kFitZoomMax; z > kZoomMin; z--) {
        const double scale = ldexp(1.0, z);
        if ((maxX - minX) * scale <= fitW && (maxY - minY) * scale <= fitH) {
            zoom = z;
            break;
        }
    }
    m_zoom = zoom;
    const double scale = ldexp(1.0, zoom);
    m_cx = (minX + maxX) * 0.5 * scale;
    m_cy = (minY + maxY) * 0.5 * scale;
    viewChanged(false);
}

void MapWindow::centreOn(double lat, double lon) {
    latLonToWorld(lat, lon, m_zoom, m_cx, m_cy);
    viewChanged(false);
}

void MapWindow::zoomBy(int steps, double atX, double atY) {
    if (!sized()) return;
    const int zoom = std::max(kZoomMin, std::min(kZoomMax, m_zoom + steps));
    if (zoom == m_zoom) return;
    // A zoom is the world scaled: the point under atX, atY scales with it, and
    // the centre is put back round it.
    const double offX = atX - m_area.get_allocated_width() / 2.0;
    const double offY = atY - m_area.get_allocated_height() / 2.0;
    const double scale = ldexp(1.0, zoom - m_zoom);
    m_cx = (m_cx + offX) * scale - offX;
    m_cy = (m_cy + offY) * scale - offY;
    m_zoom = zoom;
    m_dragging = false;
    viewChanged(false);
}

// nodeLocatePanBy(): the map moves by dx, dy, the view the other way.
void MapWindow::panBy(double dx, double dy) {
    if (!sized()) return;
    m_cx -= dx;
    m_cy -= dy;
    viewChanged(true);
}

void MapWindow::normalize() {
    const double size = worldSize(m_zoom);
    m_cx = fmod(m_cx, size);
    if (m_cx < 0.0) m_cx += size;
    const double half = m_area.get_allocated_height() * 0.5;
    if (size <= 2 * half) m_cy = size * 0.5;
    else m_cy = std::max(half, std::min(size - half, m_cy));
}

void MapWindow::viewChanged(bool settle) {
    normalize();
    showZoom();
    m_area.queue_draw();
    if (settle) requestSoon();
    else requestTiles();
}

void MapWindow::requestTiles() {
    m_requestTimer.disconnect();
    if (!get_visible() || !sized() || m_viewPending) return;
    const gint64 now = g_get_monotonic_time();
    for (auto it = m_failed.begin(); it != m_failed.end();) {
        if (now - it->second >= kRetryUs) it = m_failed.erase(it);
        else ++it;
    }
    const int w = m_area.get_allocated_width(), h = m_area.get_allocated_height();
    const double left = floor(m_cx - w * 0.5 + 0.5), top = floor(m_cy - h * 0.5 + 0.5);
    const int n = 1 << m_zoom;
    const int tx0 = (int)floor(left / kTilePx), tx1 = (int)floor((left + w - 1) / kTilePx);
    const int ty0 = std::max(0, (int)floor(top / kTilePx));
    const int ty1 = std::min(n - 1, (int)floor((top + h - 1) / kTilePx));
    // Nearest the middle first.
    std::vector<std::pair<double, MapTileKey>> wanted;
    std::set<MapTileKey> inView;
    for (int ty = ty0; ty <= ty1; ty++) {
        for (int tx = tx0; tx <= tx1; tx++) {
            const MapTileKey k{m_zoom, wrap(tx, n), ty};
            if (!inView.insert(k).second || m_tiles.count(k) || m_failed.count(k)) continue;
            const double dx = (tx + 0.5) * kTilePx - (left + w * 0.5);
            const double dy = (ty + 0.5) * kTilePx - (top + h * 0.5);
            wanted.emplace_back(dx * dx + dy * dy, k);
        }
    }
    m_cap = std::max<size_t>(96, 2 * inView.size());
    std::stable_sort(wanted.begin(), wanted.end(),
                     [](const auto &a, const auto &b) { return a.first < b.first; });
    std::vector<MapTileKey> keys;
    std::set<MapTileKey> pending;
    for (const auto &w : wanted) {
        keys.push_back(w.second);
        pending.insert(w.second);
    }
    retryLater();
    // Already asked for, and coming.
    if (m_token && pending == m_pending) return;
    m_pending = std::move(pending);
    m_noNetwork.clear();
    if (keys.empty()) {
        if (m_token) corehost::cancelMapTiles(m_token);
        m_token = 0;
    } else {
        m_token = corehost::mapTiles(std::move(keys));
    }
    m_area.queue_draw();
}

void MapWindow::requestSoon() {
    m_requestTimer.disconnect();
    m_requestTimer = Glib::signal_timeout().connect(
        [this] {
            requestTiles();
            return false;
        },
        kSettleMs);
}

// When the first failure is due to be asked for again.
void MapWindow::retryLater() {
    m_retryTimer.disconnect();
    if (m_failed.empty() || !get_visible()) return;
    gint64 first = G_MAXINT64;
    for (const auto &f : m_failed) first = std::min(first, f.second);
    const gint64 waitMs = std::max<gint64>(0, (first + kRetryUs - g_get_monotonic_time()) / 1000) + 50;
    m_retryTimer = Glib::signal_timeout().connect(
        [this] {
            requestTiles();
            return false;
        },
        (unsigned)waitMs);
}

void MapWindow::showZoom() {
    m_zoomLabel.set_text(std::to_string(m_zoom));
    m_zoomOut.set_sensitive(m_zoom > kZoomMin);
    m_zoomIn.set_sensitive(m_zoom < kZoomMax);
}

void MapWindow::showSubtitle() {
    if (m_all) m_header.set_subtitle(std::to_string(m_points.size()) + " located");
}

bool MapWindow::sized() const {
    return m_area.get_allocated_width() > 1 && m_area.get_allocated_height() > 1;
}

const MapWindow::Tile *MapWindow::tile(const MapTileKey &k) {
    const auto it = m_tiles.find(k);
    if (it == m_tiles.end()) return nullptr;
    it->second.used = ++m_clock;
    return &it->second;
}

void MapWindow::keep(const MapTileKey &k, Cairo::RefPtr<Cairo::ImageSurface> surface) {
    Tile &t = m_tiles[k];
    t.surface = std::move(surface);
    t.used = ++m_clock;
    while (m_tiles.size() > m_cap) {
        const auto oldest = std::min_element(m_tiles.begin(), m_tiles.end(), [](const auto &a, const auto &b) {
            return a.second.used < b.second.used;
        });
        m_tiles.erase(oldest);
    }
}

bool MapWindow::onDraw(const Cairo::RefPtr<Cairo::Context> &cr) {
    const int w = m_area.get_allocated_width(), h = m_area.get_allocated_height();
    const bool dark = ui::darkTheme(*this);
    setColor(cr, dark ? kGroundDark : kGroundLight);
    cr->paint();
    if (m_viewPending) return true;
    HeatView v;
    v.zoom = m_zoom;
    v.left = floor(m_cx - w * 0.5 + 0.5);
    v.top = floor(m_cy - h * 0.5 + 0.5);
    v.w = w;
    v.h = h;
    const int n = 1 << m_zoom;
    const int tx0 = (int)floor(v.left / kTilePx), tx1 = (int)floor((v.left + w - 1) / kTilePx);
    const int ty0 = std::max(0, (int)floor(v.top / kTilePx));
    const int ty1 = std::min(n - 1, (int)floor((v.top + h - 1) / kTilePx));
    int drawn = 0, missing = 0;
    bool noNetwork = false, failed = false, waiting = false;
    for (int ty = ty0; ty <= ty1; ty++) {
        for (int tx = tx0; tx <= tx1; tx++) {
            const MapTileKey k{m_zoom, wrap(tx, n), ty};
            const double x = (double)tx * kTilePx - v.left, y = (double)ty * kTilePx - v.top;
            if (const Tile *t = tile(k)) {
                cr->set_source(t->surface, x, y);
                cr->rectangle(x, y, kTilePx, kTilePx);
                cr->fill();
                drawn++;
                continue;
            }
            missing++;
            if (m_noNetwork.count(k)) noNetwork = true;
            else if (m_failed.count(k)) failed = true;
            else waiting = true;
            drawStandIn(cr, k, x, y);
        }
    }
    if (m_all) drawNodes(cr, v);
    if (m_pinHave) drawPin(cr, v);
    const char *status = nullptr;
    if (missing && noNetwork) status = "No network connection";
    else if (missing && !drawn) status = failed && !waiting ? "Map unavailable" : "Loading map\u2026";
    if (status) drawChip(cr, status, false, w / 2, h / 2, true, dark);
    drawChip(cr, "\u00A9 OpenStreetMap contributors", true, 2, h - 2, false, dark);
    return true;
}

// While a tile comes: what the cache here has of the place, in a tile further
// out, scaled up, and in tiles further in, scaled down.
void MapWindow::drawStandIn(const Cairo::RefPtr<Cairo::Context> &cr, const MapTileKey &k, double x, double y) {
    for (int up = 1; up <= 5 && k.zoom - up >= kZoomMin; up++) {
        const Tile *t = tile(MapTileKey{k.zoom - up, k.x >> up, k.y >> up});
        if (!t) continue;
        const int f = 1 << up;
        cr->save();
        cr->rectangle(x, y, kTilePx, kTilePx);
        cr->clip();
        cr->translate(x - (double)(k.x & (f - 1)) * kTilePx, y - (double)(k.y & (f - 1)) * kTilePx);
        cr->scale(f, f);
        cr->set_source(t->surface, 0, 0);
        cr->paint();
        cr->restore();
        break;
    }
    if (k.zoom >= kZoomMax) return;
    for (int j = 0; j < 2; j++) {
        for (int i = 0; i < 2; i++) {
            const Tile *t = tile(MapTileKey{k.zoom + 1, 2 * k.x + i, 2 * k.y + j});
            if (!t) continue;
            cr->save();
            cr->translate(x + i * kTilePx * 0.5, y + j * kTilePx * 0.5);
            cr->scale(0.5, 0.5);
            cr->set_source(t->surface, 0, 0);
            cr->rectangle(0, 0, kTilePx, kTilePx);
            cr->fill();
            cr->restore();
        }
    }
}

// nodeMapPaintRect(): the heat, and a dot on each node, so a lone node is
// pinpointed and not only implied by its blob.
void MapWindow::drawNodes(const Cairo::RefPtr<Cairo::Context> &cr, const HeatView &v) {
    if (m_heatStale || !(v == m_heatView)) buildHeat(v);
    if (m_heat) {
        cr->set_source(m_heat, 0, 0);
        cr->paint();
    }
    // Every ring, then every core, so no node's ring cuts into another's core.
    for (int pass = 0; pass < 2; pass++) {
        setColor(cr, pass ? kWhite : kDotRing);
        for (const auto &d : m_dots) {
            cr->begin_new_sub_path();
            cr->arc(d.first, d.second, pass ? 1.75 : 3.0, 0, 2 * kPi);
        }
        cr->fill();
    }
}

// nodeMapRebuildOverlay(): the heat of the nodes in view, or near enough for
// their blobs to reach it.
void MapWindow::buildHeat(const HeatView &v) {
    m_heatView = v;
    m_heatStale = false;
    m_dots.clear();
    const double size = worldSize(v.zoom);
    const double middle = v.left + v.w * 0.5;
    m_heatLevels.assign((size_t)v.w * v.h, 0);
    const std::vector<uint8_t> &kernel = heatKernel();
    const int side = 2 * kHeatR + 1;
    int x0 = v.w, y0 = v.h, x1 = -1, y1 = -1;   // the levels set
    for (const Point &p : m_points) {
        double wx = 0, wy = 0;
        latLonToWorld(p.lat, p.lon, v.zoom, wx, wy);
        const double sx = middle + nearer(wx - middle, size) - v.left, sy = wy - v.top;
        if (sx < -kHeatR || sx > v.w + kHeatR || sy < -kHeatR || sy > v.h + kHeatR) continue;
        m_dots.emplace_back(sx, sy);
        const int cx = (int)lround(sx), cy = (int)lround(sy);
        const int ya = std::max(0, cy - kHeatR), yb = std::min(v.h - 1, cy + kHeatR);
        const int xa = std::max(0, cx - kHeatR), xb = std::min(v.w - 1, cx + kHeatR);
        if (xa > xb || ya > yb) continue;
        for (int y = ya; y <= yb; y++) {
            uint8_t *row = &m_heatLevels[(size_t)y * v.w];
            const uint8_t *k = &kernel[(size_t)(y - cy + kHeatR) * side];
            for (int x = xa; x <= xb; x++) row[x] = (uint8_t)std::min(255, row[x] + k[x - cx + kHeatR]);
        }
        x0 = std::min(x0, xa);
        y0 = std::min(y0, ya);
        x1 = std::max(x1, xb);
        y1 = std::max(y1, yb);
    }
    if (x1 < 0) {
        m_heat.clear();
        return;
    }
    if (!m_heat || m_heat->get_width() != v.w || m_heat->get_height() != v.h)
        m_heat = Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32, v.w, v.h);
    m_heat->flush();
    unsigned char *data = m_heat->get_data();
    const int stride = m_heat->get_stride();
    memset(data, 0, (size_t)stride * v.h);
    for (int y = y0; y <= y1; y++) {
        auto *px = reinterpret_cast<uint32_t *>(data + (size_t)y * stride);
        const uint8_t *levels = &m_heatLevels[(size_t)y * v.w];
        for (int x = x0; x <= x1; x++) {
            const int level = levels[x];
            if (!level) continue;
            // Fading in from nothing at a blob's edge, and stopping short of
            // opaque, so the streets under a hot spot still show.
            const int a = std::min(level * 3, 190);
            int r = 0, g = 0, b = 0;
            heatColor(level, r, g, b);
            px[x] = (uint32_t)a << 24 | (uint32_t)(r * a / 255) << 16 | (uint32_t)(g * a / 255) << 8 |
                    (uint32_t)(b * a / 255);
        }
    }
    m_heat->mark_dirty();
}

// Its tip on the place, and hidden with the tip out of view, as on the device.
void MapWindow::drawPin(const Cairo::RefPtr<Cairo::Context> &cr, const HeatView &v) {
    double wx = 0, wy = 0;
    latLonToWorld(m_pinLat, m_pinLon, v.zoom, wx, wy);
    const double middle = v.left + v.w * 0.5;
    const double tipX = lround(middle + nearer(wx - middle, worldSize(v.zoom)) - v.left);
    const double tipY = lround(wy - v.top);
    if (tipX < 0 || tipX > v.w || tipY < 0 || tipY > v.h) return;
    // Pixel centres, for a stem with sharp sides.
    const double x = tipX + 0.5;
    const double headY = tipY - kPinH + kPinW / 2;
    setColor(cr, kWhite);
    cr->rectangle(x - 2.5, headY, 5, tipY - headY);
    cr->fill();
    setColor(cr, kPinRed);
    cr->rectangle(x - 1.5, headY, 3, tipY - headY - 1);
    cr->fill();
    setColor(cr, kWhite);
    cr->arc(x, headY, kPinW / 2, 0, 2 * kPi);
    cr->fill();
    setColor(cr, kPinRed);
    cr->arc(x, headY, kPinW / 2 - 2, 0, 2 * kPi);
    cr->fill();
}

// Text on a chip over the map: centred on x, y, or with its bottom left
// corner there.
void MapWindow::drawChip(const Cairo::RefPtr<Cairo::Context> &cr, const Glib::ustring &text, bool small, int x, int y,
                         bool centred, bool dark) {
    auto layout = m_area.create_pango_layout(text);
    if (small) {
        Pango::FontDescription font = m_area.get_pango_context()->get_font_description();
        if (font.get_size_is_absolute()) font.set_absolute_size(font.get_size() * 0.85);
        else font.set_size(font.get_size() * 85 / 100);
        layout->set_font_description(font);
    }
    int tw = 0, th = 0;
    layout->get_pixel_size(tw, th);
    const int padX = small ? 4 : 8, padY = small ? 1 : 4;
    const double cw = tw + 2 * padX, ch = th + 2 * padY;
    const double cx = centred ? floor(x - cw / 2) : x, cy = centred ? floor(y - ch / 2) : y - ch;
    roundedRect(cr, cx, cy, cw, ch, 3);
    setColor(cr, dark ? kChipDark : kChipLight, kChipAlpha);
    cr->fill();
    setColor(cr, dark ? kChipTextDark : kChipTextLight);
    cr->move_to(cx + padX, cy + padY);
    layout->show_in_cairo_context(cr);
}

// The device's keys (src/ui/24_keyboard.inc), and the desktop's for a map.
bool MapWindow::onKey(GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if ((e->keyval == GDK_KEY_Escape && mods == 0) ||
        (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_W))) {
        hide();
        return true;
    }
    const bool plain = mods == 0 || mods == GDK_SHIFT_MASK;
    const bool ctrl = (mods & ~GDK_SHIFT_MASK) == GDK_CONTROL_MASK;
    const double midX = m_area.get_allocated_width() / 2.0, midY = m_area.get_allocated_height() / 2.0;
    // About a fifth of the map a press, as on the device.
    const double step = std::max(24.0, std::min(midX, midY) * 2 / 5);
    switch (e->keyval) {
    case GDK_KEY_plus:
    case GDK_KEY_equal:
    case GDK_KEY_KP_Add:
        if (!plain && !ctrl) return false;
        zoomBy(1, midX, midY);
        return true;
    case GDK_KEY_minus:
    case GDK_KEY_underscore:
    case GDK_KEY_KP_Subtract:
        if (!plain && !ctrl) return false;
        zoomBy(-1, midX, midY);
        return true;
    case GDK_KEY_0:
    case GDK_KEY_KP_0:
        if (!ctrl) return false;
        openingView();
        return true;
    default: break;
    }
    if (!plain) return false;
    switch (e->keyval) {
    case GDK_KEY_Up:
    case GDK_KEY_KP_Up:
    case GDK_KEY_i:
    case GDK_KEY_I: panBy(0, step); return true;
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
    case GDK_KEY_k:
    case GDK_KEY_K: panBy(0, -step); return true;
    case GDK_KEY_Left:
    case GDK_KEY_KP_Left:
    case GDK_KEY_j:
    case GDK_KEY_J: panBy(step, 0); return true;
    case GDK_KEY_Right:
    case GDK_KEY_KP_Right:
    case GDK_KEY_l:
    case GDK_KEY_L: panBy(-step, 0); return true;
    case GDK_KEY_Page_Up:
    case GDK_KEY_KP_Page_Up:
    case GDK_KEY_m:
    case GDK_KEY_M: zoomBy(1, midX, midY); return true;
    case GDK_KEY_Page_Down:
    case GDK_KEY_KP_Page_Down:
    case GDK_KEY_n:
    case GDK_KEY_N: zoomBy(-1, midX, midY); return true;
    case GDK_KEY_h:
    case GDK_KEY_H:
    case GDK_KEY_c:
    case GDK_KEY_C: recentre(); return true;
    case GDK_KEY_space: openingView(); return true;
    default: return false;
    }
}

bool MapWindow::onScroll(GdkEventScroll *e) {
    int steps = 0;
    switch (e->direction) {
    case GDK_SCROLL_UP: steps = 1; break;
    case GDK_SCROLL_DOWN: steps = -1; break;
    case GDK_SCROLL_SMOOTH:
        // A touchpad's, a step of zoom for each wheel notch's worth.
        m_scrolled += e->delta_y;
        while (m_scrolled <= -1) {
            steps++;
            m_scrolled += 1;
        }
        while (m_scrolled >= 1) {
            steps--;
            m_scrolled -= 1;
        }
        break;
    default: return false;
    }
    if (steps) zoomBy(steps, e->x, e->y);
    return true;
}

// A drag pans; a double click zooms in on where it is.
bool MapWindow::onPress(GdkEventButton *e) {
    if (e->button != 1) return false;
    if (e->type == GDK_2BUTTON_PRESS) {
        zoomBy(1, e->x, e->y);
        return true;
    }
    if (e->type != GDK_BUTTON_PRESS) return false;
    m_dragging = true;
    m_dragX = e->x;
    m_dragY = e->y;
    m_dragCx = m_cx;
    m_dragCy = m_cy;
    return true;
}

bool MapWindow::onMotion(GdkEventMotion *e) {
    if (!m_dragging) return false;
    m_cx = m_dragCx - (e->x - m_dragX);
    m_cy = m_dragCy - (e->y - m_dragY);
    viewChanged(true);
    return true;
}
