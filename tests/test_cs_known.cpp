// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for src/cs_known.cpp: the list of chat servers this node has used.
// Build and run with tests/run.sh.
#include "../src/cs_known.h"

#include <stdio.h>
#include <string.h>

using namespace cs_known;

static int g_fail = 0;
static int g_run = 0;

static void ok(bool cond, const char *what) {
    g_run++;
    if (!cond) {
        g_fail++;
        printf("  FAIL  %s\n", what);
    }
}

static void testTouchOrdersNewestFirst() {
    List l{};
    touch(l, 0x11, "ONE");
    touch(l, 0x22, "TWO");
    ok(count(l) == 2, "two entries");
    ok(l.e[0].node == 0x22 && !strcmp(l.e[0].name, "TWO") && l.e[1].node == 0x11, "newest first");
}

static void testTouchMovesExistingToTop() {
    List l{};
    touch(l, 0x11, "ONE");
    touch(l, 0x22, "TWO");
    touch(l, 0x33, "THR");
    touch(l, 0x11, "UNO");
    ok(count(l) == 3, "no duplicate");
    ok(l.e[0].node == 0x11 && !strcmp(l.e[0].name, "UNO"), "moved to top with new name");
    ok(l.e[1].node == 0x33 && l.e[2].node == 0x22, "others shift down in order");
}

static void testCapDropsOldest() {
    List l{};
    for (uint32_t i = 1; i <= 9; i++) touch(l, i, "N");
    ok(count(l) == CAP, "capped at 8");
    ok(l.e[0].node == 9 && l.e[CAP - 1].node == 2, "first one gone");
}

static void testTouchKeepsNameWhenNoneGiven() {
    List l{};
    touch(l, 0x11, "ONE");
    touch(l, 0x22, "TWO");
    touch(l, 0x11, nullptr);
    ok(l.e[0].node == 0x11 && !strcmp(l.e[0].name, "ONE"), "null keeps the name");
    touch(l, 0x11, "");
    ok(!strcmp(l.e[0].name, "ONE"), "empty keeps the name");
    touch(l, 0, "ZERO");
    ok(count(l) == 2, "node 0 ignored");
}

static void testYamlRoundTrip() {
    List l{};
    touch(l, 0x11223344, "Bob");
    touch(l, 0xa1b2c3d4, "RiCs");
    char buf[160];
    toYaml(l, buf, sizeof(buf));
    ok(!strcmp(buf, "!a1b2c3d4 RiCs, !11223344 Bob"), "yaml line");
    List m{};
    fromYaml(m, buf);
    ok(count(m) == 2 && m.e[0].node == 0xa1b2c3d4 && !strcmp(m.e[0].name, "RiCs")
           && m.e[1].node == 0x11223344 && !strcmp(m.e[1].name, "Bob"), "parsed back in order");
}

static void testYamlNameOptionalAndBadTokens() {
    List l{};
    fromYaml(l, "!a1b2c3d4, junk, !11223344 Bob");
    ok(count(l) == 2, "bad token skipped");
    ok(l.e[0].node == 0xa1b2c3d4 && l.e[0].name[0] == 0, "name optional");
    ok(l.e[1].node == 0x11223344 && !strcmp(l.e[1].name, "Bob"), "second entry");
    char buf[160];
    toYaml(l, buf, sizeof(buf));
    ok(!strcmp(buf, "!a1b2c3d4, !11223344 Bob"), "no name, no trailing space");
}

static void testYamlMissingKeys() {
    List l{};
    touch(l, 0x11, "ONE");
    fromYaml(l, "");
    ok(count(l) == 0, "empty line clears the list");
    fromYaml(l, nullptr);
    ok(count(l) == 0, "null is empty too");
    char buf[8];
    ok(toYaml(l, buf, sizeof(buf)) == 0 && buf[0] == 0, "empty list writes nothing");
}

static void testNameTruncatedTo4() {
    List l{};
    touch(l, 0x11, "LONGNAME");
    ok(!strcmp(l.e[0].name, "LONG"), "4 chars kept");
    fromYaml(l, "!00000011 ABCDEFG, !00000012 X, !00000013 X, !00000014 X, !00000015 X, "
                "!00000016 X, !00000017 X, !00000018 X, !00000019 X");
    ok(count(l) == CAP && !strcmp(l.e[0].name, "ABCD") && l.e[CAP - 1].node == 0x18, "yaml capped at 8, names cut");
}

static void testClearEmptiesAll() {
    List l{};
    touch(l, 0x11, "ONE");
    touch(l, 0x22, "TWO");
    clear(l);
    ok(count(l) == 0 && l.e[0].node == 0 && l.e[1].node == 0, "all gone");
}

static void testNoteCurrentAddsOnlyOnChange() {
    List l{};
    ok(noteCurrent(l, 0, 0x22, "TWO") && count(l) == 1 && l.e[0].node == 0x22, "new server added");
    ok(!noteCurrent(l, 0x22, 0x22, "TWO") && count(l) == 1, "same server, same name: nothing");
    clear(l);
    ok(!noteCurrent(l, 0x22, 0x22, "TWO") && count(l) == 0, "cleared current is not re-added");
    ok(noteCurrent(l, 0x22, 0x33, "THR") && count(l) == 1 && l.e[0].node == 0x33, "switch adds the new one");
    touch(l, 0x11, "ONE");
    ok(noteCurrent(l, 0x33, 0x33, "TRI") && l.e[0].node == 0x33 && !strcmp(l.e[0].name, "TRI"),
       "listed current renamed: updated, to top");
    ok(!noteCurrent(l, 0x33, 0x33, "") && !strcmp(l.e[0].name, "TRI"), "no name: nothing");
    ok(!noteCurrent(l, 0x33, 0, "") && count(l) == 2, "no server: nothing");
}

int main() {
    testClearEmptiesAll();
    testNoteCurrentAddsOnlyOnChange();
    testTouchOrdersNewestFirst();
    testTouchMovesExistingToTop();
    testCapDropsOldest();
    testTouchKeepsNameWhenNoneGiven();
    testYamlRoundTrip();
    testYamlNameOptionalAndBadTokens();
    testYamlMissingKeys();
    testNameTruncatedTo4();
    printf("%s  %d checks, %d failed\n", g_fail ? "FAILED" : "ok", g_run, g_fail);
    return g_fail ? 1 : 0;
}
