// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui_util.h"

#include <gdkmm/screen.h>
#include <glib.h>
#include <glibmm/markup.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/listboxrow.h>
#include <gtkmm/settings.h>
#include <gtkmm/separator.h>
#include <gtkmm/stylecontext.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <iterator>
#include <vector>

namespace {

// The theme's own colours wherever there is one, so the app follows a light or
// dark desktop; a fixed red only for errors, which themes do not all name.
constexpr char kCss[] = R"css(
@define-color cam_error #e01b24;

.cam-dim { color: alpha(@theme_fg_color, 0.55); }
/* On a selected row, dimmed from the row's own text colour, not the window's. */
row:selected .cam-dim, row:selected .cam-hash { color: alpha(@theme_selected_fg_color, 0.7); }

/* Adwaita's 100px a view button would hold the window wider than a narrow
   window's conversations button needs. */
stackswitcher button.text-button { min-width: 0; padding-left: 14px; padding-right: 14px; }

/* Squircle-like buttons. GTK 3 draws only circular corners, so a generous
   radius is as close as it gets. Not the window's own buttons, a table's
   column headers, or a spin button's arrows, which are drawn as one piece. */
button:not(.titlebutton) { border-radius: 10px; }
treeview.view header button, spinbutton button { border-radius: 0; }
spinbutton:not(.vertical) button:last-child { border-top-right-radius: 5px; border-bottom-right-radius: 5px; }

/* The narrow window's conversations button, as wide as the icons beside it. */
.cam-hash-button { min-width: 0; padding-left: 0; padding-right: 0; font-weight: bold; }

/* The sidebar. */
.cam-sidebar list { background-color: transparent; }
.cam-section { font-size: smaller; font-weight: bold; color: alpha(@theme_fg_color, 0.55);
               padding: 10px 12px 4px 12px; }
.cam-conv-row { padding: 6px 12px; }
.cam-hash { color: alpha(@theme_fg_color, 0.55); min-width: 30px; }
.cam-chip { color: #ffffff; font-size: smaller; font-weight: bold; border-radius: 4px;
            padding: 1px 3px; min-width: 24px; }
.cam-badge { background-color: @theme_selected_bg_color; color: @theme_selected_fg_color;
             border-radius: 9px; padding: 0 6px; min-width: 8px; font-size: smaller;
             font-weight: bold; }
.cam-badge.cam-muted { background-color: alpha(@theme_fg_color, 0.3); color: @theme_bg_color; }

/* Boot. */
.cam-boot-title { font-size: larger; font-weight: bold; }

/* Messages, on the theme's text background throughout. */
.cam-chat { background-color: @theme_base_color; }
.cam-chat list { background-color: transparent; }
.cam-msg { margin: 6px 12px 0 12px; }
.cam-msg.cam-grouped { margin-top: 2px; }
.cam-bubble { border-radius: 12px; padding: 6px 10px 4px 10px;
              background-color: mix(@theme_base_color, @theme_fg_color, 0.07); }
.cam-bubble.cam-mine { background-color: mix(@theme_base_color, @theme_selected_bg_color, 0.25); }
.cam-bubble.cam-mecp-0 { border-left: 4px solid #e01b24; }
.cam-bubble.cam-mecp-1 { border-left: 4px solid #ff7800; }
.cam-bubble.cam-mecp-2 { border-left: 4px solid #f5c211; }
.cam-bubble.cam-mecp-3 { border-left: 4px solid #3584e4; }
.cam-sender { font-size: smaller; }
.cam-quote { font-size: smaller; color: alpha(@theme_fg_color, 0.7);
             border-left: 3px solid alpha(@theme_fg_color, 0.3); padding-left: 6px;
             margin: 2px 0 2px 0; }
.cam-meta { font-size: smaller; color: alpha(@theme_fg_color, 0.55); }
.cam-meta.cam-error { color: @cam_error; }
.cam-reaction { font-size: smaller; border-radius: 10px; padding: 0 6px; margin: 2px 4px 2px 0;
                background-color: alpha(@theme_fg_color, 0.08); }
.cam-reaction.cam-mine { background-color: alpha(@theme_selected_bg_color, 0.35); }
.cam-day { font-size: smaller; font-weight: bold; color: alpha(@theme_fg_color, 0.55);
           margin: 14px 0 2px 0; }
.cam-divider { margin: 10px 12px 0 12px; }
.cam-divider label { font-size: smaller; font-weight: bold; color: @theme_selected_bg_color; }
.cam-divider separator { background-color: @theme_selected_bg_color; min-height: 1px; }
.cam-notice { font-size: smaller; color: alpha(@theme_fg_color, 0.55); margin: 6px 24px 0 24px; }
.cam-notice.cam-alert { color: @cam_error; }

/* The composer. */
.cam-replybar { padding: 4px 6px 4px 10px; border-left: 3px solid @theme_selected_bg_color;
                background-color: alpha(@theme_selected_bg_color, 0.1); }
.cam-composer { padding: 6px; }
.cam-counter { font-size: smaller; color: alpha(@theme_fg_color, 0.55); }
.cam-counter.cam-over { color: @cam_error; font-weight: bold; }

/* Nodes. */
.cam-nodes-bar { padding: 6px; }
.cam-node-pane { padding: 18px; }
.cam-chip.cam-chip-large { font-size: larger; border-radius: 6px; padding: 2px 6px; }
.cam-node-name { font-size: larger; font-weight: bold; }
.cam-field-section { font-size: smaller; font-weight: bold; color: alpha(@theme_fg_color, 0.55);
                     margin-top: 10px; }
.cam-field-key { color: alpha(@theme_fg_color, 0.55); }
.cam-field-alert { color: @cam_error; font-weight: bold; }

/* New Conversation. */
.cam-pick-search { margin: 6px; }
.cam-pick-row { padding: 6px 12px; }
.cam-pick-empty { background-color: @theme_base_color; padding: 0 24px; }

/* Preferences. */
.cam-pref-page { padding: 18px 24px 24px 24px; }
.cam-pref-group { font-weight: bold; margin: 18px 0 6px 0; }
.cam-pref-group.cam-first { margin-top: 0; }
.cam-pref-row { padding: 8px 12px; }
.cam-pref-subtitle { font-size: smaller; color: alpha(@theme_fg_color, 0.55); }
.cam-pref-error { font-size: smaller; color: @cam_error; }

/* Beacons. */
.cam-beacon-own { padding: 12px 18px; }
.cam-beacon { padding: 10px 18px; }
.cam-beacon-name { font-weight: bold; }
.cam-beacon-empty { padding: 24px; }
.cam-beacon-empty-title { font-size: larger; font-weight: bold; }

/* Weather. */
.cam-weather-page { padding: 18px 24px; }
.cam-weather-temp { font-size: 3em; }
.cam-weather-sky { font-size: larger; }
.cam-weather-issue { color: @cam_error; font-weight: bold; }
.cam-weather-empty { padding: 24px; }
.cam-weather-empty-title { font-size: larger; font-weight: bold; }

/* Line of Sight. */
.cam-los-page { padding: 18px 24px; }
.cam-los-verdict { font-size: larger; font-weight: bold; }
.cam-los-empty { padding: 24px; }
.cam-los-empty-title { font-size: larger; font-weight: bold; }

/* MQTT Monitor. */
.cam-mqtt-empty { padding: 24px; }
.cam-mqtt-empty-title { font-size: larger; font-weight: bold; }
.cam-mqtt-status { padding: 6px 12px; }
.cam-mqtt-issue { color: @cam_error; font-weight: bold; }
.cam-mqtt-dialog { padding: 18px 24px; }

/* Discovery. */
.cam-disc-page { padding: 12px 18px 18px 18px; }
.cam-disc-group { font-weight: bold; margin: 12px 0 6px 0; }
.cam-disc-group.cam-first { margin-top: 0; }
.cam-disc-row { padding: 6px 12px; }
.cam-disc-status { padding: 6px 12px; }
.cam-disc-dialog { padding: 18px 24px; }
.cam-disc-preset { padding: 6px 12px; }

/* MECP. */
.cam-mecp-dialog { padding: 18px 24px; }

/* Community presets. */
.cam-community-dialog { padding: 18px 24px; }
.cam-community-row { padding: 6px 12px; }

/* Live feed: the LVGL screen's dark canvas, whatever the theme, each line on
   it in its kind's colours (LiveFeedWindow sets those). */
.cam-live { background-color: #0f2a5c; }
.cam-live row.cam-live-row { padding: 1px 4px 0 4px; background-color: transparent; }
.cam-live-line { padding: 2px 6px; border-radius: 3px; }
.cam-live-empty { padding: 24px; }
.cam-live-empty-title { color: #d9e8ff; font-size: larger; font-weight: bold; }
.cam-live-empty-text { color: #a7c7ff; }

/* Charts: the LVGL screens' dark canvas too, under the chart (ChartWindow
   draws it) and its numbers. */
.cam-chart { background-color: #0e285b; }
.cam-chart label { color: #d9e8ff; }
.cam-chart label.cam-chart-head { color: #a7c7ff; }

/* Remote Admin: the device's terminal, its dark panel whatever the theme and
   each line in its kind's colour (AdminWindow tags them). */
.cam-admin-page { padding: 6px; }
.cam-admin-log, .cam-admin-entry, .cam-admin-help { font-family: monospace; }
.cam-admin-log text { background-color: #0a0a18; color: #e8e8e8; }
.cam-admin-log text selection { background-color: #34558b; color: #ffffff; }
.cam-admin-help-panel { padding: 6px 6px 6px 0; }
.cam-admin-help-title { font-weight: bold; }
.cam-admin-help { font-size: smaller; }

/* Home: the LVGL dashboard in the theme's colours, as the themed one takes
   them, its node name in the accent; the charts on the LVGL screens' dark
   canvas (HomeView draws them). */
.cam-home { padding: 12px 18px 18px 18px; }
.cam-home-band { font-size: smaller; }
.cam-home-good { color: #2ec27e; }
.cam-home-bad { color: @cam_error; }
.cam-home-wordmark { font-size: 1.6em; font-weight: bold; }
.cam-home-name, .cam-home-sky { font-size: 1.25em; font-weight: bold; }
.cam-home-name { color: mix(@theme_selected_bg_color, @theme_fg_color, 0.35); }
.cam-home-big { font-size: 3em; }
.cam-home-detail { font-size: smaller; }
.cam-home-wx { border-left: 1px solid alpha(@theme_fg_color, 0.2); padding-left: 12px; }
.cam-home-card { border-radius: 8px; padding: 8px 10px; background-image: none; box-shadow: none;
                 text-shadow: none; -gtk-icon-shadow: none;
                 border: 1px solid alpha(@theme_fg_color, 0.12);
                 background-color: mix(@theme_base_color, @theme_fg_color, 0.04); }
button.cam-home-card:hover { background-color: mix(@theme_base_color, @theme_fg_color, 0.09); }
button.cam-home-card:active { background-color: mix(@theme_base_color, @theme_fg_color, 0.14); }
.cam-home-heading { font-size: smaller; font-weight: bold; color: alpha(@theme_fg_color, 0.55); }
.cam-home-value { font-size: smaller; }
.cam-home-card list { background-color: transparent; }
.cam-home-card row { padding: 3px 0; }
)css";

bool startsWithNoCase(const std::string &s, size_t at, const char *prefix) {
    const size_t n = strlen(prefix);
    return s.size() - at >= n && g_ascii_strncasecmp(s.c_str() + at, prefix, n) == 0;
}

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

std::string escape(const std::string &s) {
    return Glib::Markup::escape_text(s).raw();
}

}  // namespace

Glib::ustring ui::validUtf8(const std::string &s) {
    if (g_utf8_validate(s.data(), (gssize)s.size(), nullptr)) return s;
    gchar *fixed = g_utf8_make_valid(s.data(), (gssize)s.size());
    Glib::ustring out(fixed);
    g_free(fixed);
    return out;
}

std::string ui::nodeIdText(uint32_t id) {
    char buf[12];
    snprintf(buf, sizeof buf, "!%08x", (unsigned)id);
    return buf;
}

std::string ui::displayName(const corehost::NodeName &n, const std::string &label) {
    if (!n.longName.empty()) return n.longName;
    if (!label.empty()) return label;
    if (!n.shortName.empty()) return n.shortName;
    return nodeIdText(n.id);
}

std::string ui::chipText(const corehost::NodeName &n, const std::string &label) {
    if (!n.shortName.empty()) return n.shortName;
    if (!label.empty()) return label;
    char buf[8];
    snprintf(buf, sizeof buf, "%04x", (unsigned)(n.id & 0xffff));
    return buf;
}

bool ui::darkTheme(Gtk::Widget &w) {
    const Gdk::RGBA fg = w.get_style_context()->get_color(Gtk::STATE_FLAG_NORMAL);
    return 0.299 * fg.get_red() + 0.587 * fg.get_green() + 0.114 * fg.get_blue() > 0.5;
}

std::string ui::nameColor(uint32_t id, bool dark) {
    // GNOME's palette: darker shades on a light background, lighter on a dark.
    static const char *const kLight[] = {"#1c71d8", "#26a269", "#c64600", "#c01c28",
                                         "#813d9c", "#865e3c", "#0e7c86", "#b5267b"};
    static const char *const kDark[] = {"#62a0ea", "#57e389", "#ffa348", "#f66151",
                                        "#c061cb", "#cdab8f", "#5bc8c4", "#f88fd0"};
    const uint32_t slot = (id * 2654435761u) >> 29;   // Knuth's multiplicative hash, 3 bits
    return dark ? kDark[slot] : kLight[slot];
}

bool ui::validTime(uint32_t epoch) {
    return epoch >= 1700000000u;   // November 2023
}

bool ui::sameDay(time_t a, time_t b) {
    struct tm ta, tb;
    localtime_r(&a, &ta);
    localtime_r(&b, &tb);
    return ta.tm_year == tb.tm_year && ta.tm_yday == tb.tm_yday;
}

std::string ui::dayText(time_t when) {
    const time_t now = time(nullptr);
    if (sameDay(when, now)) return "Today";
    struct tm noon;
    localtime_r(&now, &noon);
    noon.tm_mday -= 1;
    noon.tm_hour = 12;
    noon.tm_min = noon.tm_sec = 0;
    noon.tm_isdst = -1;
    if (sameDay(when, mktime(&noon))) return "Yesterday";

    struct tm t, n;
    localtime_r(&when, &t);
    localtime_r(&now, &n);
    char buf[64];
    if (!strftime(buf, sizeof buf, t.tm_year == n.tm_year ? "%A %-d %B" : "%-d %B %Y", &t)) return {};
    return buf;
}

std::string ui::fullTime(time_t when, const std::string &clock) {
    struct tm t;
    localtime_r(&when, &t);
    char buf[64];
    if (!strftime(buf, sizeof buf, "%A %-d %B %Y", &t)) return clock;
    return clock.empty() ? std::string(buf) : std::string(buf) + ", " + clock;
}

std::vector<ui::Link> ui::findLinks(const std::string &s) {
    std::vector<Link> links;
    size_t i = 0;
    while (i < s.size()) {
        const bool wordStart = i == 0 || isSpace(s[i - 1]) || strchr("([<\"'", s[i - 1]);
        size_t scheme = 0;
        bool www = false;
        if (wordStart) {
            if (startsWithNoCase(s, i, "https://")) scheme = 8;
            else if (startsWithNoCase(s, i, "http://")) scheme = 7;
            else www = startsWithNoCase(s, i, "www.");
        }
        if (!scheme && !www) {
            i++;
            continue;
        }
        size_t end = i;
        while (end < s.size() && !isSpace(s[end]) && !strchr("<>\"", s[end])) end++;
        // Punctuation after a link ends the sentence; a ")" is the link's only
        // when the link opened one.
        while (end > i) {
            const char c = s[end - 1];
            if (strchr(".,;:!?'", c)) {
                end--;
            } else if (c == ')' && std::count(s.begin() + i, s.begin() + end, '(') <
                                       std::count(s.begin() + i, s.begin() + end, ')')) {
                end--;
            } else {
                break;
            }
        }
        if (end - i <= (www ? 4u : scheme)) {
            i++;
            continue;
        }
        const std::string url = s.substr(i, end - i);
        links.push_back({i, end, www ? "http://" + url : url});
        i = end;
    }
    return links;
}

Glib::ustring ui::linkify(const Glib::ustring &text) {
    const std::string &s = text.raw();
    std::string out;
    size_t plain = 0;   // the start of what has not been written yet
    for (const Link &l : findLinks(s)) {
        out += escape(s.substr(plain, l.start - plain));
        out += "<a href=\"" + escape(l.href) + "\">" + escape(s.substr(l.start, l.end - l.start)) + "</a>";
        plain = l.end;
    }
    out += escape(s.substr(plain));
    return out;
}

Glib::ustring ui::preview(const Glib::ustring &text, size_t maxChars) {
    Glib::ustring out;
    bool space = false;
    for (gunichar c : text) {
        if (out.size() >= maxChars) return out + "…";
        if (g_unichar_isspace(c)) {
            space = !out.empty();
            continue;
        }
        if (space) out += ' ';
        space = false;
        out += c;
    }
    return out;
}

void ui::loadCss() {
    auto css = Gtk::CssProvider::create();
    css->signal_parsing_error().connect(
        [](const Glib::RefPtr<const Gtk::CssSection> &section, const Glib::Error &err) {
            fprintf(stderr, "[gtk] style sheet, line %u: %s\n",
                    section ? section->get_start_line() + 1 : 0, err.what().c_str());
        });
    try {
        css->load_from_data(kCss);
    } catch (const Glib::Error &err) {
        fprintf(stderr, "[gtk] style sheet: %s\n", err.what().c_str());
    }
    Gtk::StyleContext::add_provider_for_screen(Gdk::Screen::get_default(), css,
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

namespace {

uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// src/ui/02_theme_alerts.inc's: t/255 of the way from c1 to c2, in rgb565.
uint16_t blend565(uint16_t c1, uint16_t c2, uint8_t t) {
    const int r1 = (c1 >> 11) & 0x1F, g1 = (c1 >> 5) & 0x3F, b1 = c1 & 0x1F;
    const int r2 = (c2 >> 11) & 0x1F, g2 = (c2 >> 5) & 0x3F, b2 = c2 & 0x1F;
    const int r = r1 + ((r2 - r1) * t) / 255;
    const int g = g1 + ((g2 - g1) * t) / 255;
    const int b = b1 + ((b2 - b1) * t) / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

std::string cssColor(uint16_t c) {
    char buf[8];
    snprintf(buf, sizeof(buf), "#%02x%02x%02x", (((c >> 11) & 0x1F) * 255 + 15) / 31,
             (((c >> 5) & 0x3F) * 255 + 31) / 63, ((c & 0x1F) * 255 + 15) / 31);
    return buf;
}

// The widgets GTK's themes draw in colours of their own, which naming the
// theme's colours does not reach. @-names are filled in by applyTheme().
constexpr char kThemeCss[] = R"css(
@define-color theme_bg_color @BG;
@define-color theme_fg_color @FG;
@define-color theme_base_color @BASE;
@define-color theme_text_color @FG;
@define-color theme_selected_bg_color @ACCENT;
@define-color theme_selected_fg_color @ONACCENT;
@define-color theme_unfocused_bg_color @BG;
@define-color theme_unfocused_fg_color @FG;
@define-color theme_unfocused_base_color @BASE;
@define-color theme_unfocused_text_color @FG;
@define-color theme_unfocused_selected_bg_color @ACCENT;
@define-color theme_unfocused_selected_fg_color @ONACCENT;
@define-color insensitive_bg_color @BG;
@define-color insensitive_fg_color @DIM;
@define-color insensitive_base_color @BASE;
@define-color borders @DIVIDER;
@define-color unfocused_borders @DIVIDER;
@define-color warning_color @WARN;
@define-color error_color @BAD;
@define-color success_color @GOOD;

window, .background { background-color: @BG; color: @FG; }
label:disabled, label:backdrop:disabled { color: @DIM; }
*:link, button:link, button:visited { color: @ACCENT; }
separator, paned > separator { background-color: @DIVIDER; background-image: none; }
.sidebar { background-color: @BG; border-color: @DIVIDER; }
.view, iconview, textview text, list, treeview.view { background-color: @BASE; color: @FG; }
.view:selected, treeview.view:selected, row:selected, row:selected:hover, row:selected:focus,
flowboxchild:selected { background-color: @ACCENT; color: @ONACCENT; }
row.activatable:hover, treeview.view:hover { background-color: @HOVERBASE; }
treeview.view header button { background-color: @ALT; color: @DIM; border-color: @DIVIDER; }
selection, *:selected selection, entry selection, textview text selection, label selection {
    background-color: @ACCENT; color: @ONACCENT; }
frame > border, .frame, scrolledwindow.frame, list.frame { border-color: @DIVIDER; }

headerbar, .titlebar:not(headerbar) {
    background-image: none; background-color: @STATUSTOP; color: @FG; border-color: @DIVIDER;
    box-shadow: none; }
headerbar:backdrop, .titlebar:backdrop { background-color: @STATUSTOP; color: @DIM; }
headerbar .title { color: @FG; }
headerbar .subtitle { color: @DIM; }

button, headerbar button, combobox button, spinbutton button, stackswitcher button {
    background-image: none; background-color: @ALT; color: @FG; border: 1px solid @DIVIDER;
    box-shadow: none; text-shadow: none; -gtk-icon-shadow: none; }
button:hover { background-color: @HOVER; }
.cam-slide-over { background-color: @BG; border-left: 1px solid @DIVIDER;
    box-shadow: -6px 0 12px alpha(black, 0.35); }
button:active, button:checked { background-color: @SELECT; color: @FG; }
button:disabled { background-color: @BG; color: @DIM; }
button:disabled label { color: @DIM; }
button.flat, headerbar button.titlebutton, modelbutton.flat, button.image-button.flat {
    background-color: transparent; border-color: transparent; }
button.flat:hover { background-color: @ALT; }
button.suggested-action, stackswitcher button:checked {
    background-color: @ACCENT; color: @ONACCENT; border-color: @ACCENT; }
button.suggested-action:hover { background-color: @ACCENTHOVER; }
button.suggested-action label, stackswitcher button:checked label { color: @ONACCENT; }
button.destructive-action { background-color: @BAD; color: #ffffff; border-color: @BAD; }
button.destructive-action label { color: #ffffff; }
button.suggested-action:disabled, button.destructive-action:disabled {
    background-color: @ALT; border-color: @DIVIDER; }
button.suggested-action:disabled label, button.destructive-action:disabled label { color: @DIM; }

entry, spinbutton:not(.vertical), combobox entry {
    background-image: none; background-color: @INPUT; color: @FG; border-color: @DIVIDER;
    box-shadow: none; caret-color: @ACCENT; }
entry:focus, spinbutton:focus { border-color: @ACCENT; box-shadow: inset 0 0 0 1px @ACCENT; }
entry:disabled { background-color: @BG; color: @DIM; }
entry image { color: @DIM; }

popover, popover.background, menu, .menu, .context-menu {
    background-color: @BASE; color: @FG; border-color: @DIVIDER; }
popover modelbutton, menuitem { color: @FG; }
modelbutton:hover, menuitem:hover { background-color: @ACCENT; color: @ONACCENT; }
modelbutton:disabled, menuitem:disabled { color: @DIM; }
tooltip, tooltip.background { background-color: @STRONG; color: @FG; border-color: @DIVIDER; }
tooltip label { color: @FG; }

scrollbar { background-color: transparent; border-color: transparent; }
scrollbar slider { background-color: alpha(@FG, 0.35); border-color: transparent; }
scrollbar slider:hover { background-color: alpha(@FG, 0.55); }
scrollbar slider:active { background-color: @ACCENT; }

switch { background-image: none; background-color: @ALT; border-color: @DIVIDER; color: @FG; }
switch:checked { background-color: @ACCENT; border-color: @ACCENT; color: @ONACCENT; }
switch slider { background-image: none; background-color: @BASE; border-color: @DIVIDER; box-shadow: none; }
check, radio { background-image: none; background-color: @INPUT; border: 1px solid @DIVIDER; color: @FG;
               box-shadow: none; }
check:checked, radio:checked, check:indeterminate, radio:indeterminate {
    background-color: @ACCENT; border-color: @ACCENT; color: @ONACCENT; }
scale trough, progressbar trough, levelbar trough { background-image: none; background-color: @ALT;
                                                    border-color: @DIVIDER; }
scale highlight, progressbar progress, levelbar block.filled {
    background-image: none; background-color: @ACCENT; border-color: @ACCENT; }
scale slider { background-image: none; background-color: @BASE; border-color: @DIVIDER; }
spinner { color: @ACCENT; }

notebook > header { background-color: @BG; border-color: @DIVIDER; }
notebook > header tab { color: @DIM; }
notebook > header tab:checked { color: @FG; box-shadow: inset 0 -3px @ACCENT; }
notebook > stack:not(:only-child) { background-color: @BASE; }
)css";

Glib::RefPtr<Gtk::CssProvider> s_themeCss;

}  // namespace

void ui::applyTheme(const corehost::ThemeChanged &t) {
    const bool light = t.light;
    const uint16_t textMain = light ? rgb565(0x1E, 0x24, 0x2C) : rgb565(0xF3, 0xF6, 0xFA);
    const uint16_t textDim = light ? rgb565(0x5E, 0x68, 0x76) : rgb565(0xB7, 0xC0, 0xCC);
    const uint16_t textOnAccent = light ? rgb565(0xFF, 0xFF, 0xFF) : rgb565(0x08, 0x0D, 0x14);
    // Longest names first, so that none is taken for the start of another.
    const std::vector<std::pair<std::string, uint16_t>> colors = {
        {"@ACCENTHOVER", blend565(t.accent, textMain, 40)},
        {"@HOVERBASE", blend565(t.panelBg, t.accent, light ? 20 : 26)},
        {"@STATUSTOP", blend565(t.bgMain, t.panelBg, light ? 128 : 96)},
        {"@ONACCENT", textOnAccent},
        {"@DIVIDER", blend565(t.panelAlt, t.bgMain, light ? 135 : 150)},
        {"@ACCENT", t.accent},
        {"@SELECT", blend565(t.panelAlt, t.accent, light ? 36 : 44)},
        {"@STRONG", blend565(t.panelAlt, t.accent, light ? 36 : 48)},
        {"@HOVER", blend565(t.panelAlt, t.accent, light ? 22 : 28)},
        {"@INPUT", t.panelAlt},
        {"@BASE", t.panelBg},
        {"@GOOD", rgb565(0x3A, 0xC7, 0x62)},
        {"@WARN", rgb565(0xF2, 0xB5, 0x2E)},
        {"@ALT", t.panelAlt},
        {"@BAD", rgb565(0xE0, 0x4F, 0x4F)},
        {"@DIM", textDim},
        {"@BG", t.bgMain},
        {"@FG", textMain},
    };
    std::string css = kThemeCss;
    for (const auto &[name, color] : colors) {
        const std::string value = cssColor(color);
        for (size_t at = css.find(name); at != std::string::npos; at = css.find(name, at + value.size())) {
            css.replace(at, name.size(), value);
        }
    }
    // What the rules above miss is then at least the theme's own dark or
    // light.
    Gtk::Settings::get_default()->property_gtk_application_prefer_dark_theme() = !light;
    if (!s_themeCss) {
        s_themeCss = Gtk::CssProvider::create();
        s_themeCss->signal_parsing_error().connect(
            [](const Glib::RefPtr<const Gtk::CssSection> &section, const Glib::Error &err) {
                fprintf(stderr, "[gtk] theme style sheet, line %u: %s\n",
                        section ? section->get_start_line() + 1 : 0, err.what().c_str());
            });
        // Under the app's own style sheet, which uses the colours named here.
        Gtk::StyleContext::add_provider_for_screen(Gdk::Screen::get_default(), s_themeCss,
                                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION - 1);
    }
    try {
        s_themeCss->load_from_data(css);
    } catch (const Glib::Error &err) {
        fprintf(stderr, "[gtk] theme style sheet: %s\n", err.what().c_str());
    }
}

bool ui::FormList::on_focus(Gtk::DirectionType direction) {
    const auto into = [direction](Gtk::Widget *row) {
        auto *bin = dynamic_cast<Gtk::Bin *>(row);
        Gtk::Widget *content = bin ? bin->get_child() : nullptr;
        return content && row->is_visible() && row->is_sensitive() && content->child_focus(direction);
    };
    const std::vector<Gtk::Widget *> rows = get_children();
    const auto at = std::find(rows.begin(), rows.end(), get_focus_child());
    if (at != rows.end() && into(*at)) return true;   // on to the row's next control
    if (direction == Gtk::DIR_LEFT || direction == Gtk::DIR_RIGHT) return false;
    if (direction == Gtk::DIR_TAB_FORWARD || direction == Gtk::DIR_DOWN) {
        return std::any_of(at == rows.end() ? rows.begin() : at + 1, rows.end(), into);
    }
    return std::any_of(std::make_reverse_iterator(at), rows.rend(), into);
}

void ui::rowSeparators(Gtk::ListBoxRow *row, Gtk::ListBoxRow *before) {
    if (!before) {
        if (row->get_header()) gtk_list_box_row_set_header(row->gobj(), nullptr);
        return;
    }
    if (row->get_header()) return;
    auto *line = Gtk::manage(new Gtk::Separator(Gtk::ORIENTATION_HORIZONTAL));
    line->show();
    row->set_header(*line);
}

// Shift+F10 is the list's: gtk_search_entry_handle_event() keeps back the Menu
// key but not the other key for a context menu, and the box would open its own.
bool ui::typeIntoSearch(Gtk::SearchEntry &search, GdkEventKey *e) {
    const guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    if (e->keyval == GDK_KEY_F10 && mods == GDK_SHIFT_MASK) return false;
    if (!search.handle_event(e)) return false;
    search.grab_focus_without_selecting();
    return true;
}

std::string ui::number(int v) {
    return v < 0 ? "\u2212" + std::to_string(-(long long)v) : std::to_string(v);
}

std::string ui::degrees(int v, const std::string &unit) {
    return number(v) + (unit == "C" || unit == "F" ? "\u00b0" : "") + unit;
}

const char *ui::compass(int deg) {
    static const char *const points[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return points[(std::max(deg, 0) + 22) / 45 % 8];
}

Glib::ustring ui::weatherIcon(int code, bool day) {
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
