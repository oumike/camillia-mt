// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The nodes the core knows: a table of them to search and sort by any column,
// the one picked shown in full beside it, and what the Nodes screen does with
// a node (src/ui/17_nodes_actions.inc). While Show Archived Nodes is on, the
// archived nodes follow the others, dimmed, with Restore the one thing to do
// with them. It shows what the core sends (corehost::NodesChanged); the window
// opens a node's conversation.
#include <glibmm/main.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/cellrenderertext.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/gesturemultipress.h>
#include <gtkmm/grid.h>
#include <gtkmm/infobar.h>
#include <gtkmm/label.h>
#include <gtkmm/liststore.h>
#include <gtkmm/menu.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/overlay.h>
#include <gtkmm/paned.h>
#include <gtkmm/revealer.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/searchentry.h>
#include <gtkmm/stack.h>
#include <gtkmm/treemodelfilter.h>
#include <gtkmm/treemodelsort.h>
#include <gtkmm/treeview.h>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core_host.h"

class NodeView : public Gtk::Overlay {
public:
    NodeView();
    ~NodeView() override;

    // From the core.
    void setNodes(const corehost::NodesChanged &n);
    void setArchivedDetail(const corehost::ArchivedDetail &d);
    void setChannels(const std::vector<corehost::ChannelInfo> &channels);
    // What came of an action, but for an opened conversation: the window
    // shows that.
    void showResult(const corehost::NodeActionResult &r);
    // How the traceroute its dialog shows is going.
    void showTrace(const corehost::TraceUpdate &t);
    // The review of a node's new key, over the window: from its menu, its
    // details, or the conversation with it.
    void reviewKey(uint32_t id);
    void focusSearch();
    // The table, when it has rows to show; else the search.
    void focusTable();
    // A narrow window: the details slide over the table when a node is
    // picked, rather than taking a column of their own.
    void setNarrow(bool narrow);
    // Message Actions' rows for a message's sender (src/ui/17_nodes_actions.inc):
    // Traceroute, Message, Request Node Info and Position, Ignore. Nothing
    // for a node not on the list. `inDirect`: its conversation is open.
    void appendMessageItems(Gtk::Menu &menu, uint32_t id, bool inDirect);
    // A note there was no room for here: the view is not on screen. `error`:
    // something went wrong.
    sigc::signal<void, const std::string &, bool> &signal_note() { return m_signalNote; }
    // Line of Sight, from a node's menu: the node, and its name as shown.
    sigc::signal<void, uint32_t, const std::string &> &signal_line_of_sight() { return m_signalLineOfSight; }
    // Locate, from a node's menu: the node, and its name as shown.
    sigc::signal<void, uint32_t, const std::string &> &signal_locate() { return m_signalLocate; }

private:
    struct Columns : Gtk::TreeModelColumnRecord {
        Gtk::TreeModelColumn<guint>         id;
        Gtk::TreeModelColumn<int>           rank;        // the core's order; the archive's, for its nodes
        Gtk::TreeModelColumn<bool>          archived;    // a node of the archive, after the others either way
        Gtk::TreeModelColumn<bool>          favorite;
        Gtk::TreeModelColumn<bool>          keyChanged;
        Gtk::TreeModelColumn<bool>          sensitive;   // not ignored, nor archived
        Gtk::TreeModelColumn<Glib::ustring> chip;        // markup
        Gtk::TreeModelColumn<Glib::ustring> name;
        Gtk::TreeModelColumn<Pango::Style>  nameStyle;   // italic: archived
        Gtk::TreeModelColumn<Glib::ustring> heard;
        Gtk::TreeModelColumn<Glib::ustring> hops;
        Gtk::TreeModelColumn<Glib::ustring> snr;
        Gtk::TreeModelColumn<Glib::ustring> distance;
        Gtk::TreeModelColumn<Glib::ustring> battery;
        Gtk::TreeModelColumn<std::string>   nameKey;     // g_utf8_collate_key()
        Gtk::TreeModelColumn<std::string>   search;      // what a search matches, casefolded
        // The sort keys of the numeric columns; NaN: not known, last either way.
        Gtk::TreeModelColumn<double>        heardKey;    // age: the latest first
        Gtk::TreeModelColumn<double>        hopsKey;
        Gtk::TreeModelColumn<double>        snrKey;
        Gtk::TreeModelColumn<double>        distanceKey;
        Gtk::TreeModelColumn<double>        batteryKey;
        Columns() {
            add(id); add(rank); add(archived); add(favorite); add(keyChanged); add(sensitive);
            add(chip); add(name); add(nameStyle); add(heard); add(hops); add(snr);
            add(distance); add(battery); add(nameKey); add(search);
            add(heardKey); add(hopsKey); add(snrKey); add(distanceKey); add(batteryKey);
        }
    };

    struct Node {
        corehost::NodeInfo       info;
        int                      rank = 0;
        gint64                   heardMono = 0;   // g_get_monotonic_time() when last heard; 0: not yet
        Gtk::TreeModel::iterator row;             // in m_store
    };

    // A node of the archive, while they are shown.
    struct Archived {
        corehost::ArchivedNodeInfo info;
        int                        rank = 0;   // the latest archived first
        Gtk::TreeModel::iterator   row;
    };

    // The fields of the details pane, in order.
    enum Field {
        kHeard, kVia, kSnr, kHops, kChannel, kSigned,
        kLatitude, kLongitude, kAltitude, kDistance,
        kBattery, kVoltage, kChannelUse, kAirTime,
        kTemperature, kHumidity, kPressure,
        kFieldCount
    };
    static constexpr int kSectionCount = 4;
    // An archived node's, which has no link or readings to show.
    enum ArchiveField {
        kArchivedAt, kArchiveHeard, kArchiveKey,
        kArchiveLatitude, kArchiveLongitude, kArchiveAltitude,
        kArchiveFieldCount
    };
    static constexpr int kArchiveSectionCount = 2;

    void buildTable();
    void showSlide(bool show);
    void attachModels();
    void buildDetails();
    void buildArchiveDetails();
    void addColumn(const char *title, const Gtk::TreeModelColumn<Glib::ustring> &text,
                   const Gtk::TreeModelColumn<double> &sortKey);
    int  compareKeys(const Gtk::TreeModel::iterator &a, const Gtk::TreeModel::iterator &b,
                     const Gtk::TreeModelColumn<double> &key);
    int  byRank(const Gtk::TreeModel::iterator &a, const Gtk::TreeModel::iterator &b, int dir);
    int  byArchived(const Gtk::TreeModel::iterator &a, const Gtk::TreeModel::iterator &b, int dir);
    int  sortDirection();
    void fillRow(const Node &n);
    void fillArchivedRow(const Archived &a);
    bool updateAges();
    void updateEmpty();
    void showDetails();
    void showArchived(const Archived &a);
    // The pane's title: the node's chip in `color`, its name, and `sub` under it.
    void showTitle(const corehost::NodeName &name, const std::string &color, const std::string &sub);
    // The pane laid out for an archived node, or for one on the list.
    void setPaneArchived(bool archived);
    void setField(Field f, const std::string &value, const std::string &tip = {}, bool alert = false);
    void setArchiveField(ArchiveField f, const std::string &value, const std::string &tip = {});
    // The node's row picked and scrolled to, unless the search hides it.
    void selectNode(uint32_t id);

    uint32_t    selectedId();
    std::string nameOf(uint32_t id) const;
    std::string ageText(gint64 heardMono, bool sentence) const;
    std::string distanceText(float metres) const;
    std::string altitudeText(int32_t metres) const;
    // The node's menu, in m_menu; false when the node has gone.
    bool buildMenu(uint32_t id);
    void popupMenuAtCursor();
    void confirmRemove(uint32_t id);
    void confirmRestore(uint32_t id);
    void traceroute(uint32_t id);
    // m_review's text, for its node as it is now.
    void showKeyReview(const corehost::NodeInfo &n);
    void showStatus(const std::string &text, bool error);

    Columns                            m_cols;
    Glib::RefPtr<Gtk::ListStore>       m_store;
    Glib::RefPtr<Gtk::TreeModelFilter> m_filter;
    Glib::RefPtr<Gtk::TreeModelSort>   m_sort;
    std::map<uint32_t, Node>           m_nodes;
    std::map<uint32_t, Archived>       m_archived;
    // What the archive kept of a node besides its names, once asked for
    // (corehost::loadArchived()): for its details, while it stays archived.
    std::map<uint32_t, corehost::ArchivedDetail> m_archiveDetails;
    std::set<uint32_t>                 m_archiveAsked;
    std::map<int, std::string>         m_channelNames;
    bool                               m_imperial = false;
    bool                               m_haveNodes = false;
    std::string                        m_query;   // casefolded
    uint32_t                           m_shown = 0;
    bool                               m_shownArchived = false;

    Gtk::Paned          m_paned{Gtk::ORIENTATION_HORIZONTAL};
    bool                m_narrow = false;
    // The details, over the table, in a narrow window.
    Gtk::Revealer       m_slide;
    Gtk::Box            m_slideBox{Gtk::ORIENTATION_VERTICAL};
    Gtk::Button         m_slideClose;
    Glib::RefPtr<Gtk::GestureMultiPress> m_rowClick;

    // The table, on the left.
    Gtk::Box            m_left{Gtk::ORIENTATION_VERTICAL};
    Gtk::Box            m_bar{Gtk::ORIENTATION_HORIZONTAL, 6};
    Gtk::SearchEntry    m_search;
    Gtk::InfoBar        m_status;
    Gtk::Label          m_statusText;
    sigc::connection    m_statusTimer;
    Gtk::Stack          m_tableStack;
    Gtk::ScrolledWindow m_tableScroll;
    Gtk::TreeView       m_tree;
    Gtk::TreeViewColumn *m_nameColumn = nullptr;
    Gtk::Label          m_empty;
    Glib::RefPtr<Gtk::GestureMultiPress> m_press;
    sigc::connection    m_selectionChanged;

    // The node picked, on the right.
    Gtk::ScrolledWindow m_detailScroll;
    Gtk::Stack          m_detailStack;
    Gtk::Label          m_placeholder;
    Gtk::Box            m_detail{Gtk::ORIENTATION_VERTICAL, 6};
    Gtk::Box            m_titleBox{Gtk::ORIENTATION_HORIZONTAL, 10};
    Gtk::Label          m_chip;
    Glib::RefPtr<Gtk::CssProvider> m_chipCss;
    std::string         m_chipColor;
    Gtk::Label          m_name;
    Gtk::Label          m_sub;
    Gtk::InfoBar        m_keyBar;   // its key changed
    Gtk::Label          m_keyText;
    Gtk::Box            m_actions{Gtk::ORIENTATION_HORIZONTAL, 6};
    Gtk::Button         m_message;
    Gtk::Button         m_favorite;
    Gtk::Button         m_more;
    Gtk::Grid           m_grid;
    Gtk::Label          m_sections[kSectionCount];
    Gtk::Label          m_keys[kFieldCount];
    Gtk::Label          m_values[kFieldCount];
    // In m_grid's place for an archived node.
    Gtk::Grid           m_archiveGrid;
    Gtk::Label          m_archiveSections[kArchiveSectionCount];
    Gtk::Label          m_archiveKeys[kArchiveFieldCount];
    Gtk::Label          m_archiveValues[kArchiveFieldCount];
    Gtk::Label          m_archiveNote;

    std::unique_ptr<Gtk::Menu>          m_menu;
    std::unique_ptr<Gtk::MessageDialog> m_confirm;
    // The key review: the node, and the new key it shows, which is what its
    // answer is about.
    std::unique_ptr<Gtk::MessageDialog> m_review;
    uint32_t                            m_reviewId = 0;
    corehost::PublicKey                 m_reviewKey{};
    std::string                         m_reviewText;   // as shown
    // The traceroute's: not modal, so the window can be used while it waits.
    // The token of the traceroute it shows; 0 once closed.
    std::unique_ptr<Gtk::MessageDialog> m_trace;
    uint32_t                            m_traceToken = 0;
    sigc::connection                    m_ageTimer;
    sigc::signal<void, const std::string &, bool> m_signalNote;
    sigc::signal<void, uint32_t, const std::string &> m_signalLineOfSight;
    sigc::signal<void, uint32_t, const std::string &> m_signalLocate;
};
