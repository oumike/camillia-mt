// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Process-level hooks for the CardputerZero app (app/main_linux.cpp).
// czeroSetArgv, czeroRestart, czeroLockInstance and czeroInstallMenuEntry are
// in app/czero_process.cpp.

// Kept so esp_restart() can exec the same binary with the same arguments.
void czeroSetArgv(int argc, char **argv);
// Leave the app cleanly (persist, release the radio, exit). Never returns.
[[noreturn]] void czeroExit(int code);
// Re-exec this binary: ESP.restart() on a device with no reset line.
[[noreturn]] void czeroRestart();
// Take the one-instance lock in the data directory, held until the process
// ends. False if another Camillia holds it.
bool czeroLockInstance();
// The desktop menu entry, which starts camillia-gtk, in a Radio submenu. The
// store allows no files in /usr/share/applications, so the package keeps it,
// the submenu's menu-merge file and its directory entry in /usr/share/camillia/
// and each start copies them under ${XDG_DATA_HOME:-~/.local/share} and
// ${XDG_CONFIG_HOME:-~/.config}/menus/applications-merged.
void czeroInstallMenuEntry();
