// SPDX-License-Identifier: GPL-3.0-or-later
// corehost::decodeChannelKey(): camillia-gtk's channel editor and its core
// both take a key as base64, and refuse what is not one.
#include "../linux/gtk/core_host.h"
#include "test_support.h"

#include <string>
#include <vector>

// Meshtastic's default key, as its apps share a channel's.
static const std::vector<uint8_t> kDefaultPsk = {0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
                                                 0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01};

static void testAcceptsKeysAsShared() {
    // Standard, URL-safe as in a channel URL, unpadded, and pasted with spaces.
    for (const char *text : {"1PG7OiApB1nwvP+rz05pAQ==", "1PG7OiApB1nwvP-rz05pAQ==", "1PG7OiApB1nwvP-rz05pAQ",
                             " 1PG7 OiApB1nwvP+rz05pAQ==\n"}) {
        std::vector<uint8_t> key;
        CHECK(corehost::decodeChannelKey(text, key));
        CHECK(key == kDefaultPsk);
    }
    std::vector<uint8_t> key;
    CHECK(corehost::decodeChannelKey("AQ==", key));
    CHECK(key == std::vector<uint8_t>{0x01});
    // Nothing entered is no key.
    CHECK(corehost::decodeChannelKey(" ", key));
    CHECK(key.empty());
}

static void testRefusesWhatIsNotAKey() {
    for (const char *text : {"A",           // a lone digit holds no byte
                             "AQ=",         // padding short of four
                             "AQ===",       // too much padding
                             "AQ==AQ==",    // more after the padding
                             "AQ*=",        // not base64
                             "Hikers!"}) {
        std::vector<uint8_t> key = {0x01};
        CHECK(!corehost::decodeChannelKey(text, key));
        CHECK(key.empty());
    }
}

static void testHoldsAtMost32Bytes() {
    std::vector<uint8_t> key;
    CHECK(corehost::decodeChannelKey(std::string(43, 'A') + "=", key));   // AES-256
    CHECK(key.size() == 32);
    CHECK(!corehost::decodeChannelKey(std::string(44, 'A'), key));
    CHECK(key.empty());
}

int main() {
    testAcceptsKeysAsShared();
    testRefusesWhatIsNotAKey();
    testHoldsAtMost32Bytes();
    return test::report();
}
