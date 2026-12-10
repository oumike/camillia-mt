// SPDX-License-Identifier: GPL-3.0-or-later
// Entry point for camillia-gtk, Camillia as a GTK desktop app on the
// CardputerZero (issue #180): the mesh core on a thread of its own
// (core_host.h) behind a GTK window. It keeps its state where the LVGL apps
// keep theirs and takes their one-instance lock, so it runs instead of them,
// never beside them.
#include <gdk/gdk.h>
#include <glib-unix.h>
#include <gtk/gtk.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

#include <glibmm/dispatcher.h>
#include <glibmm/miscutils.h>
#include <gtkmm/application.h>
#include <gtkmm/messagedialog.h>

#include <memory>

#include "../app/czero_app.h"
#include "../app/czero_paths.h"
#include "core_host.h"
#include "main_window.h"
#include "notifier.h"
#include "ui_util.h"

namespace {

// Once the window has gone, the core has this long to save and end the process
// (corehost::quit()) before it is ended without it.
constexpr unsigned kQuitTimeoutSec = 10;

Gtk::Application *s_app = nullptr;

gboolean onUnixSignal(gpointer sig) {
    printf("[gtk] signal %d\n", GPOINTER_TO_INT(sig));
    s_app->quit();
    return G_SOURCE_CONTINUE;
}

}  // namespace

int main(int argc, char **argv) {
    // GTK would take the whole locale from the environment. The core, written
    // for the C locale the LVGL apps run in, reads and writes numbers with
    // strtod() and printf("%f"), so a decimal comma (de_DE, fr_FR, ...) would
    // garble its config files and the positions it sends. Numbers stay C, and
    // so do day and month names, which sit among English text; the rest, such
    // as sorting names, follows the environment.
    setlocale(LC_ALL, "");
    setlocale(LC_NUMERIC, "C");
    setlocale(LC_TIME, "C");
    gtk_disable_setlocale();
    setvbuf(stdout, nullptr, _IOLBF, 0);
    czeroSetArgv(argc, argv);
    czeroMkdirs(czeroDataDir());
    signal(SIGPIPE, SIG_IGN);

    printf("[gtk] Camillia (GTK) for CardputerZero, data in %s\n", czeroDataDir().c_str());
    const bool haveLock = czeroLockInstance();
    if (haveLock) czeroInstallMenuEntry();

    // GTK 3 takes the Wayland app_id and the X11 WM_CLASS from the program
    // name, and the desktop's taskbar finds a window's icon by matching it to
    // a menu entry: ours is camillia.desktop.
    Glib::set_prgname("camillia");
    // NON_UNIQUE: the lock above is what keeps Camillia to one instance, the
    // LVGL apps included, and it needs no D-Bus session bus.
    Glib::set_application_name("Camillia");   // what notifications come from
    auto app = Gtk::Application::create("io.github.oumike.camillia", Gio::APPLICATION_NON_UNIQUE);
    s_app = app.get();
    for (int sig : {SIGINT, SIGTERM, SIGHUP}) g_unix_signal_add(sig, onUnixSignal, GINT_TO_POINTER(sig));

    std::unique_ptr<Gtk::MessageDialog> busy;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<Glib::Dispatcher> wake;
    bool coreStarted = false;
    // A notification's Open (notifier.h).
    app->add_action_with_parameter(Notifier::kAction, Glib::VARIANT_TYPE_STRING, [&](const Glib::VariantBase &target) {
        if (!window) return;
        corehost::ConversationId conv;
        if (target.is_of_type(Glib::VARIANT_TYPE_STRING) &&
            Notifier::parseTarget(Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(target).get(), conv)) {
            window->openConversation(conv);
        } else {
            window->present();
        }
    });
    // Ctrl+Q, from the window or Preferences: as closing the window.
    app->add_action("quit", [&] {
        printf("[gtk] quit\n");
        app->quit();
    });
    // Before the session bus is flushed: a notification left behind would
    // open nothing once the app has gone.
    app->signal_shutdown().connect([&] {
        if (window) window->withdrawNotifications();
    });
    app->signal_activate().connect([&] {
        // Again: a notification clicked where it has no button.
        if (window) {
            window->present();
            return;
        }
        if (busy) return;
        if (!haveLock) {
            printf("[gtk] already running\n");
            busy = std::make_unique<Gtk::MessageDialog>("Camillia is already running", false,
                                                        Gtk::MESSAGE_INFO, Gtk::BUTTONS_OK);
            busy->set_title("Camillia");
            busy->set_secondary_text("Close it first: the two would share one radio and one set of settings.");
            busy->signal_response().connect([&](int) { app->quit(); });
            app->add_window(*busy);
            busy->show();
            return;
        }
        ui::loadCss();
        window = std::make_unique<MainWindow>();
        window->signal_delete_event().connect([&](GdkEventAny *) {
            printf("[gtk] window closed\n");
            app->quit();
            return true;
        });
        app->add_window(*window);
        app->set_accel_for_action("win.new-conversation", "<Primary>n");
        app->set_accel_for_action("win.preferences", "<Primary>comma");
        app->set_accel_for_action("app.quit", "<Primary>q");
        window->show();
        // Created here, on the main thread, so its emit() from the core thread
        // runs the slot in the GTK main loop.
        wake = std::make_unique<Glib::Dispatcher>();
        wake->connect([&] {
            for (const auto &ev : corehost::takeEvents()) window->apply(ev);
        });
        corehost::start([&] { wake->emit(); });
        coreStarted = true;
    });
    const int rc = app->run();
    if (!coreStarted) return rc;

    // The core thread still runs and owns everything the firmware sources
    // hold, so main() must not return. It saves and ends the process; a second
    // signal ends it at once.
    printf("[gtk] saving and exiting\n");
    for (int sig : {SIGINT, SIGTERM, SIGHUP}) signal(sig, SIG_DFL);
    if (window) {
        window->hide();
        gdk_display_flush(gdk_display_get_default());
    }
    corehost::quit();
    sleep(kQuitTimeoutSec);
    fprintf(stderr, "[gtk] the core did not exit within %us; leaving without it\n", kQuitTimeoutSec);
    _exit(1);
}
