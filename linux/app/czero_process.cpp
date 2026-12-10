// SPDX-License-Identifier: GPL-3.0-or-later
// Process plumbing shared by the CardputerZero apps: restarting in place, the
// one-instance lock and the desktop menu entry.
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <unistd.h>

#include <fstream>
#include <sstream>
#include <string>

#include "czero_app.h"
#include "czero_paths.h"

static char **s_argv = nullptr;

void czeroSetArgv(int argc, char **argv) {
    (void)argc;
    s_argv = argv;
}

void czeroRestart() {
    fflush(stdout);
    fflush(stderr);
    // The new image must be able to claim the radio's GPIO lines and spidev
    // again, so nothing may be inherited. Marked close-on-exec rather than
    // closed: execv() closes them all at once, and ends the other threads with
    // them, where closing them here would pull them out from under threads
    // still running (camillia-gtk's GTK thread ends the process when its
    // display connection goes).
    if (DIR *d = opendir("/proc/self/fd")) {
        const int keep = dirfd(d);
        while (struct dirent *e = readdir(d)) {
            const int fd = atoi(e->d_name);
            if (fd <= 2 || fd == keep) continue;
            const int flags = fcntl(fd, F_GETFD);
            if (flags >= 0) fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
        }
        closedir(d);
    }
    // The signal mask survives execv() too. camillia-gtk restarts from its
    // core thread, which blocks the signals its GTK main loop handles; the new
    // image would never receive them.
    sigset_t none;
    sigemptyset(&none);
    pthread_sigmask(SIG_SETMASK, &none, nullptr);
    if (s_argv) execv("/proc/self/exe", s_argv);
    perror("[app] restart: execv");
    _exit(1);
}

// One Camillia at a time: the launcher's and the desktop's would share one
// radio and one set of settings. The lock lasts as long as the process.
bool czeroLockInstance() {
    const int fd = open((czeroDataDir() + "/.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    // A lock file that can't be made: run unlocked rather than not at all.
    if (fd < 0) return true;
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) return true;
    close(fd);
    return false;
}

static bool envSet(const char *name) {
    const char *v = getenv(name);
    return v && *v;
}

static bool readAll(const std::string &path, std::string &out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

void czeroInstallMenuEntry() {
    static const char *kPackageEntry = "/usr/share/camillia/camillia.desktop";
    std::string dir;
    if (envSet("XDG_DATA_HOME")) dir = getenv("XDG_DATA_HOME");
    else if (envSet("HOME")) dir = std::string(getenv("HOME")) + "/.local/share";
    else return;
    dir += "/applications";
    std::string want, have;
    // Nothing to copy when run from a build rather than the package.
    if (!readAll(kPackageEntry, want)) return;
    const std::string dst = dir + "/camillia.desktop";
    if (readAll(dst, have) && have == want) return;
    if (!czeroMkdirs(dir)) return;
    const std::string tmp = dst + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out || !(out << want) || !out.flush()) return;
    }
    rename(tmp.c_str(), dst.c_str());
}
