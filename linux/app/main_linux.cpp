// SPDX-License-Identifier: GPL-3.0-or-later
// Entry point for Camillia on the CardputerZero: the firmware's own setup()
// and loop() (src/main_lvgl.cpp) as a launcher app. SIGINT/SIGTERM -- the
// launcher's Home long-press, or systemd -- persist state and leave. Started
// from the desktop (a Wayland or X display), it runs in a window instead of on
// the LCD; see czero_window.h.
#include <Arduino.h>

#include <signal.h>
#include <unistd.h>

#include <atomic>

#include "czero_app.h"
#include "czero_paths.h"
#include "czero_system.h"
#include "czero_window.h"

void setup();
void loop();
void linuxAppFlushBeforeExit();

static std::atomic<int> s_signal{0};

static void onSignal(int sig) {
    // A second signal while the first is being handled means "now".
    if (s_signal.exchange(sig) != 0) _exit(128 + sig);
}

void czeroExit(int code) {
    linuxAppFlushBeforeExit();
    // The launcher comes back to whatever the backlight was left at, which
    // may be off (asleep) or the lock screen's dim level.
    czeroSystemRestoreBacklight();
    fflush(stdout);
    fflush(stderr);
    // Not exit(): worker threads are still running, and static destructors
    // would pull objects out from under them.
    _exit(code);
}

int main(int argc, char **argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    czeroSetArgv(argc, argv);
    czeroMkdirs(czeroDataDir());

    struct sigaction sa = {};
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
    signal(SIGPIPE, SIG_IGN);

    printf("[app] Camillia for CardputerZero, data in %s\n", czeroDataDir().c_str());
    if (!czeroLockInstance()) {
        printf("[app] already running\n");
        return 0;
    }
    czeroInstallMenuEntry();
    if (czeroWindowed()) {
        if (!czeroWindowOpen()) return 1;
    } else if (access("/dev/fb_lcd", R_OK | W_OK) != 0 && access("/dev/fb0", R_OK | W_OK) != 0) {
        // LovyanGFX's Panel_fb falls back to scanning sysfs, and crashes, when
        // the framebuffer it was given cannot be opened.
        fprintf(stderr, "[app] no usable framebuffer (/dev/fb_lcd, /dev/fb0)\n");
        return 1;
    }
    setup();
    for (;;) {
        loop();
        if (const int sig = s_signal.load()) {
            printf("[app] signal %d, saving and exiting\n", sig);
            czeroExit(0);
        }
        if (czeroWindowClosed()) {
            printf("[app] window closed, saving and exiting\n");
            czeroExit(0);
        }
    }
}
