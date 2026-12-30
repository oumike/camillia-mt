// SPDX-License-Identifier: GPL-3.0-or-later
// Slot rules, YAML keys and the Chat Server mapping for the quick-settings panel.
#include <unity.h>

#include "quick_toggles.h"

void setUp() {}
void tearDown() {}

static bool allSupported(uint8_t id) { return id < qtog::COUNT; }
static bool noBt(uint8_t id) { return id < qtog::COUNT && id != qtog::BT_KBD; }

static void test_sanitize_keeps_valid_slots() {
    uint8_t s[5] = {qtog::GPS, qtog::WIFI, qtog::MQTT, qtog::VNC, qtog::LOCK_SCREEN};
    qtog::sanitizeSlots(s, allSupported);
    uint8_t want[5] = {qtog::GPS, qtog::WIFI, qtog::MQTT, qtog::VNC, qtog::LOCK_SCREEN};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, s, 5);
}

static void test_sanitize_unknown_id_takes_slot_default() {
    uint8_t s[5] = {0xFF, qtog::BT_KBD, qtog::GPS, 200, qtog::MQTT};
    qtog::sanitizeSlots(s, allSupported);
    uint8_t want[5] = {qtog::WIFI, qtog::BT_KBD, qtog::GPS, qtog::WEB_CONFIG, qtog::MQTT};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, s, 5);
}

static void test_sanitize_duplicate_later_slot_replaced() {
    uint8_t s[5] = {qtog::WIFI, qtog::WIFI, qtog::GPS, qtog::WEB_CONFIG, qtog::MQTT};
    qtog::sanitizeSlots(s, allSupported);
    TEST_ASSERT_EQUAL_UINT8(qtog::WIFI, s[0]);
    TEST_ASSERT_EQUAL_UINT8(qtog::BT_KBD, s[1]);
}

static void test_sanitize_unsupported_default_takes_first_unused_supported() {
    uint8_t s[5] = {qtog::WIFI, qtog::BT_KBD, qtog::GPS, qtog::WEB_CONFIG, qtog::MQTT};
    qtog::sanitizeSlots(s, noBt);
    // slot 1's default (BT_KBD) is unsupported; first unused supported id is CHAT_SERVER (5)
    TEST_ASSERT_EQUAL_UINT8(qtog::CHAT_SERVER, s[1]);
}

static void test_picker_excludes_current_and_unsupported() {
    uint8_t s[5] = {qtog::WIFI, qtog::GPS, qtog::WEB_CONFIG, qtog::MQTT, qtog::CHAT_SERVER};
    uint8_t out[qtog::COUNT];
    int n = qtog::pickerCandidates(s, noBt, out, qtog::COUNT);
    TEST_ASSERT_EQUAL_INT(qtog::COUNT - 6, n);   // 5 on panel + BT unsupported
    TEST_ASSERT_EQUAL_UINT8(qtog::SHARE_LOCATION, out[0]);
}

static void test_format_parse_round_trip() {
    char buf[200];
    qtog::formatSlots(qtog::kDefaultSlots, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("wifi,bt_keyboard,gps,web_config,mqtt", buf);
    uint8_t s[5];
    TEST_ASSERT_TRUE(qtog::parseSlots(" chat_server, gps ,bogus", s));
    TEST_ASSERT_EQUAL_UINT8(qtog::CHAT_SERVER, s[0]);
    TEST_ASSERT_EQUAL_UINT8(qtog::GPS, s[1]);
    TEST_ASSERT_EQUAL_UINT8(0xFF, s[2]);
    TEST_ASSERT_EQUAL_UINT8(0xFF, s[4]);
    TEST_ASSERT_FALSE(qtog::parseSlots("", s));
}

static void test_every_id_has_unique_key() {
    for (int i = 0; i < qtog::COUNT; i++) {
        TEST_ASSERT_NOT_NULL(qtog::key(i));
        TEST_ASSERT_EQUAL_INT(i, qtog::fromKey(qtog::key(i)));
    }
    TEST_ASSERT_NULL(qtog::key(qtog::COUNT));
}

static void test_chat_server_mapping() {
    TEST_ASSERT_FALSE(qtog::chatServerIsOn(0));
    TEST_ASSERT_TRUE(qtog::chatServerIsOn(1));
    TEST_ASSERT_TRUE(qtog::chatServerIsOn(2));
    TEST_ASSERT_EQUAL_UINT8(0, qtog::chatServerModeFor(false, 2));
    TEST_ASSERT_EQUAL_UINT8(2, qtog::chatServerModeFor(true, 2));
    TEST_ASSERT_EQUAL_UINT8(1, qtog::chatServerModeFor(true, 0));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_sanitize_keeps_valid_slots);
    RUN_TEST(test_sanitize_unknown_id_takes_slot_default);
    RUN_TEST(test_sanitize_duplicate_later_slot_replaced);
    RUN_TEST(test_sanitize_unsupported_default_takes_first_unused_supported);
    RUN_TEST(test_picker_excludes_current_and_unsupported);
    RUN_TEST(test_format_parse_round_trip);
    RUN_TEST(test_every_id_has_unique_key);
    RUN_TEST(test_chat_server_mapping);
    return UNITY_END();
}
