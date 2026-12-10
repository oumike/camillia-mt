// SPDX-License-Identifier: GPL-3.0-or-later
// test-cflags: -Ihost
// The Linux apps' NVS: a write that fails leaves the namespace as it was, so the same write tried
// again is written rather than taken as already there.
#include "../linux/app/nvs_linux.cpp"
#include "test_support.h"

#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <fstream>
#include <iterator>
#include <string>

static std::string g_dir;

const std::string &czeroDataDir() { return g_dir; }
bool czeroMkdirs(const std::string &path) { return mkdir(path.c_str(), 0700) == 0 || errno == EEXIST; }

static std::string nsFile(const char *ns) { return g_dir + "/nvs/" + ns; }

static nvs_handle_t openNs(const char *ns) {
    nvs_handle_t h = 0;
    CHECK(nvs_open(ns, NVS_READWRITE, &h) == ESP_OK);
    return h;
}

static std::string get(nvs_handle_t h, const char *key) {
    char v[16];
    size_t len = sizeof v;
    return nvs_get_str(h, key, v, &len) == ESP_OK ? v : "<none>";
}

static bool onDisk(const char *ns, const char *value) {
    std::ifstream f(nsFile(ns), std::ios::binary);
    const std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return s.find(value) != std::string::npos;
}

// A directory where a write's temp file goes makes the write fail.
static void testFailedSet() {
    nvs_handle_t h = openNs("set");
    CHECK(nvs_set_str(h, "a", "one") == ESP_OK);
    const std::string tmp = nsFile("set") + ".tmp";
    CHECK(mkdir(tmp.c_str(), 0700) == 0);
    CHECK(nvs_set_str(h, "a", "uno") == ESP_FAIL);
    CHECK(get(h, "a") == "one");
    CHECK(nvs_set_str(h, "b", "two") == ESP_FAIL);
    CHECK(get(h, "b") == "<none>");
    CHECK(rmdir(tmp.c_str()) == 0);
    CHECK(nvs_set_str(h, "a", "uno") == ESP_OK);
    CHECK(get(h, "a") == "uno" && onDisk("set", "uno"));
    CHECK(nvs_set_str(h, "b", "two") == ESP_OK);
    CHECK(onDisk("set", "two"));
    nvs_close(h);
}

static void testFailedEraseKey() {
    nvs_handle_t h = openNs("key");
    CHECK(nvs_set_str(h, "a", "one") == ESP_OK);
    CHECK(nvs_set_str(h, "b", "two") == ESP_OK);
    const std::string tmp = nsFile("key") + ".tmp";
    CHECK(mkdir(tmp.c_str(), 0700) == 0);
    CHECK(nvs_erase_key(h, "a") == ESP_FAIL);
    CHECK(get(h, "a") == "one");
    CHECK(rmdir(tmp.c_str()) == 0);
    CHECK(nvs_erase_key(h, "a") == ESP_OK);
    CHECK(get(h, "a") == "<none>" && !onDisk("key", "one") && onDisk("key", "two"));
    nvs_close(h);
}

// Erasing a whole namespace removes its file; a directory there cannot be removed.
static void testFailedEraseAll() {
    nvs_handle_t h = openNs("all");
    CHECK(nvs_set_str(h, "a", "one") == ESP_OK);
    const std::string file = nsFile("all");
    CHECK(unlink(file.c_str()) == 0 && mkdir(file.c_str(), 0700) == 0);
    CHECK(nvs_erase_all(h) == ESP_FAIL);
    CHECK(get(h, "a") == "one");
    CHECK(rmdir(file.c_str()) == 0);
    CHECK(nvs_set_str(h, "b", "two") == ESP_OK);
    CHECK(nvs_erase_all(h) == ESP_OK);
    CHECK(get(h, "a") == "<none>" && access(file.c_str(), F_OK) != 0);
    CHECK(nvs_erase_all(h) == ESP_OK);
    nvs_close(h);
}

int main() {
    char dir[] = "/tmp/test_nvs_linux.XXXXXX";
    if (!mkdtemp(dir)) {
        perror("mkdtemp");
        return 1;
    }
    g_dir = dir;
    CHECK(nvs_flash_init() == ESP_OK);
    testFailedSet();
    testFailedEraseKey();
    testFailedEraseAll();
    nvs_flash_erase();
    rmdir((g_dir + "/nvs").c_str());
    rmdir(dir);
    return test::report();
}
