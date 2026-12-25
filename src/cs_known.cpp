// SPDX-License-Identifier: GPL-3.0-or-later
#include "cs_known.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace cs_known {

int count(const List &l) {
    int n = 0;
    while (n < CAP && l.e[n].node) n++;
    return n;
}

static void setName(Entry &e, const char *name, size_t len) {
    if (len > sizeof(e.name) - 1) len = sizeof(e.name) - 1;
    memcpy(e.name, name, len);
    e.name[len] = 0;
}

void touch(List &l, uint32_t node, const char *name) {
    if (!node) return;
    int n = count(l);
    int at = 0;
    while (at < n && l.e[at].node != node) at++;
    Entry e = at < n ? l.e[at] : Entry{node, {}};
    if (name && *name) setName(e, name, strlen(name));
    if (at == n) at = n < CAP ? n : CAP - 1;   // new: the oldest falls off when full
    memmove(&l.e[1], &l.e[0], sizeof(Entry) * (size_t)at);
    l.e[0] = e;
}

void clear(List &l) {
    memset(&l, 0, sizeof(l));
}

bool noteCurrent(List &l, uint32_t prevId, uint32_t id, const char *name) {
    if (!id) return false;
    if (id != prevId) {
        touch(l, id, name);
        return true;
    }
    if (!name || !*name) return false;
    for (int i = 0; i < count(l); i++) {
        if (l.e[i].node != id) continue;
        if (!strncmp(l.e[i].name, name, sizeof(l.e[i].name) - 1)) return false;   // names are cut to 4
        touch(l, id, name);
        return true;
    }
    return false;
}

size_t toYaml(const List &l, char *out, size_t cap) {
    if (!cap) return 0;
    out[0] = 0;
    size_t len = 0;
    for (int i = 0; i < count(l); i++) {
        int w = snprintf(out + len, cap - len, "%s!%08lx%s%s", i ? ", " : "", (unsigned long)l.e[i].node,
                         l.e[i].name[0] ? " " : "", l.e[i].name);
        if (w < 0 || (size_t)w >= cap - len) { out[len] = 0; break; }
        len += (size_t)w;
    }
    return len;
}

void fromYaml(List &l, const char *line) {
    memset(&l, 0, sizeof(l));
    if (!line) return;
    int n = 0;
    const char *p = line;
    while (*p && n < CAP) {
        const char *end = strchr(p, ',');
        if (!end) end = p + strlen(p);
        while (p < end && *p == ' ') p++;
        const char *q = end;
        while (q > p && q[-1] == ' ') q--;
        if (q - p >= 9 && *p == '!') {
            char hex[9];
            memcpy(hex, p + 1, 8);
            hex[8] = 0;
            char *stop = nullptr;
            unsigned long id = strtoul(hex, &stop, 16);
            const char *rest = p + 9;
            if (stop == hex + 8 && id && (rest == q || *rest == ' ')) {
                while (rest < q && *rest == ' ') rest++;
                Entry &e = l.e[n++];
                e.node = (uint32_t)id;
                setName(e, rest, (size_t)(q - rest));
            }
        }
        p = *end ? end + 1 : end;
    }
}

}  // namespace cs_known
