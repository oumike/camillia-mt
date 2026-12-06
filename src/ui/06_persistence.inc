// SPDX-License-Identifier: GPL-3.0-or-later
// Part of main_lvgl.cpp: remembered Wi-Fi networks, the boot logo, reply context.
// Settings and channel persistence are the core's: core/config_store.h.
// Included in order from main_lvgl.cpp as one translation unit; not built on its own.

static void saveKnownWifiNetworks() {
    if (kKnownWifiExtraCount <= 0) return;   // nothing to remember on this board
    uint8_t buf[sizeof(WifiNetsBlobHeader) + sizeof(s_cfgKnownWifiAdded)] = {};
    int n = s_cfgKnownWifiAddedCount;
    if (n < 0) n = 0;
    if (n > kKnownWifiExtraCount) n = kKnownWifiExtraCount;

    const WifiNetsBlobHeader hdr = { kWifiNetsBlobVersion, (uint16_t)n };
    memcpy(buf, &hdr, sizeof(hdr));
    memcpy(buf + sizeof(hdr), s_cfgKnownWifiAdded, sizeof(s_cfgKnownWifiAdded));

    Preferences p;
    if (!p.begin("camillia", false)) {
        Serial.println("[wifi] saved-networks write FAILED: cannot open NVS");
        return;
    }
    const size_t wrote = p.putBytes(kWifiNetsBlobKey, buf, sizeof(buf));
    p.end();
    if (wrote != sizeof(buf)) {
        Serial.printf("[wifi] saved-networks write FAILED: %u of %u bytes\n",
                      (unsigned)wrote, (unsigned)sizeof(buf));
    } else {
        Serial.printf("[wifi] remembered %d network(s)\n", n);
    }
}

static void loadKnownWifiNetworks() {
    s_cfgKnownWifiAddedCount = 0;
    memset(s_cfgKnownWifiAdded, 0, sizeof(s_cfgKnownWifiAdded));
    // Boards without a remembered list stay at zero. A blob left by an older
    // build, or by a config imported from another board, is simply not read.
    if (kKnownWifiExtraCount <= 0) return;

    Preferences p;
    if (!p.begin("camillia", true)) return;
    if (!p.isKey(kWifiNetsBlobKey)) { p.end(); return; }

    uint8_t buf[sizeof(WifiNetsBlobHeader) + sizeof(s_cfgKnownWifiAdded)] = {};
    const size_t got = prefsGetBytesPrefix(p, kWifiNetsBlobKey, buf, sizeof(buf));
    p.end();
    if (got < sizeof(WifiNetsBlobHeader)) return;

    WifiNetsBlobHeader hdr = {};
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.version != kWifiNetsBlobVersion) {
        Serial.printf("[wifi] saved-networks blob v%u unusable (want v%u)\n",
                      (unsigned)hdr.version, (unsigned)kWifiNetsBlobVersion);
        return;
    }

    int n = (int)hdr.count;
    if (n < 0) n = 0;
    if (n > kKnownWifiExtraCount) n = kKnownWifiExtraCount;
    // Only copy what actually arrived: a blob written by a build with a smaller
    // entry array must not be read past its end.
    const size_t avail = got - sizeof(WifiNetsBlobHeader);
    const int fits = (int)(avail / sizeof(KnownWifiEntry));
    if (n > fits) n = fits;
    memcpy(s_cfgKnownWifiAdded, buf + sizeof(hdr), (size_t)n * sizeof(KnownWifiEntry));

    // Drop anything that did not survive the round trip intact, so a corrupt
    // record cannot show up in the picker as a nameless row.
    int w = 0;
    for (int i = 0; i < n; i++) {
        s_cfgKnownWifiAdded[i].ssid[sizeof(s_cfgKnownWifiAdded[i].ssid) - 1] = '\0';
        s_cfgKnownWifiAdded[i].pass[sizeof(s_cfgKnownWifiAdded[i].pass) - 1] = '\0';
        if (!s_cfgKnownWifiAdded[i].ssid[0]) continue;
        if (w != i) s_cfgKnownWifiAdded[w] = s_cfgKnownWifiAdded[i];
        w++;
    }
    for (int i = w; i < kKnownWifiExtraCount; i++) {
        memset(&s_cfgKnownWifiAdded[i], 0, sizeof(s_cfgKnownWifiAdded[i]));
    }
    s_cfgKnownWifiAddedCount = w;
    Serial.printf("[wifi] loaded %d remembered network(s)\n", w);
}

// The web flasher's `cfg set` values, held for `cfg commit` (kProvNs,
// core/config_store.h).
static int  s_cfgStagedPreset = -1;        // `cfg set preset`, until `cfg commit`
static int  s_cfgStagedSlot = -1;          // `cfg set slot`; 0 = the preset's own

// Boot logo, also from the flasher: a PNG drawn on the splash card in place of
// the flower. NVS rather than the filesystem because the splash is drawn before
// either filesystem is mounted. kLogoMaxBytes keeps it to ~260 of the
// partition's ~2000 entries.
static constexpr const char *kLogoNs = "cm_logo";
static constexpr const char *kLogoKey = "png";
static constexpr size_t kLogoMaxBytes = 8192;

// Allocates; the caller frees. nullptr when no logo is stored.
static uint8_t *loadStoredLogo(size_t &len) {
    len = 0;
    nvs_iterator_t it = nvsEntryFindCompat("nvs", kLogoNs);
    if (!it) return nullptr;
    nvs_release_iterator(it);
    Preferences p;
    if (!p.begin(kLogoNs, true)) return nullptr;
    const size_t n = p.getBytesLength(kLogoKey);
    uint8_t *buf = (n > 0 && n <= kLogoMaxBytes) ? (uint8_t *)malloc(n) : nullptr;
    if (buf && p.getBytes(kLogoKey, buf, n) == n) {
        len = n;
    } else {
        free(buf);
        buf = nullptr;
    }
    p.end();
    return buf;
}

// Width and height from a PNG's IHDR; false when it is not one.
static bool pngDimensions(const uint8_t *data, size_t len, int &w, int &h) {
    static const uint8_t kSig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    if (!data || len < 24 || memcmp(data, kSig, 8) != 0 || memcmp(data + 12, "IHDR", 4) != 0) {
        return false;
    }
    auto be32 = [&](size_t o) {
        return (uint32_t)data[o] << 24 | (uint32_t)data[o + 1] << 16
             | (uint32_t)data[o + 2] << 8 | (uint32_t)data[o + 3];
    };
    w = (int)be32(16);
    h = (int)be32(20);
    return w > 0 && h > 0;
}

// What the settings store needs from this UI (core/config_store.h). Installed
// in setup() before the first config load.
static void configStoreInstallHooks() {
    ConfigStoreHooks hooks;
    hooks.beforeSave         = meshBeaconConfigSaved;
    hooks.wifiForceAp        = wifiForceApMode;
    hooks.restoreWifiForceAp = restoreWifiForceAp;
#if HAS_RUNTIME_ORIENTATION
    hooks.uiOrientation      = []() -> uint8_t { return s_uiOrient; };
#endif
    configStoreSetHooks(hooks);
}

#if defined(PLATFORM_LINUX)
// The CardputerZero app leaves on SIGINT/SIGTERM (the launcher's Home
// long-press) rather than losing power; linux/app/main_linux.cpp calls this.
void linuxAppFlushBeforeExit() { flushPersistentState(); }
#endif

static void formatReplyPreview(const char *src, char *dst, size_t dstLen) {
    if (!dst || dstLen == 0) return;
    dst[0] = '\0';
    if (!src) return;

    while (*src == ' ') src++;
    utf8util::copyTruncate(dst, dstLen, src);
    for (size_t i = 0; dst[i]; i++) {
        if (dst[i] == '\r' || dst[i] == '\n') dst[i] = ' ';
    }
}

static uint32_t resolveReplyPacketId(const DisplayLine *const *rows, int rowCount, int rowIdx) {
    if (!rows || rowIdx < 0 || rowIdx >= rowCount || !rows[rowIdx]) return 0;

    uint32_t replyId = rows[rowIdx]->packetId;
    if (replyId != 0) return replyId;

    const char *txt = rows[rowIdx]->text;
    if (!(txt[0] == ' ' && txt[1] == ' ')) return 0;

    for (int j = rowIdx - 1; j >= 0; --j) {
        if (!rows[j]) break;
        if (rows[j]->packetId) {
            replyId = rows[j]->packetId;
            break;
        }
        const char *prev = rows[j]->text;
        if (!(prev[0] == ' ' && prev[1] == ' ')) break;
    }
    return replyId;
}

// senderNodeId is who wrote the selected message, for the Enter-opens-actions
// path; pass 0 for lines with no sender (local/system) and for callers that
// have no node to offer. It rides along here rather than being assigned at each
// call site so that the one set and the several clear paths cannot drift apart.
static void setSelectedReplyContext(uint32_t replyPacketId, const char *fallbackText,
                                    uint32_t senderNodeId) {
    s_selectedMsgReplyPacketId = replyPacketId;
    s_selectedMsgSenderNodeId = senderNodeId;
    s_selectedMsgText[0] = '\0';

    if (replyPacketId != 0) {
        bool collecting = false;
        size_t w = 0;
        for (int row = 0; row < MAX_MSG_LINES; row++) {
            const DisplayLine *dl = Channels.getLine(s_activeChannel, row);
            if (!dl) break;
            if (shouldHideChatLine(dl->text)) continue;

            if (!collecting) {
                if (dl->packetId != replyPacketId) continue;
                collecting = true;
            } else if (dl->packetId != replyPacketId) {
                break;
            }

            const char *seg = dl->text;
            while (*seg == ' ') seg++;  // drop continuation indent padding
            if (!*seg) continue;

            if (w > 0 && w + 1 < sizeof(s_selectedMsgText)) {
                s_selectedMsgText[w++] = ' ';
            }

            char segBuf[MSG_CHARS + 1];
            size_t segW = 0;
            while (*seg && segW < MSG_CHARS) {
                char c = *seg++;
                if (c == '\r' || c == '\n' || c == '\t') c = ' ';
                segBuf[segW++] = c;
            }
            segBuf[segW] = '\0';

            size_t room = sizeof(s_selectedMsgText) - w;
            size_t added = utf8util::copyTruncate(s_selectedMsgText + w, room, segBuf);
            w += added;
            s_selectedMsgText[w] = '\0';

            if (w + 1 >= sizeof(s_selectedMsgText)) break;
        }
    }

    if (s_selectedMsgText[0] == '\0' && fallbackText) {
        utf8util::copyTruncate(s_selectedMsgText, sizeof(s_selectedMsgText), fallbackText);
    }

    while (s_selectedMsgText[0] == ' ') {
        memmove(s_selectedMsgText,
                s_selectedMsgText + 1,
                strlen(s_selectedMsgText) + 1);
    }
}

#if HAS_MESSAGE_ACTIONS
// The wire text of a channel message, rejoined from its stored lines with the
// prefix stripped, when it is MECP. False for anything else or a line that has
// scrolled out of the backlog.
static bool mecpRawTextForPacket(uint32_t packetId, char *out, size_t cap) {
    if (packetId == 0 || !out || cap == 0) return false;
    size_t w = 0;
    bool found = false;
    out[0] = '\0';
    for (int row = 0; row < MAX_MSG_LINES; row++) {
        const DisplayLine *dl = Channels.getLine(s_activeChannel, row);
        if (!dl) break;
        if (shouldHideChatLine(dl->text)) continue;
        if (dl->packetId != packetId) {
            if (found) break;
            continue;
        }
        const char *seg = found ? dl->text : chatStripPrefix(dl->text);
        while (found && *seg == ' ') seg++;
        if (found && w + 1 < cap) out[w++] = ' ';
        w += utf8util::copyTruncate(out + w, cap - w, seg);
        found = true;
        if (w + 1 >= cap) break;
    }
    return found && mecp::looksLikeMecp(out);
}
#endif  // HAS_MESSAGE_ACTIONS

