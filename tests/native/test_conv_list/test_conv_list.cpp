// SPDX-License-Identifier: GPL-3.0-or-later
// Row order and prev/next stepping for the chat screen's conversation list.
#include <unity.h>

#include "conv_list.h"

using convl::Row;
using convl::RowKind;

void setUp() {}
void tearDown() {}

static const int kMesh = 3;
static const int kGlobal = 10;

static void expectRow(const Row &r, RowKind kind, int chanIdx, uint32_t nodeId) {
    TEST_ASSERT_EQUAL_INT((int)kind, (int)r.kind);
    TEST_ASSERT_EQUAL_INT(chanIdx, r.chanIdx);
    TEST_ASSERT_EQUAL_UINT32(nodeId, r.nodeId);
}

static void test_order_global_dms_channels_newdm() {
    const uint32_t dms[] = {0xA, 0xB};
    Row rows[16];
    const int n = convl::buildRows(rows, 16, kMesh, kGlobal, true, dms, 2);
    TEST_ASSERT_EQUAL_INT(7, n);
    expectRow(rows[0], RowKind::Channel, kGlobal, 0);
    expectRow(rows[1], RowKind::Dm, -1, 0xA);
    expectRow(rows[2], RowKind::Dm, -1, 0xB);
    expectRow(rows[3], RowKind::Channel, 0, 0);
    expectRow(rows[4], RowKind::Channel, 1, 0);
    expectRow(rows[5], RowKind::Channel, 2, 0);
    expectRow(rows[6], RowKind::NewDm, -1, 0);
}

static void test_order_without_global() {
    const uint32_t dms[] = {0xA};
    Row rows[16];
    const int n = convl::buildRows(rows, 16, kMesh, kGlobal, false, dms, 1);
    TEST_ASSERT_EQUAL_INT(5, n);
    expectRow(rows[0], RowKind::Dm, -1, 0xA);
    expectRow(rows[1], RowKind::Channel, 0, 0);
    expectRow(rows[3], RowKind::Channel, 2, 0);
    expectRow(rows[4], RowKind::NewDm, -1, 0);
}

static void test_no_dms() {
    Row rows[16];
    const int n = convl::buildRows(rows, 16, kMesh, kGlobal, true, nullptr, 0);
    TEST_ASSERT_EQUAL_INT(5, n);
    expectRow(rows[0], RowKind::Channel, kGlobal, 0);
    expectRow(rows[1], RowKind::Channel, 0, 0);
    expectRow(rows[4], RowKind::NewDm, -1, 0);
}

static void test_max_truncates() {
    const uint32_t dms[] = {0xA, 0xB};
    Row rows[3];
    const int n = convl::buildRows(rows, 3, kMesh, kGlobal, true, dms, 2);
    TEST_ASSERT_EQUAL_INT(3, n);
    expectRow(rows[2], RowKind::Dm, -1, 0xB);
}

static void test_find_rows() {
    const uint32_t dms[] = {0xA, 0xB};
    Row rows[16];
    const int n = convl::buildRows(rows, 16, kMesh, kGlobal, true, dms, 2);
    TEST_ASSERT_EQUAL_INT(2, convl::findDmRow(rows, n, 0xB));
    TEST_ASSERT_EQUAL_INT(0, convl::findChannelRow(rows, n, kGlobal));
    TEST_ASSERT_EQUAL_INT(4, convl::findChannelRow(rows, n, 1));
    TEST_ASSERT_EQUAL_INT(-1, convl::findDmRow(rows, n, 0xC));
    TEST_ASSERT_EQUAL_INT(-1, convl::findChannelRow(rows, n, 7));
}

static void test_step_skips_newdm_and_wraps() {
    const uint32_t dms[] = {0xA};
    Row rows[16];
    const int n = convl::buildRows(rows, 16, kMesh, kGlobal, true, dms, 1);
    // Global, A, 0, 1, 2, NewDm
    TEST_ASSERT_EQUAL_INT(0, convl::stepRow(rows, n, 4, +1));
    TEST_ASSERT_EQUAL_INT(4, convl::stepRow(rows, n, 0, -1));
    TEST_ASSERT_EQUAL_INT(2, convl::stepRow(rows, n, 1, +1));
}

static void test_step_from_invalid() {
    Row rows[16];
    const int n = convl::buildRows(rows, 16, kMesh, kGlobal, true, nullptr, 0);
    TEST_ASSERT_EQUAL_INT(1, convl::stepRow(rows, n, -1, +1));
}

static void test_step_can_include_newdm() {
    Row rows[16];
    const int n = convl::buildRows(rows, 16, kMesh, kGlobal, true, nullptr, 0);
    // Global, 0, 1, 2, NewDm
    TEST_ASSERT_EQUAL_INT(4, convl::stepRow(rows, n, 3, +1, true));
    TEST_ASSERT_EQUAL_INT(0, convl::stepRow(rows, n, 4, +1, true));
    TEST_ASSERT_EQUAL_INT(4, convl::stepRow(rows, n, 0, -1, true));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_order_global_dms_channels_newdm);
    RUN_TEST(test_order_without_global);
    RUN_TEST(test_no_dms);
    RUN_TEST(test_max_truncates);
    RUN_TEST(test_find_rows);
    RUN_TEST(test_step_skips_newdm_and_wraps);
    RUN_TEST(test_step_from_invalid);
    RUN_TEST(test_step_can_include_newdm);
    return UNITY_END();
}
