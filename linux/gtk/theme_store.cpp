// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's theme, on the core thread (core_thread.h): the theme the
// settings name, resolved as the LVGL apps' applyUiThemePalette()
// (src/ui/02_theme_alerts.inc) resolves it, but without putting the result back
// into the settings.
#include <Arduino.h>

#include "config_io.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "ui_theme_presets.h"

namespace {

using corehost::ThemeChanged;

bool         s_sent = false;
ThemeChanged s_told;

ThemeChanged current() {
    ThemeChanged t;
    uint8_t theme = s_cfg.uiTheme;
    // A custom theme selected from a slot since emptied falls back to Camillia.
    const UiCustomTheme *custom = uiThemeIsCustom(theme) ? uiCustomThemeGet(uiThemeCustomSlot(theme)) : nullptr;
    if (custom) {
        t.bgMain = custom->bgMain;
        t.panelBg = custom->panelBg;
        t.panelAlt = custom->panelAlt;
        t.accent = custom->accent;
        t.light = custom->mode == UI_MODE_LIGHT;
        return t;
    }
    if (uiThemeIsCustom(theme)) theme = UI_THEME_CAMELLIA;
    else if (theme >= UI_THEME_COUNT) theme = UI_THEME_COUNT - 1;
    const uint8_t mode = !uiThemeForcesDark(theme) && s_cfg.uiMode == UI_MODE_LIGHT ? UI_MODE_LIGHT : UI_MODE_DARK;
    const UiThemePresetLite *preset = &kUiThemePresets[0];
    for (const UiThemePresetLite &p : kUiThemePresets) {
        if (p.theme == theme && p.mode == mode) {
            preset = &p;
            break;
        }
    }
    t.bgMain = preset->bgMain;
    t.panelBg = preset->panelBg;
    t.panelAlt = preset->panelAlt;
    t.accent = preset->accent;
    t.light = preset->mode == UI_MODE_LIGHT;
    return t;
}

}  // namespace

void themestore::service() {
    const ThemeChanged t = current();
    if (s_sent && t == s_told) return;
    s_told = t;
    s_sent = true;
    corehost::push(ThemeChanged(t));
}
