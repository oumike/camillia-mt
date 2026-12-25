// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/cfg_value.h"
#include "test_support.h"

#include <string.h>

static bool tokenIs(const char *val, const char *want) {
    char out[24];
    cfgValueToken(val, out, sizeof(out));
    return !strcmp(out, want);
}

// The export writes these lines with a trailing comment; import must read the
// value alone, or "off" restores as the default "pulse".
static void testStripsExportComment() {
    CHECK(tokenIs("off   # off, pulse, gentle, long or heartbeat", "off"));
    CHECK(tokenIs("pager1w   # pager or pager1w", "pager1w"));
    CHECK(tokenIs("true   # Pager 1W only", "true"));
}

static void testPlainValues() {
    CHECK(tokenIs("heartbeat", "heartbeat"));
    CHECK(tokenIs("gentle  ", "gentle"));
    CHECK(tokenIs("", ""));
    CHECK(tokenIs("#", "#"));
}

static void testTruncatesToBuffer() {
    char out[4];
    cfgValueToken("heartbeat", out, sizeof(out));
    CHECK(!strcmp(out, "hea"));
}

int main() {
    testStripsExportComment();
    testPlainValues();
    testTruncatesToBuffer();
    return test::report();
}
