// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The node's identity: its Curve25519 keypair (myPubKey/myPrivKey, mesh_proto.h)
// and the node number, derived from the key or the MAC unless overridden.
#include <stdint.h>

// The node ID we last announced under, when it differs from the current one.
// Non-zero once the ID has moved — nodeIdFromPubKey toggled, an override typed,
// or a restored config carrying a different identity key. Loaded from prefs by
// deriveNodeId() and consumed by setSenderRemap() in core::beginStores().
extern uint32_t s_prevNodeId;

// Loads the keypair from NVS (generating one on first boot), sets s_myNodeId
// from it and s_cfg, and points the XEdDSA signer at the result. Every path
// that changes the key or the ID comes through here.
void deriveNodeId();

// An imported config can carry the node's identity keypair. cfgImportFromBuf()
// restores it into RAM only, and every import path reboots straight afterwards,
// so it has to reach NVS here — otherwise initPki() finds nothing stored on the
// next boot and generates a fresh identity, silently discarding the one that
// was just restored. Peers holding the old public key can then no longer send
// this node a PKI DM, which is most of the reason to restore a backup at all.
//
// Shared by every import path so they cannot drift: this was previously inline
// in onWebCfgSaved(), and the onboarding importer — the one path that matters
// most, since it runs on a fresh device with no keypair of its own — never had
// a copy of it.
void persistImportedIdentityKeys(const char *tag);
