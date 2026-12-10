// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// camillia-gtk's New Conversation: a node to message, picked from those heard
// as the LVGL DM screen's New DM (src/ui/21_dm.inc) picks one, and searched as
// Nodes is. The window starts the conversation, or opens the one there is.
#include <gtkmm/cssprovider.h>
#include <gtkmm/dialog.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/searchentry.h>
#include <gtkmm/separator.h>
#include <gtkmm/stack.h>
#include <gtkmm/window.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core_host.h"

class PickRow;

class NodePicker : public Gtk::Dialog {
public:
    explicit NodePicker(Gtk::Window &parent);
    ~NodePicker() override;

    // The nodes, as the core sends them. Listed once, as the LVGL picker takes
    // a snapshot, so the rows hold still while one is picked; a picker opened
    // before the core's first list is filled by that list.
    void setNodes(const std::vector<corehost::NodeInfo> &nodes);
    // The node picked; 0 for none.
    uint32_t selectedId();

private:
    bool matches(const PickRow &row) const;
    PickRow *firstMatch();
    void onSearch();
    // The first match, at the top of the list.
    void selectFirst();
    void updateEmpty();
    Glib::RefPtr<Gtk::CssProvider> chipCss(const std::string &color);

    std::string m_query;   // the search, casefolded and trimmed
    bool        m_listed = false;
    // A chip's colour, by colour: a few among all the rows.
    std::map<std::string, Glib::RefPtr<Gtk::CssProvider>> m_chipCss;
    Gtk::SearchEntry    m_search;
    Gtk::Separator      m_separator{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Stack          m_stack;   // the list, or why it is empty
    Gtk::ScrolledWindow m_scroll;
    Gtk::ListBox        m_list;
    Gtk::Label          m_empty;
    // The list's rows, owned here as the window's sidebar's are.
    std::vector<std::unique_ptr<PickRow>> m_rows;
};
