// SPDX-License-Identifier: GPL-3.0-or-later

#include "../src/about_qr.h"
#include "test_support.h"

#include <string>
#include <vector>

// Rows 101 / 011 / 110, row-major MSB first: 1010 1111 0...
static const uint8_t kTinyBits[] = {0xAF, 0x00};
static const AboutQr kTiny = {"x", "x", 3, kTinyBits};

struct Run { int x, y, w; };

static void collect(int x, int y, int w, void *ctx) {
    static_cast<std::vector<Run> *>(ctx)->push_back({x, y, w});
}

static void testDark() {
    const char *rows[] = {"101", "011", "110"};
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
            CHECK(aboutQrDark(kTiny, x, y) == (rows[y][x] == '1'));
    CHECK(!aboutQrDark(kTiny, -1, 0));
    CHECK(!aboutQrDark(kTiny, 3, 0));
    CHECK(!aboutQrDark(kTiny, 0, 3));
}

static void testRuns() {
    std::vector<Run> runs;
    aboutQrForEachRun(kTiny, collect, &runs);
    const Run want[] = {{0, 0, 1}, {2, 0, 1}, {1, 1, 2}, {0, 2, 2}};
    CHECK(runs.size() == 4);
    for (size_t i = 0; i < runs.size() && i < 4; i++)
        CHECK(runs[i].x == want[i].x && runs[i].y == want[i].y && runs[i].w == want[i].w);
}

static void testSvgPath() {
    char out[128];
    const char *want = "M2 2h1v1h-1zM4 2h1v1h-1zM3 3h2v1h-2zM2 4h2v1h-2z";
    CHECK(aboutQrSvgPath(kTiny, 2, out, sizeof(out)) == strlen(want));
    CHECK(strcmp(out, want) == 0);
    char small[10];
    CHECK(aboutQrSvgPath(kTiny, 2, small, sizeof(small)) == 0);
    CHECK(small[0] == '\0');
}

static void testRealCodes() {
    CHECK(strcmp(kAboutQrSite.url, "https://camillia.sumat.org/") == 0);
    CHECK(strcmp(kAboutQrSite.label, "camillia.sumat.org") == 0);
    CHECK(strcmp(kAboutQrGithub.url, "https://github.com/oumike") == 0);
    CHECK(strcmp(kAboutQrGithub.label, "github.com/oumike") == 0);
    for (const AboutQr *q : {&kAboutQrSite, &kAboutQrGithub}) {
        CHECK(q->size == 21 || q->size == 25 || q->size == 29 || q->size == 33);
        // Finder pattern: top-left 7x7 ring is dark, the module inside it light.
        CHECK(aboutQrDark(*q, 0, 0) && aboutQrDark(*q, 6, 6) && !aboutQrDark(*q, 1, 1));
        std::vector<std::string> grid(q->size, std::string(q->size, '0'));
        std::vector<Run> runs;
        aboutQrForEachRun(*q, collect, &runs);
        for (const Run &r : runs)
            for (int i = 0; i < r.w; i++) grid[r.y][r.x + i] = '1';
        bool same = true;
        for (int y = 0; y < q->size; y++)
            for (int x = 0; x < q->size; x++)
                same &= (grid[y][x] == '1') == aboutQrDark(*q, x, y);
        CHECK(same);
        char path[4096];
        CHECK(aboutQrSvgPath(*q, 2, path, sizeof(path)) > 0);
    }
}

int main() {
    testDark();
    testRuns();
    testSvgPath();
    testRealCodes();
    return test::report();
}
