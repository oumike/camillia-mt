// SPDX-License-Identifier: GPL-3.0-or-later
#include "identity.h"
#include <Arduino.h>
#include <Curve25519.h>
#include <Preferences.h>
#include <esp_mac.h>
#include <string.h>
#include "config_io.h"
#include "core_state.h"
#include "mesh_proto.h"
#include "xeddsa_sig.h"

uint8_t myPubKey[32] = {0};
uint8_t myPrivKey[32] = {0};
uint8_t myDeviceRole = 0;
uint32_t s_prevNodeId = 0;

static bool loadPkiPairFromPrefs(Preferences &prefs, const char *pubKeyName,
                                 const char *privKeyName,
                                 uint8_t pubOut[32], uint8_t privOut[32]) {
    if (!pubKeyName || !privKeyName) return false;
    if (prefs.getBytesLength(pubKeyName) != 32 || prefs.getBytesLength(privKeyName) != 32) {
        return false;
    }
    return (prefs.getBytes(pubKeyName, pubOut, 32) == 32)
        && (prefs.getBytes(privKeyName, privOut, 32) == 32);
}

static void persistPkiPair(Preferences &prefs, const uint8_t pubKey[32], const uint8_t privKey[32]) {
    prefs.putBytes("pub25519", pubKey, 32);
    prefs.putBytes("priv25519", privKey, 32);
    // The legacy pubKey/privKey names are still *read* by initPkiIdentity() so
    // an older device keeps its identity, but they are no longer written: two
    // more 32-byte blobs cost entries a 16 KB partition cannot spare, and
    // nothing downstream of this build reads them.
}

void persistImportedIdentityKeys(const char *tag) {
    if (!cfgImportRestoredKeys()) return;
    Preferences pkiPrefs;
    if (pkiPrefs.begin("camillia", false)) {
        persistPkiPair(pkiPrefs, myPubKey, myPrivKey);
        pkiPrefs.end();
        Serial.printf("[pki] restored identity keypair from imported config (%s)\n",
                      tag ? tag : "import");
    } else {
        Serial.println("[pki] restore FAILED: cannot open NVS namespace");
    }
}


static void initPkiIdentity() {
    memset(myPubKey, 0, sizeof(myPubKey));
    memset(myPrivKey, 0, sizeof(myPrivKey));

    Preferences prefs;
    if (!prefs.begin("camillia", false)) {
        Serial.println("[pki] failed to open NVS namespace");
        return;
    }

    bool loaded = loadPkiPairFromPrefs(prefs, "pub25519", "priv25519", myPubKey, myPrivKey);
    if (!loaded) {
        loaded = loadPkiPairFromPrefs(prefs, "pubKey", "privKey", myPubKey, myPrivKey);
    }

    bool valid = false;
    if (loaded) {
        uint8_t derivedPub[32] = {0};
        // A key stored unclamped (restored from a backup made before the import
        // clamped it) signs with a different key than its public key claims;
        // every peer rejects its signatures. Clamp and re-derive, as upstream's
        // regeneratePublicKey() now does. The node gets a new public key and,
        // where the ID is the key hash, a new node number.
        if (curve25519ClampPrivKey(myPrivKey)
            && Curve25519::eval(derivedPub, myPrivKey, nullptr)) {
            memcpy(myPubKey, derivedPub, 32);
            persistPkiPair(prefs, myPubKey, myPrivKey);
            Serial.println("[pki] stored private key was not clamped: clamped it, "
                           "public key and node number change");
        }
        if (Curve25519::eval(derivedPub, myPrivKey, nullptr)) {
            if (memcmp(derivedPub, myPubKey, 32) == 0) {
                valid = true;
            } else {
                uint8_t reversedPub[32];
                for (int i = 0; i < 32; i++) reversedPub[i] = myPubKey[31 - i];
                if (memcmp(derivedPub, reversedPub, 32) == 0) {
                    memcpy(myPubKey, derivedPub, 32);
                    persistPkiPair(prefs, myPubKey, myPrivKey);
                    valid = true;
                    Serial.println("[pki] corrected stored pubkey endianness");
                }
            }
        }
    }

    if (!valid) {
        Curve25519::dh1(myPubKey, myPrivKey);
        persistPkiPair(prefs, myPubKey, myPrivKey);
        Serial.println("[pki] generated new Curve25519 identity");
    }

    prefs.end();
}

void deriveNodeId() {
    uint32_t baseNodeId = 0;
    Preferences prefs;
    if (prefs.begin("camillia", false)) {
        baseNodeId = prefs.getUInt("nodeId", 0);
        if (baseNodeId == 0) {
            uint8_t mac[6] = {};
            esp_read_mac(mac, ESP_MAC_WIFI_STA);
            baseNodeId = ((uint32_t)mac[2] << 24)
                       | ((uint32_t)mac[3] << 16)
                       | ((uint32_t)mac[4] << 8)
                       | (uint32_t)mac[5];
            prefs.putUInt("nodeId", baseNodeId);
        }
        prefs.end();
    }

    // Moved ahead of the derivation, which used to close this function. The
    // 2.8-style ID is a hash of the public key, so the key has to exist before
    // the ID can be computed from it. Everything else here is unaffected —
    // initPkiIdentity() never read s_myNodeId.
    initPkiIdentity();

    if (s_cfg.nodeIdOverride != 0) {
        // An explicit number outranks both derivations. Someone who typed an ID
        // wants that ID.
        s_myNodeId = s_cfg.nodeIdOverride;
    } else if (s_cfg.nodeIdFromPubKey) {
        // Meshtastic 2.8: my_node_num = crc32(public_key). Matching it is what
        // lets a 2.8 node verify a first-contact NodeInfo from us, because that
        // check recomputes this hash over the key in the packet and compares it
        // to the sender ID.
        const uint32_t derived = meshCrc32(myPubKey, 32);
        // A hash can land on zero or on the broadcast address. Both are
        // reserved, and falling back keeps us addressable rather than invisible.
        s_myNodeId = (derived == 0 || derived == 0xFFFFFFFFu) ? baseNodeId : derived;
        if (s_myNodeId != derived) {
            Serial.println("[lvgl] pubkey-derived node ID was reserved; kept MAC-derived ID");
        }
    } else {
        s_myNodeId = baseNodeId;
    }

    if (s_myNodeId == 0) {
        uint8_t mac[6] = {};
        if (esp_efuse_mac_get_default(mac) == ESP_OK) {
            s_myNodeId = ((uint32_t)mac[2] << 24)
                       | ((uint32_t)mac[3] << 16)
                       | ((uint32_t)mac[4] << 8)
                       | (uint32_t)mac[5];
        }
    }

    // Sign our broadcasts as this node (Meshtastic 2.8.1). Every path that
    // changes the key or the ID comes through here.
    //
    // Only when the ID is crc32(public key), as every 2.8.1 node's is. A 2.8.1
    // node that has no key for us yet accepts a signed NodeInfo only if that
    // hash matches the sender (verifyFirstContactNodeInfo()), and drops it
    // otherwise, under every signature policy -- so a MAC-derived ID that signs
    // could never be learned by a 2.8.1 node at all. Signing some packets but
    // not NodeInfo is no better: once a Balanced node has seen us sign, it
    // drops our unsigned NodeInfo broadcasts. Unsigned throughout, we are
    // exactly the 2.7 node every policy but Strict accepts.
    const bool idIsKeyHash = (s_myNodeId == meshCrc32(myPubKey, 32));
    xeddsaInitSigner(myPrivKey, idIsKeyHash ? s_myNodeId : 0);
    if (!idIsKeyHash) {
        Serial.println("[xeddsa] node ID is not crc32(public key): broadcasts go unsigned");
    }

    // Remember the ID we previously announced under, so chat history written by
    // the old identity can still be recognised as ours. Stored rather than
    // recomputed because the old value is unrecoverable once the setting moves:
    // the MAC-derived ID cannot be derived back out of a public key.
    //
    // Kept in prefs rather than in RAM, because the call that *detects* the
    // move is usually not the one the remap hangs off. Saving from web config
    // runs deriveNodeId() from onWebCfgSaved() and then reboots, while the only
    // setSenderRemap() call is in setup(): recording the move in RAM alone left
    // it in a call with no consumer downstream, and the reboot then read a
    // lastNodeId that had already been advanced and saw no move at all. The one
    // store that does need migrating therefore never got it, on the only path
    // that exposes the setting.
    //
    // It also has to outlive the boot that heals the history. loadPersisted()
    // rewrites the sender on the way in and leaves the file to the next save,
    // so a channel that receives nothing is never written back and still holds
    // the old ID several boots later. Re-applying a mapping whose source ID no
    // longer appears costs one comparison per loaded line, so it stays rather
    // than being cleared on first use. The exposure that buys is a peer who
    // later turns up using the ID we left, whose messages would read as ours;
    // that is the same window the one-shot version had, held open.
    if (prefs.begin("camillia", false)) {
        const uint32_t announced = prefs.getUInt("lastNodeId", 0);
        if (announced != 0 && announced != s_myNodeId) {
            prefs.putUInt("prevNodeId", announced);
            Serial.printf("[lvgl] node ID changed !%08x -> !%08x; peers will see a new node\n",
                          announced, s_myNodeId);
        }
        if (announced != s_myNodeId) prefs.putUInt("lastNodeId", s_myNodeId);
        s_prevNodeId = prefs.getUInt("prevNodeId", 0);
        prefs.end();
    }

    Serial.printf("[lvgl] Node ID: !%08x%s\n", s_myNodeId,
                  s_cfg.nodeIdOverride ? " (override)"
                                       : (s_cfg.nodeIdFromPubKey ? " (from public key)" : ""));
}
