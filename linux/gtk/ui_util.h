// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// What camillia-gtk's widgets share: names, colours, dates, links, the style
// sheet.
#include <glibmm/ustring.h>
#include <gtkmm/listbox.h>
#include <gtkmm/searchentry.h>
#include <gtkmm/widget.h>
#include <time.h>

#include <cstdint>
#include <string>
#include <vector>

#include "core_host.h"

namespace ui {

// Names and texts come off the air as they were sent; GTK takes only valid
// UTF-8.
Glib::ustring validUtf8(const std::string &s);
// "!1a2b3c4d", the way Meshtastic writes a node number.
std::string nodeIdText(uint32_t id);
// What to call a node: the long name it gave, else the name a message was
// filed under, else its short name, else its number.
std::string displayName(const corehost::NodeName &n, const std::string &label = {});
// What a node's chip says: its short name, else the one its messages were
// filed under, else the last four digits of its number, which is the short
// name Meshtastic gives a node that has not set one.
std::string chipText(const corehost::NodeName &n, const std::string &label = {});
// Whether the widget's theme is a dark one (light text).
bool darkTheme(Gtk::Widget &w);
// The colour of a node's name, "#rrggbb": the same for the node every time and
// readable on the theme's background.
std::string nameColor(uint32_t id, bool dark);
// An ignored node's chip: GNOME's mid grey, which white reads on.
constexpr char kIgnoredColor[] = "#77767b";
// A wall-clock time as far as the core trusts it: anything earlier was taken
// before the clock was set.
bool validTime(uint32_t epoch);
bool sameDay(time_t a, time_t b);
// "Today", "Yesterday" or the date, for the local day `when` falls on.
std::string dayText(time_t when);
// The date and the core's clock, "Tuesday 3 June 2025, 14:32", for a tooltip.
std::string fullTime(time_t when, const std::string &clock);
// A web link in a text: its bytes, [start, end), and the address it opens.
struct Link {
    size_t      start = 0;
    size_t      end = 0;
    std::string href;
};
std::vector<Link> findLinks(const std::string &text);
// Text as Pango markup, with its web links (findLinks) made links.
Glib::ustring linkify(const Glib::ustring &text);
// The first `maxChars` characters of a text on one line, "…" when cut.
Glib::ustring preview(const Glib::ustring &text, size_t maxChars);
// A whole number, with a true minus sign.
std::string number(int v);
// "21°C". The weather server says "C" or "F" (tools/weather-proxy), which the
// LVGL screens, with no degree sign in their fonts, show as it is.
std::string degrees(int v, const std::string &unit);
// The point of the compass the wind comes from: the LVGL Weather screen's
// weatherCompass().
const char *compass(int deg);
// The theme's icon for a WMO weather code, at night where the theme has one
// for it; empty when it has none.
Glib::ustring weatherIcon(int code, bool day);
// The app's style sheet, for every window.
void loadCss();
// Camillia's theme over the desktop's, for every window, from now on.
void applyTheme(const corehost::ThemeChanged &t);
// A list box's header function: a line between rows, as Preferences has.
void rowSeparators(Gtk::ListBoxRow *row, Gtk::ListBoxRow *before);
// Typing in a list searches it: a key pressed in the list, given to its search
// box, moves the focus there and is taken when it changed the search.
bool typeIntoSearch(Gtk::SearchEntry &search, GdkEventKey *e);

// A list of settings rows, as Preferences and the dialogs have: the rows take
// no focus, their controls do. GTK 3's list box hands Tab and Shift+Tab to the
// next row, which cannot take it, and so keeps the focus where it was; this
// hands it on to the next row's control instead, and out of the list after the
// last.
class FormList : public Gtk::ListBox {
protected:
    bool on_focus(Gtk::DirectionType direction) override;
};

}  // namespace ui
