// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/routing_nak.h"

#include <stdio.h>

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); g_fail = 1; } } while (0)

// Meshtastic 2.8.4 (meshtastic/firmware#12612, #12637): an undecodable
// want_ack PKI DM to us is answered 35 when we hold no key for the sender, 6
// when the key we hold did not open it (not in licensed mode); channel frames
// and packets nobody waits on get no answer.
static void testUndecodableAnswer() {
    CHECK(undecodableNakReason(true, true, false, false) == NAK_PKI_UNKNOWN_PUBKEY);
    CHECK(undecodableNakReason(true, true, false, true) == NAK_PKI_UNKNOWN_PUBKEY);
    CHECK(undecodableNakReason(true, true, true, false) == NAK_NO_CHANNEL);
    CHECK(undecodableNakReason(true, true, true, true) == NAK_NONE);
    CHECK(undecodableNakReason(true, false, false, false) == NAK_NONE);
    CHECK(undecodableNakReason(true, false, true, false) == NAK_NONE);
    CHECK(undecodableNakReason(false, true, false, false) == NAK_NONE);
}

int main() {
    testUndecodableAnswer();
    printf(g_fail ? "FAILED\n" : "ok\n");
    return g_fail;
}
