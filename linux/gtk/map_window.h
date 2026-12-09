// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's map, of OpenStreetMap's tiles as the core's corehost::MapTile
// brings them. The Nodes screen's Locate (src/ui/16_node_locate.inc), from a
// node's menu: a pin on the node. Its Map, Node Map in the menu: every node
// with a position, as a heat map with a dot on each, and a pin on this node.
// Dragging, the arrows, or I, J, K and L pan it; the wheel, a double click,
// the buttons, + and −, M and N, or Page Up and Page Down zoom it; H centres
// it on the node again and Space goes back to how it opened.
#include <cairomm/surface.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/label.h>
#include <gtkmm/window.h>

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core_host.h"

class MapWindow : public Gtk::Window {
public:
    explicit MapWindow(Gtk::Window &parent);

    // A node, under the pin; name: the node's, as shown.
    void locate(uint32_t nodeId, const std::string &name);
    // Every node with a position.
    void showAll();
    // From the core: each list, open or not, so it opens on the nodes as they
    // are.
    void setNodes(const corehost::NodesChanged &n);
    void setTile(const corehost::MapTile &t);

private:
    struct Point {
        uint32_t id = 0;
        double   lat = 0, lon = 0;
    };
    struct Tile {
        Cairo::RefPtr<Cairo::ImageSurface> surface;
        uint64_t used = 0;   // m_clock as it was last drawn or stored
    };
    // The view the heat was built for: its top left corner in the world.
    struct HeatView {
        int    zoom = -1;
        double left = 0, top = 0;
        int    w = 0, h = 0;
        bool operator==(const HeatView &o) const {
            return zoom == o.zoom && left == o.left && top == o.top && w == o.w && h == o.h;
        }
    };

    // How it opened: Locate on the node at its zoom, the node map framing every
    // node. Once the map has its size, which the node map's frame takes.
    void openingView();
    // The location button and H: Locate on the node at the zoom it has, the
    // node map on this node at a zoom that shows the mesh around it, or every
    // node while this node has no position.
    void recentre();
    void fitAll();
    void centreOn(double lat, double lon);
    // About a point of the map, which stays where it is.
    void zoomBy(int steps, double atX, double atY);
    void panBy(double dx, double dy);
    // The centre kept on the world: round it east and west, and off its top
    // and bottom edges.
    void normalize();
    // The tiles in view and not here, asked for: at once, or once the view has
    // been still a moment (requestSoon()).
    void requestTiles();
    void requestSoon();
    void retryLater();
    void viewChanged(bool settle);
    void showZoom();
    void showSubtitle();
    bool sized() const;
    // Kept as the last used, for the cache.
    const Tile *tile(const corehost::MapTileKey &k);
    void keep(const corehost::MapTileKey &k, Cairo::RefPtr<Cairo::ImageSurface> surface);
    bool onDraw(const Cairo::RefPtr<Cairo::Context> &cr);
    void drawStandIn(const Cairo::RefPtr<Cairo::Context> &cr, const corehost::MapTileKey &k, double x, double y);
    void drawNodes(const Cairo::RefPtr<Cairo::Context> &cr, const HeatView &v);
    void buildHeat(const HeatView &v);
    void drawPin(const Cairo::RefPtr<Cairo::Context> &cr, const HeatView &v);
    void drawChip(const Cairo::RefPtr<Cairo::Context> &cr, const Glib::ustring &text, bool small, int x, int y,
                  bool centred, bool dark);
    bool onKey(GdkEventKey *e);
    bool onScroll(GdkEventScroll *e);
    bool onPress(GdkEventButton *e);
    bool onMotion(GdkEventMotion *e);

    Gtk::HeaderBar   m_header;
    Gtk::Box         m_zoomBox{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Button      m_zoomOut;
    Gtk::Label       m_zoomLabel;
    Gtk::Button      m_zoomIn;
    Gtk::Button      m_recentre;
    Gtk::Button      m_overview;   // openingView()
    Gtk::DrawingArea m_area;

    bool        m_all = false;   // the node map, not Locate
    uint32_t    m_nodeId = 0;    // Locate's
    int         m_zoom = 13;
    double      m_cx = 0, m_cy = 0;   // the centre, in pixels of the world at m_zoom
    bool        m_viewPending = false;
    bool        m_dragging = false;
    double      m_dragX = 0, m_dragY = 0;     // where the drag began
    double      m_dragCx = 0, m_dragCy = 0;   // the centre then
    double      m_scrolled = 0;   // a smooth scroll's, toward a step of zoom

    std::vector<Point> m_points;   // every node with a position
    bool        m_selfHave = false;
    double      m_selfLat = 0, m_selfLon = 0;
    bool        m_pinHave = false;
    double      m_pinLat = 0, m_pinLon = 0;

    // The node map's heat, and its nodes' dots, as they fall in the view
    // m_heatView.
    Cairo::RefPtr<Cairo::ImageSurface> m_heat;   // none with no node in view
    std::vector<uint8_t> m_heatLevels;
    std::vector<std::pair<double, double>> m_dots;
    HeatView    m_heatView;
    bool        m_heatStale = true;   // the nodes have changed since

    // The tiles drawn, decoded, the least lately used let go past m_cap.
    std::map<corehost::MapTileKey, Tile> m_tiles;
    uint64_t    m_clock = 0;
    size_t      m_cap = 96;
    uint32_t    m_token = 0;   // mapTiles()'s, answered here; 0 while hidden
    std::set<corehost::MapTileKey> m_pending;     // asked for under it, and not yet come
    std::set<corehost::MapTileKey> m_noNetwork;   // of those, waiting for a network
    std::map<corehost::MapTileKey, gint64> m_failed;   // when, by g_get_monotonic_time()
    sigc::connection m_requestTimer;
    sigc::connection m_retryTimer;
};
