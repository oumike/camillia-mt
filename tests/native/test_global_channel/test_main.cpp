// SPDX-License-Identifier: GPL-3.0-or-later
// pio test -e native wrapper for tests/test_global_channel.cpp: runs its checks as one Unity test.
// The checks live there, so tests/run.sh and this run the same code.
#include <unity.h>

#define main host_test_main
#include "../../../tests/test_global_channel.cpp"
#undef main

void setUp() {}
void tearDown() {}

static void test_global_channel() { TEST_ASSERT_EQUAL_INT(0, host_test_main()); }

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_global_channel);
    return UNITY_END();
}
