// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The chat servers this node has used, newest first. Stored as a POD in
// RhinoConfig and written to config.yaml as one line. Pure C++ so tests/run.sh
// can drive it (tests/test_cs_known.cpp).
#include <stddef.h>
#include <stdint.h>

namespace cs_known {

constexpr int CAP = 8;

struct Entry { uint32_t node; char name[5]; };   // node 0 = empty slot
struct List  { Entry e[CAP]; };

int  count(const List &l);
// Insert or move to the top. A null or empty name keeps a stored one.
void touch(List &l, uint32_t node, const char *name);
// Empties the list.
void clear(List &l);
// The server in use is now id (was prevId). Adds it when it changed, or updates
// its name when it is listed and the name differs; a cleared current server is
// not re-added. True when the list changed.
bool noteCurrent(List &l, uint32_t prevId, uint32_t id, const char *name);
// "!a1b2c3d4 RiCs, !11223344 Bob". Returns the length written ("" when empty).
size_t toYaml(const List &l, char *out, size_t cap);
// Clears first; skips tokens that are not "!<8 hex>[ name]"; keeps the first 8.
void fromYaml(List &l, const char *line);

}  // namespace cs_known
