#include "channel_mgr.h"
#include "mqtt_bridge.h"
#include "global_channel.h"
#include "live_feed.h"
#include "live_util.h"
#include "mesh_radio.h"
#include "hal/display.h"
#include "debug_flags.h"
#include "battery_util.h"
#include "utf8_utils.h"
#include "esp_heap_caps.h"
#include "xeddsa_sig.h"
#include "esp_mac.h"
#include "storage.h"
#include "mesh_beacon.h"
#include "licensed_mode.h"
#include "core/core_events.h"
#include <time.h>
#include <stdlib.h>

namespace {
constexpr const char *kChanPersistDir = "/camillia/channels";
constexpr int kPersistMaxLines = 100;
constexpr int kLiveHistoryMaxLines = 50;

// Debounce window. A snapshot costs a full rewrite of up to kPersistMaxLines
// however little changed, so the aim is to spend one write per burst of
// activity rather than one per rendered line. kPersistQuietMs is long enough to
// cover the wrapped lines of a single message and the ACK that follows a moment
// later; kPersistMaxAgeMs bounds how long a busy channel can defer its write,
// so sustained traffic still lands on storage at a predictable cadence.
constexpr uint32_t kPersistQuietMs  = 1500;
constexpr uint32_t kPersistMaxAgeMs = 15000;

static int channelHistoryLimit(int chanIdx) {
    if (chanIdx == CHAN_LIVE) return kLiveHistoryMaxLines;
    return MAX_MSG_LINES;
}

// Mesh slots and Global keep history on storage; DM and Live do not. Global's
// file is ch<CHAN_GLOBAL>.log, an index older firmware never read, so the
// mesh files and their format are untouched.
static inline bool persistedChannel(int chanIdx) {
    return gch::persistsHistory(chanIdx, MESH_CHANNELS, CHAN_GLOBAL);
}

static void channelPersistPath(int chanIdx, char *out, size_t outLen) {
    snprintf(out, outLen, "%s/ch%d.log", kChanPersistDir, chanIdx);
}

// Staging path for the write-then-rename in _persistChannel(). Recovered by
// loadPersisted() when power was lost between the two.
static void channelPersistTmpPath(int chanIdx, char *out, size_t outLen) {
    snprintf(out, outLen, "%s/ch%d.tmp", kChanPersistDir, chanIdx);
}

static inline bool isUtf8Continuation(uint8_t b) {
    return (b & 0xC0u) == 0x80u;
}

// Returns a byte count <= maxBytes that does not split a UTF-8 sequence.
static int utf8TakeNoSplit(const char *text, int pos, int textLen, int maxBytes) {
    if (!text || maxBytes <= 0 || pos >= textLen) return 0;
    int take = min(textLen - pos, maxBytes);
    while (take > 0 && (pos + take) < textLen
           && isUtf8Continuation((uint8_t)text[pos + take])) {
        take--;
    }
    if (take <= 0) take = min(1, textLen - pos);  // fallback for malformed input
    return take;
}
}

ChannelMgr Channels;

static DisplayLine *allocChannelLines() {
#if defined(DEVICE_CARDPUTER_LORA_HAT)
    return (DisplayLine *)malloc(MAX_MSG_LINES * sizeof(DisplayLine));
#else
    DisplayLine *lines = (DisplayLine *)heap_caps_malloc(
        MAX_MSG_LINES * sizeof(DisplayLine),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (lines) return lines;
    Serial.println("[chanmgr] PSRAM alloc failed, falling back to DRAM");
    return (DisplayLine *)malloc(MAX_MSG_LINES * sizeof(DisplayLine));
#endif
}

void ChannelMgr::init() {
    memset(_pending, 0, sizeof(_pending));
    for (int i = 0; i < MAX_CHANNELS; i++) {
        _chans[i].name      = CHANNEL_KEYS[i].name;
        _chans[i].count     = 0;
        _chans[i].scrollOff = 0;
        _chans[i].revision  = 0;
        _chans[i].freshSeq  = 0;
        _chans[i].unread    = false;
        _chans[i].lines = allocChannelLines();
        _chans[i].active = (_chans[i].lines != nullptr);
        if (!_chans[i].lines) {
            Serial.printf("[chanmgr] alloc failed for ch%d\n", i);
        }
    }
    setActive(0);
}

void ChannelMgr::setActive(int idx) {
    if (idx < 0 || idx >= MAX_CHANNELS) return;
    _active = idx;
    _chans[idx].unread    = false;
    _chans[idx].scrollOff = 0;   // snap to latest-at-top
}

void ChannelMgr::clearChannel(int idx) {
    if (idx < 0 || idx >= MAX_CHANNELS) return;
    _chans[idx].count = 0;
    _chans[idx].scrollOff = 0;
    _chans[idx].unread = false;
    _chans[idx].revision++;
}

void ChannelMgr::clearAllMessages(bool clearPersisted) {
    memset(_pending, 0, sizeof(_pending));
    for (int i = 0; i < MAX_CHANNELS; i++) {
        clearChannel(i);
    }

#if HAS_FILE_STORAGE
    if (!clearPersisted) {
        // Buffers are empty now, so let the debounce write that emptiness out
        // rather than leaving the old snapshot to reappear on next boot.
        for (int chanIdx = 0; chanIdx < MAX_CHANNELS; chanIdx++) _markPersistDirty(chanIdx);
        return;
    }

    // Files are about to go; drop the marks first so nothing gets written back
    // out behind the deletion.
    memset(_dirtySinceMs, 0, sizeof(_dirtySinceMs));
    memset(_dirtyTouchedMs, 0, sizeof(_dirtyTouchedMs));

    storageOnWriter([] {
        for (int chanIdx = 0; chanIdx < MAX_CHANNELS; chanIdx++) {
            if (!persistedChannel(chanIdx)) continue;
            char path[48];
            channelPersistPath(chanIdx, path, sizeof(path));
            if (storageFs().exists(path)) storageFs().remove(path);
            // Staged snapshots too, or loadPersisted()'s recovery would restore
            // one of them on the next boot after a wipe.
            channelPersistTmpPath(chanIdx, path, sizeof(path));
            if (storageFs().exists(path)) storageFs().remove(path);
        }
        if (storageFs().exists(kChanPersistDir)) {
            (void)storageFs().rmdir(kChanPersistDir);
        }
    });
    _persistDirReady = false;
#else
    (void)clearPersisted;
#endif
}

size_t ChannelMgr::releaseBuffers() {
    // Before the lines go away, not after: a debounced snapshot still owed to
    // storage reads out of these buffers, and restoreBuffers() reloads from the
    // file. Skipping this would silently drop the last few seconds of chat every
    // time Cardputer opened web config.
    flushPersistence();

    size_t freed = 0;
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (_chans[i].lines) {
            free(_chans[i].lines);
            _chans[i].lines = nullptr;
            freed += MAX_MSG_LINES * sizeof(DisplayLine);
        }
        _chans[i].count     = 0;
        _chans[i].scrollOff = 0;
        _chans[i].revision++;
        _chans[i].unread    = false;
        _chans[i].active    = false;
    }
    // Pending ACK entries point at line slots we just freed; drop them.
    memset(_pending, 0, sizeof(_pending));
    return freed;
}

void ChannelMgr::restoreBuffers() {
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (_chans[i].lines) continue;
        _chans[i].lines     = allocChannelLines();
        _chans[i].active    = (_chans[i].lines != nullptr);
        _chans[i].count     = 0;
        _chans[i].scrollOff = 0;
        _chans[i].revision++;
    }
    // Repopulate scrollback from SD if persistence is available (no-op otherwise).
    loadPersisted();
}

void ChannelMgr::nextChannel() { setActive((_active + 1) % MAX_CHANNELS); }
void ChannelMgr::prevChannel() { setActive((_active + MAX_CHANNELS - 1) % MAX_CHANNELS); }

void ChannelMgr::_pushLine(int chanIdx, Channel &ch, const char *text, uint16_t color,
                            uint32_t packetId, DisplayLine::AckState ack,
                            uint32_t epoch, uint32_t senderNodeId) {
    if (!ch.lines) return;
    int idx = ch.count % MAX_MSG_LINES;
    DisplayLine &dl = ch.lines[idx];
    utf8util::copyTruncate(dl.text, sizeof(dl.text), text);
    dl.color        = color;
    dl.packetId     = packetId;
    dl.ack          = ack;
    dl.epoch        = epoch;
    dl.senderNodeId = senderNodeId;
    dl.fresh        = _pushFresh;
    dl.viaMqtt      = _pushViaMqtt;
    dl.replyId      = _pushReplyId;
    dl.reaction     = _pushReaction;
    if (_pushFresh) ch.freshSeq++;
    ch.count++;
    ch.revision++;

    // Marks only. A wrapped message calls this once per rendered line, and each
    // snapshot rewrites the whole bounded history — writing here made one
    // message cost several full-file rewrites.
    _markPersistDirty(chanIdx);
}

int ChannelMgr::addMessage(int chanIdx, const char *prefix, const char *text,
                            uint16_t color, uint32_t packetId, bool trackAck,
                            uint32_t senderNodeId, bool fresh, bool viaMqtt,
                            uint32_t replyId, bool reaction) {
    if (chanIdx < 0 || chanIdx >= MAX_CHANNELS) return -1;
    if (!_chans[chanIdx].lines) return -1;
    int firstLine = _chans[chanIdx].count;
    // Snapshot the wall-clock time once per logical message so every wrapped
    // line shares the same date for chat date markers.
    time_t nowEpoch = time(nullptr);
    uint32_t epoch = (nowEpoch >= 1700000000) ? (uint32_t)nowEpoch : 0;
    _pushFresh = fresh;
    _pushViaMqtt = viaMqtt;
    _pushReplyId = replyId;
    _pushReaction = reaction && replyId != 0;
    _wordWrap(chanIdx, prefix, text, color, packetId, trackAck, epoch, senderNodeId);
    _pushFresh = false;
    _pushViaMqtt = false;
    _pushReplyId = 0;
    _pushReaction = false;
    if (chanIdx != _active) _chans[chanIdx].unread = true;
    return firstLine;
}

bool ChannelMgr::hasMessage(int chanIdx, uint32_t fromNodeId, uint32_t packetId) const {
    if (chanIdx < 0 || chanIdx >= MAX_CHANNELS || packetId == 0) return false;
    const Channel &ch = _chans[chanIdx];
    if (!ch.lines) return false;
    for (int i = max(0, ch.count - MAX_MSG_LINES); i < ch.count; i++) {
        const DisplayLine &dl = ch.lines[i % MAX_MSG_LINES];
        if (dl.packetId == packetId && dl.senderNodeId == fromNodeId) return true;
    }
    return false;
}

bool ChannelMgr::newestReceived(int chanIdx, uint32_t myNodeId, uint32_t &fromNodeId,
                                uint32_t &packetId) const {
    if (chanIdx < 0 || chanIdx >= MAX_CHANNELS) return false;
    const Channel &ch = _chans[chanIdx];
    if (!ch.lines) return false;
    for (int i = ch.count - 1; i >= max(0, ch.count - MAX_MSG_LINES); i--) {
        const DisplayLine &dl = ch.lines[i % MAX_MSG_LINES];
        if (dl.packetId && dl.senderNodeId && dl.senderNodeId != myNodeId) {
            fromNodeId = dl.senderNodeId;
            packetId = dl.packetId;
            return true;
        }
    }
    return false;
}

int ChannelMgr::insertMessageByEpoch(int chanIdx, const char *prefix, const char *text,
                                     uint16_t color, uint32_t packetId,
                                     uint32_t senderNodeId, uint32_t epoch, bool fresh) {
    if (chanIdx < 0 || chanIdx >= MAX_CHANNELS) return -1;
    Channel &ch = _chans[chanIdx];
    if (!ch.lines) return -1;

    // Where it belongs, among the lines held before it is added: in front of the
    // first message (its first line) that is later than it.
    const int before = ch.count;
    const int oldest = max(0, before - MAX_MSG_LINES);
    int pos = before;
    if (epoch) {
        for (int i = oldest; i < before; i++) {
            const DisplayLine &dl = ch.lines[i % MAX_MSG_LINES];
            bool starts = (i == oldest) || dl.packetId == 0;
            if (!starts) {
                const DisplayLine &prev = ch.lines[(i - 1) % MAX_MSG_LINES];
                starts = prev.packetId != dl.packetId || prev.senderNodeId != dl.senderNodeId ||
                         prev.epoch != dl.epoch;
            }
            if (starts && dl.epoch > epoch) { pos = i; break; }
        }
    }

    _pushFresh = fresh;
    _wordWrap(chanIdx, prefix, text, color, packetId, false, epoch, senderNodeId);
    _pushFresh = false;
    const int added = ch.count - before;
    if (chanIdx != _active) ch.unread = true;
    if (added <= 0 || pos >= before) return before;

    // Appending may have pushed the oldest lines out of the ring; the insert point
    // cannot be older than what is still held.
    pos = max(pos, ch.count - MAX_MSG_LINES);
    if (pos >= before) return before;

    // Rotate [pos, count) right by `added`: the new lines move to pos, later lines up.
    DisplayLine *tmp = (DisplayLine *)malloc(sizeof(DisplayLine) * (size_t)added);
    if (!tmp) return before;   // out of memory: leave it at the bottom
    for (int k = 0; k < added; k++) tmp[k] = ch.lines[(before + k) % MAX_MSG_LINES];
    for (int i = before - 1; i >= pos; i--)
        ch.lines[(i + added) % MAX_MSG_LINES] = ch.lines[i % MAX_MSG_LINES];
    for (int k = 0; k < added; k++) ch.lines[(pos + k) % MAX_MSG_LINES] = tmp[k];
    free(tmp);

    for (int p = 0; p < MAX_PENDING_ACK; p++) {
        PendingAck &pa = _pending[p];
        if (pa.active && pa.chanIdx == chanIdx && pa.lineIdx >= pos) pa.lineIdx += added;
    }
    ch.revision++;
    _markPersistDirty(chanIdx);
    return pos;
}

void ChannelMgr::_wordWrap(int chanIdx, const char *prefix, const char *text,
                             uint16_t color, uint32_t packetId, bool trackAck,
                             uint32_t epoch, uint32_t senderNodeId) {
    Channel &ch = _chans[chanIdx];
    if (!ch.lines) return;
    char line[MSG_CHARS + 1];
    static constexpr int MAX_WRAP_LINES = 64;
    uint16_t segPos[MAX_WRAP_LINES];
    uint16_t segLen[MAX_WRAP_LINES];
    int segCount = 0;
    int  prefixLen = strlen(prefix);
    int  textLen   = strlen(text);
    int  pos       = 0;          // position in text
    bool firstLine = true;
    const int CONT_INDENT = 2;   // spaces for continuation lines

    // Preserve existing behavior for empty message bodies.
    if (textLen == 0) {
        if (prefixLen > 0) {
            int copy = min(prefixLen, MSG_CHARS);
            memcpy(line, prefix, copy);
            line[copy] = '\0';
        } else {
            line[0] = '\0';
        }
        DisplayLine::AckState ack = (packetId && trackAck)
            ? DisplayLine::PENDING
            : DisplayLine::NONE;
        _pushLine(chanIdx, ch, line, color, packetId, ack, epoch, senderNodeId);
        return;
    }

    while (pos < textLen) {
        int lineStart = firstLine ? prefixLen : CONT_INDENT;
        int avail     = MSG_CHARS - lineStart;
#if defined(DEVICE_TDECK)
        // T-Deck chat is full-width; keep only a small safety margin for
        // proportional glyphs near the right edge.
        avail -= 2;
#endif
        if (avail <= 0) avail = 1;

        int remaining = textLen - pos;
        int take = utf8TakeNoSplit(text, pos, textLen, avail);

        // Don't break in the middle of a word if possible
        if (take < remaining && take > 0) {
            int bp = take;
            while (bp > 0 && text[pos + bp] != ' ' && text[pos + bp - 1] != ' ')
                bp--;
            if (bp > 0) take = utf8TakeNoSplit(text, pos, textLen, bp);
        }

        // Avoid wasting wrap width on trailing spaces.
        while (take > 0 && text[pos + take - 1] == ' ') {
            take--;
        }
        if (take <= 0) {
            while (pos < textLen && text[pos] == ' ') pos++;
            continue;
        }

        if (segCount < MAX_WRAP_LINES) {
            segPos[segCount] = (uint16_t)pos;
            segLen[segCount] = (uint16_t)take;
            segCount++;
        }

        pos += take;
        while (pos < textLen && text[pos] == ' ') pos++; // skip all spaces after wrap
        firstLine = false;
    }

    // UI is newest-at-top; push wrapped lines in reverse so each long message
    // still reads top-down (first line first, continuation lines below).
    for (int i = segCount - 1; i >= 0; i--) {
        int w = 0;
        if (i == 0) {
            int pCopy = min(prefixLen, MSG_CHARS);
            if (pCopy > 0) {
                memcpy(line + w, prefix, pCopy);
                w += pCopy;
            }
        } else {
            int pad = min(CONT_INDENT, MSG_CHARS);
            for (int s = 0; s < pad; s++) line[w++] = ' ';
        }

        int room = MSG_CHARS - w;
        int copy = min((int)segLen[i], room);
        if (copy > 0) {
            memcpy(line + w, text + segPos[i], copy);
            w += copy;
        }
        line[w] = '\0';

        bool logicalFirst = (i == 0);
        DisplayLine::AckState ack = (logicalFirst && packetId && trackAck)
            ? DisplayLine::PENDING
            : DisplayLine::NONE;
        _pushLine(chanIdx, ch, line, color, packetId, ack, epoch, senderNodeId);
    }
}

void ChannelMgr::beginPersistence() {
#if HAS_FILE_STORAGE
    _persistReady = true;
#else
    _persistReady = false;
#endif
}

void ChannelMgr::_persistChannel(int chanIdx, const Channel &ch) {
#if HAS_FILE_STORAGE
    if (!ch.lines) return;
    // See storageCallOnWriter(): off the display's core on the T-Display P4.
    storageOnWriter([&] { _persistChannelNow(chanIdx, ch); });
#else
    (void)chanIdx;
    (void)ch;
#endif
}

void ChannelMgr::_persistChannelNow(int chanIdx, const Channel &ch) {
#if HAS_FILE_STORAGE
    if (!_persistDirReady) {
        (void)storageFs().mkdir("/camillia");
        (void)storageFs().mkdir(kChanPersistDir);
        _persistDirReady = true;
    }

    char path[48];
    char tmpPath[48];
    channelPersistPath(chanIdx, path, sizeof(path));
    channelPersistTmpPath(chanIdx, tmpPath, sizeof(tmpPath));

    // Rewrite a bounded snapshot to keep storage and restore behavior
    // predictable — but stage it under .tmp and only swap it into place once it
    // is completely written and closed. Truncating the live file first (what
    // this used to do) left a window on every single write where a power cut
    // took the whole transcript with it, rather than the previous snapshot
    // simply surviving.
    // exists() first: a leftover staged file is the rare case, and Arduino's VFS
    // layer logs removing a file that is not there at error level. Unguarded,
    // the normal path prints an alarming "does not exist" line on every channel
    // save — noise that reads like a storage fault while nothing is wrong.
    if (storageFs().exists(tmpPath)) storageFs().remove(tmpPath);
    File f = storageFs().open(tmpPath, FILE_WRITE);
    if (!f) return;

    int stored = min(ch.count, MAX_MSG_LINES);
    if (stored <= 0) {
        // Nothing to keep: drop the staged file and the snapshot together, so an
        // emptied channel does not restore its old contents on next boot.
        f.close();
        storageFs().remove(tmpPath);
        storageFs().remove(path);
        return;
    }
    int keep = min(stored, kPersistMaxLines);
    int oldest = ch.count - stored;
    int first = ch.count - keep;
    if (first < oldest) first = oldest;

    for (int lineIdx = first; lineIdx < ch.count; lineIdx++) {
        const DisplayLine &dl = ch.lines[lineIdx % MAX_MSG_LINES];
        char text[MSG_CHARS + 1];
        utf8util::copyTruncate(text, sizeof(text), dl.text);
        for (int i = 0; text[i]; i++) {
            if (text[i] == '\n' || text[i] == '\r') text[i] = ' ';
        }

        // The reply link rides in the ack field as "ack,replyId,reaction": the
        // text is the last field and may itself hold '|', so a new field
        // cannot go after it, and a reader that predates this stops its
        // strtoul() at the comma and still reads the ack.
        char ackField[24];
        if (dl.replyId) {
            snprintf(ackField, sizeof(ackField), "%u,%08lX,%u", (unsigned)dl.ack,
                     (unsigned long)dl.replyId, dl.reaction ? 1u : 0u);
        } else {
            snprintf(ackField, sizeof(ackField), "%u", (unsigned)dl.ack);
        }
        f.printf("%04X|%08lX|%s|%08lX|%08lX|%s\n",
                 (unsigned)dl.color,
                 (unsigned long)dl.packetId,
                 ackField,
                 (unsigned long)dl.epoch,
                 (unsigned long)dl.senderNodeId,
                 text);
    }
    f.close();

    // Swap the finished snapshot in. FAT rename() refuses an existing
    // destination, so the old file goes first; that leaves a much smaller window
    // than truncate-and-write did, and loadPersisted() recovers from it by
    // adopting the staged file when the log is missing.
    storageFs().remove(path);
    if (!storageFs().rename(tmpPath, path)) {
        debugLogMessages("[chanmgr] ch%d snapshot rename failed\n", chanIdx);
    }
#else
    (void)chanIdx;
    (void)ch;
#endif
}

void ChannelMgr::_markPersistDirty(int chanIdx) {
    if (!persistedChannel(chanIdx)) return;
    if (!_persistReady || _persistLoading) return;
    uint32_t now = millis();
    // millis() == 0 only in the first millisecond after boot, before persistence
    // is even up; nudging it keeps 0 unambiguously meaning "clean".
    if (now == 0) now = 1;
    if (_dirtySinceMs[chanIdx] == 0) _dirtySinceMs[chanIdx] = now;
    _dirtyTouchedMs[chanIdx] = now;
}

bool ChannelMgr::persistenceDirty() const {
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (_dirtySinceMs[i] != 0) return true;
    }
    return false;
}

void ChannelMgr::servicePersistence(uint32_t nowMs, bool inputIdle) {
    if (!_persistReady || _persistLoading) return;
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (_dirtySinceMs[i] == 0) continue;
        bool quiet = (uint32_t)(nowMs - _dirtyTouchedMs[i]) >= kPersistQuietMs;
        bool stale = (uint32_t)(nowMs - _dirtySinceMs[i]) >= kPersistMaxAgeMs;
        if (!quiet && !stale) continue;
        // Hold the bus while the user is mid-interaction; the deadline still
        // wins, so a long scroll delays this write rather than cancelling it.
        if (!inputIdle && !stale) continue;
        _persistChannel(i, _chans[i]);
        _dirtySinceMs[i] = 0;
        // One channel per pass: each write is a full snapshot over shared SPI,
        // and doing several back to back is exactly the loop stall this change
        // exists to avoid. The rest keep their dirty marks for the next pass.
        return;
    }
}

void ChannelMgr::flushPersistence() {
    if (!_persistReady || _persistLoading) return;
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (_dirtySinceMs[i] == 0) continue;
        _persistChannel(i, _chans[i]);
        _dirtySinceMs[i] = 0;
    }
}

void ChannelMgr::setSenderRemap(uint32_t fromNodeId, uint32_t toNodeId) {
    if (fromNodeId == 0 || toNodeId == 0 || fromNodeId == toNodeId) {
        _remapFromNodeId = 0;
        _remapToNodeId = 0;
        return;
    }
    _remapFromNodeId = fromNodeId;
    _remapToNodeId = toNodeId;
}

void ChannelMgr::loadPersisted() {
#if HAS_FILE_STORAGE
    if (!_persistReady) return;

    // One directory pass instead of two exists() probes per channel.
    //
    // On a LittleFS board a miss is a failed open that the VFS layer charges for
    // and logs, and a device with no stored history misses on every single one:
    // twenty of them measured ~330 ms of boot on the Heltec. Listing the folder
    // costs one open no matter how empty it is. (Same fix, and the same reason,
    // as the state-map cache scan in web_config.cpp.)
    bool haveLog[MAX_CHANNELS] = {};
    bool haveTmp[MAX_CHANNELS] = {};
    {
        File dir = storageFs().open(kChanPersistDir);
        if (dir && dir.isDirectory()) {
            for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
                const char *nm = f.name();
                if (!nm) { f.close(); continue; }
                const char *base = nm;
                for (const char *p2 = nm; *p2; p2++) {
                    if (*p2 == '/') base = p2 + 1;
                }
                // "ch<N>.log" or "ch<N>.tmp"; anything else is not ours.
                if (base[0] != 'c' || base[1] != 'h') { f.close(); continue; }
                int idx = 0;
                const char *d = base + 2;
                if (*d < '0' || *d > '9') { f.close(); continue; }
                while (*d >= '0' && *d <= '9') { idx = idx * 10 + (*d - '0'); d++; }
                if (persistedChannel(idx)) {
                    if (strcmp(d, ".log") == 0) haveLog[idx] = true;
                    else if (strcmp(d, ".tmp") == 0) haveTmp[idx] = true;
                }
                f.close();
            }
        }
        if (dir) dir.close();
    }

    _persistLoading = true;
    for (int chanIdx = 0; chanIdx < MAX_CHANNELS; chanIdx++) {
        if (!persistedChannel(chanIdx)) continue;
        if (!_chans[chanIdx].lines) continue;
        char path[48];
        char tmpPath[48];
        channelPersistPath(chanIdx, path, sizeof(path));
        channelPersistTmpPath(chanIdx, tmpPath, sizeof(tmpPath));

        // Crash recovery for _persistChannel()'s stage-and-rename. Power lost
        // between the remove and the rename leaves the finished snapshot sitting
        // under .tmp with no log beside it; promote it. A .tmp alongside an
        // intact log is instead a write that died before it finished — that one
        // is incomplete, so the log wins and the leftover is dropped.
        if (haveTmp[chanIdx]) {
            if (!haveLog[chanIdx]) {
                if (storageFs().rename(tmpPath, path)) {
                    haveLog[chanIdx] = true;   // it is the log now
                    debugLogMessages("[chanmgr] ch%d recovered staged snapshot\n", chanIdx);
                }
            } else {
                storageFs().remove(tmpPath);
            }
        }
        if (!haveLog[chanIdx]) continue;

        int totalLines = 0;
        {
            File countFile = storageFs().open(path, FILE_READ);
            if (!countFile) continue;
            while (countFile.available()) {
                int c = countFile.read();
                if (c == '\n') totalLines++;
            }
            countFile.close();
        }
        int skipLines = max(0, totalLines - kPersistMaxLines);

        File f = storageFs().open(path, FILE_READ);
        if (!f) continue;

        char line[192];
        int lineNo = 0;
        while (f.available()) {
            size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
            line[n] = '\0';
            if (n == 0) continue;
            lineNo++;
            if (lineNo <= skipLines) continue;

            while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n')) {
                line[n - 1] = '\0';
                n--;
            }
            if (n == 0) continue;

            char *sep1 = strchr(line, '|');
            if (!sep1) continue;
            *sep1 = '\0';
            uint16_t color = (uint16_t)strtoul(line, nullptr, 16);

            char *rest = sep1 + 1;
            char *sep2 = strchr(rest, '|');
            if (!sep2) {
                // Backward-compatible format: color|text
                const char *text = rest;
                if (!text[0]) continue;
                _pushLine(chanIdx, _chans[chanIdx], text, color, 0,
                          DisplayLine::NONE, 0, 0);
                continue;
            }

            *sep2 = '\0';
            char *sep3 = strchr(sep2 + 1, '|');
            if (!sep3) continue;
            *sep3 = '\0';

            uint32_t packetId = (uint32_t)strtoul(rest, nullptr, 16);
            char *ackEnd = nullptr;
            uint8_t ackRaw = (uint8_t)strtoul(sep2 + 1, &ackEnd, 10);
            if (ackRaw > DisplayLine::TX_FAILED) ackRaw = DisplayLine::NONE;
            uint32_t replyId = 0;
            bool reaction = false;
            if (ackEnd && *ackEnd == ',') {
                char *replyEnd = nullptr;
                replyId = (uint32_t)strtoul(ackEnd + 1, &replyEnd, 16);
                if (replyEnd && *replyEnd == ',') reaction = strtoul(replyEnd + 1, nullptr, 10) != 0;
            }

            // Format may be any of:
            //   color|packetId|ack|text                    (legacy, no epoch)
            //   color|packetId|ack|epoch|text              (no sender)
            //   color|packetId|ack|epoch|sender|text       (current)
            const char *rest2 = sep3 + 1;
            uint32_t epoch = 0;
            uint32_t senderNodeId = 0;
            const char *text = rest2;
            char *sep4 = strchr((char *)rest2, '|');
            if (sep4) {
                *sep4 = '\0';
                epoch = (uint32_t)strtoul(rest2, nullptr, 16);
                const char *afterEpoch = sep4 + 1;
                char *sep5 = strchr((char *)afterEpoch, '|');
                if (sep5) {
                    *sep5 = '\0';
                    senderNodeId = (uint32_t)strtoul(afterEpoch, nullptr, 16);
                    // Rewritten on the way in rather than by editing the log:
                    // the next save writes the whole channel back out anyway, so
                    // the file heals itself without a migration pass that could
                    // fail halfway and leave history half-attributed.
                    if (_remapFromNodeId && senderNodeId == _remapFromNodeId) {
                        senderNodeId = _remapToNodeId;
                    }
                    text = sep5 + 1;
                } else {
                    text = afterEpoch;
                }
            }
            if (!text[0]) continue;

            _pushReplyId = replyId;
            _pushReaction = reaction && replyId != 0;
            _pushLine(chanIdx, _chans[chanIdx], text, color,
                      packetId, (DisplayLine::AckState)ackRaw, epoch, senderNodeId);
            _pushReplyId = 0;
            _pushReaction = false;
        }

        f.close();
    }
    _persistLoading = false;
#endif
}

bool ChannelMgr::clearFresh(int chanIdx) {
    if (chanIdx < 0 || chanIdx >= MAX_CHANNELS) return false;
    Channel &ch = _chans[chanIdx];
    if (!ch.lines) return false;
    bool changed = false;
    for (int i = max(0, ch.count - MAX_MSG_LINES); i < ch.count; i++) {
        DisplayLine &dl = ch.lines[i % MAX_MSG_LINES];
        if (dl.fresh) { dl.fresh = false; changed = true; }
    }
    if (changed) ch.revision++;   // the chat view's cache keys on this
    return changed;
}

const DisplayLine *ChannelMgr::getLine(int chanIdx, int row) const {
    if (chanIdx < 0 || chanIdx >= MAX_CHANNELS) return nullptr;
    const Channel &ch = _chans[chanIdx];
    if (!ch.lines) return nullptr;
    int total = ch.count;
    if (total == 0) return nullptr;
    // row 0 = newest visible line at the top; larger rows are older lines.
    int stored = min(total, min(MAX_MSG_LINES, channelHistoryLimit(chanIdx)));
    int oldest = total - stored;
    int newest = total - 1 - ch.scrollOff;
    if (newest < oldest) return nullptr;
    int lineIdx = newest - row;
    if (lineIdx < oldest || lineIdx >= total) return nullptr;
    return &ch.lines[lineIdx % MAX_MSG_LINES];
}

// Stamp a state onto every wrapped line of one message, without touching the
// pending record. Split out of setAckState() so the broadcast settle in
// expireAcks() can show ACKED_RELAY while continuing to wait for a real ACK.
// Callers must only invoke this on an actual state change: it bumps the channel
// revision (a redraw) and rewrites the persisted channel.
void ChannelMgr::_applyAckToLines(int chanIdx, uint32_t packetId, DisplayLine::AckState state) {
    if (chanIdx < 0 || chanIdx >= MESH_CHANNELS) return;
    static_assert((int)DisplayLine::TX_FAILED == (int)core::AckState::TxFailed,
                  "DisplayLine::AckState must match core::AckState");
    // Emitted whether or not the line is still in the buffer: other front ends
    // keep their own history.
    core::emitAckChanged(packetId, false, (core::AckState)state);
    Channel &ch = _chans[chanIdx];
    if (!ch.lines) return;

    // Update every wrapped line for this packet so ACK color/status applies to
    // the full message block, not just the first segment.
    bool updated = false;
    for (int j = 0; j < min(ch.count, MAX_MSG_LINES); j++) {
        if (ch.lines[j].packetId == packetId) {
            ch.lines[j].ack = state;
            updated = true;
        }
    }
    if (updated) ch.revision++;
    // An ACK usually lands within the debounce window of the message it
    // acknowledges, so coalescing here typically folds the send and its ACK into
    // a single write. The final state still reaches storage — the mark is only
    // cleared once a snapshot has actually been written.
    if (updated) _markPersistDirty(chanIdx);
}

void ChannelMgr::setAckState(uint32_t packetId, DisplayLine::AckState state) {
    // Find pending ack entry
    for (int i = 0; i < MAX_PENDING_ACK; i++) {
        if (_pending[i].active && _pending[i].packetId == packetId) {
            _pending[i].active = false;
            _applyAckToLines(_pending[i].chanIdx, packetId, state);
            return;
        }
    }
}

bool ChannelMgr::setAckStateFrom(uint32_t packetId, uint32_t fromNodeId) {
    for (int i = 0; i < MAX_PENDING_ACK; i++) {
        if (_pending[i].active && _pending[i].packetId == packetId) {
            if (_pending[i].destNodeId == 0xFFFFFFFF) {
                // Channel text goes out as a broadcast with want_ack set, so
                // there is no single addressee to compare against — but a node
                // did return an explicit routing ACK, which is strictly more
                // than the settle window in expireAcks() infers. Promote it.
                // The settle exists to avoid claiming delivery with no ACK at
                // all; honouring a real one is what it was protecting.
                setAckState(packetId, DisplayLine::ACKED);
            } else {
                bool isDirect = (_pending[i].destNodeId == fromNodeId);
                setAckState(packetId, isDirect ? DisplayLine::ACKED : DisplayLine::ACKED_RELAY);
            }
            return true;
        }
    }
    return false;
}

bool ChannelMgr::expireAcks() {
    uint32_t now = millis();
    bool changed = false;
    static constexpr uint32_t kBroadcastConfirmMs = 1500;
    // How long a broadcast keeps its slot waiting for an ACK that may upgrade it.
    static constexpr uint32_t kBroadcastAckWaitMs = 15000;
    for (int i = 0; i < MAX_PENDING_ACK; i++) {
        if (!_pending[i].active) continue;
        uint32_t ageMs = now - _pending[i].sentMs;
        if (_pending[i].destNodeId == 0xFFFFFFFF) {
            // Channel text is broadcast; many peers do not return explicit routing ACKs.
            // After a short settle window, move to a softer relay-style status.
            // Avoid showing hard-delivered green when no explicit routing ACK exists.
            if (!_pending[i].softAcked && ageMs > kBroadcastConfirmMs) {
                _applyAckToLines(_pending[i].chanIdx, _pending[i].packetId,
                                 DisplayLine::ACKED_RELAY);
                _pending[i].softAcked = true;
                changed = true;
            }
            // Keep waiting after the settle rather than retiring the record.
            // 1500 ms is shorter than a LongFast round trip, so finalising here
            // meant setAckStateFrom() found nothing to match and every genuine
            // ACK was dropped on the floor. The line already reads ACKED_RELAY;
            // a real ACK arriving now upgrades it to ACKED.
            //
            // Its own window rather than ACK_TIMEOUT_MS: that constant is sized
            // for a peer's full retransmission schedule, but an ACK to our
            // broadcast is one round trip from a node that already has the
            // message — seconds, not a minute. Holding records for 60 s would
            // put real pressure on an 8-entry table for no added coverage.
            if (ageMs > kBroadcastAckWaitMs) {
                // Give up quietly: no ACK was owed, so silence is not a failure
                // and the line keeps the relay-style status it already has.
                _pending[i].active = false;
            }
        } else {
            if (ageMs > ACK_TIMEOUT_MS) {
                setAckState(_pending[i].packetId, DisplayLine::NAKED);
                changed = true;
            }
        }
    }
    return changed;
}

// Mirror a self-originated frame to the MQTT broker, on the terms every send
// path shares: only after the radio actually took the frame, only when the user
// allows MQTT for our own traffic, only on a named channel with uplink enabled,
// and always the ciphertext that went on the air rather than the plaintext.
//
// This exists because a half-duplex LoRa radio never receives its own
// transmission, so the RX-side uplink in main_lvgl only ever mirrors packets
// heard from *other* nodes. Until this was called from the announce paths, chat
// was the one thing about this node that reached a broker: telemetry, position,
// nodeinfo and neighborinfo all set the OK_TO_MQTT bit and then had nothing
// publish them (issue #47).
//
// One helper rather than the same four lines at six call sites — the gate is
// easy to get subtly wrong, and getting it wrong leaks traffic to a broker the
// operator disabled uplink on.
static void uplinkSelfFrame(bool txOk, bool okToMqtt, int chanIdx,
                            const MeshHdr &hdr, const uint8_t *cipher, size_t cipherLen) {
    if (!txOk || !okToMqtt) return;
    if (chanIdx < 0 || chanIdx >= MESH_CHANNELS) return;
    const ChannelKey &ck = CHANNEL_KEYS[chanIdx];
    if (!ck.uplinkEnabled) return;
    // Imported channels keep their name in name_buf; ck.name is redirected there
    // on import, but resolve both so an un-imported slot still publishes under
    // its literal.
    const char *chanName = ck.name_buf[0] ? ck.name_buf : ck.name;
    if (!chanName || !chanName[0]) return;
    mqttBridgePublishRaw(hdr, cipher, cipherLen, chanName);
}

bool ChannelMgr::sendText(uint32_t myNodeId, const char *text, bool okToMqtt,
                          int chanIdx, uint32_t replyId, uint32_t emoji) {
    if (!Radio.isReady()) {
        liveFeedAddLine("T TXT B NR", TFT_RED);
        return false;
    }

    int txChan = (chanIdx >= 0 && chanIdx < MESH_CHANNELS) ? chanIdx : _active;
    if (txChan < 0 || txChan >= MESH_CHANNELS) return false;
    if (_active != txChan) setActive(txChan);

    uint32_t packetId = nextMeshPacketId();
    uint8_t  proto[256], cipher[256 + MESH_AEAD_OVERHEAD];

    uint32_t bitfield = okToMqtt ? 0x01 : 0;
    size_t protoLen = encodeTextMessage(text, proto, sizeof(proto), bitfield, replyId, emoji);
    if (protoLen == 0) return false;

    const ChannelKey &ck = CHANNEL_KEYS[txChan];
    const char *txName = ck.name_buf[0] ? ck.name_buf : ck.name;
    uint8_t effectiveKeyLen = (ck.keyLen == 1 && ck.key[0] == 0x00) ? 0 : ck.keyLen;
    debugLogMessages("[tx] ch%d name='%s' keyLen=%u effectiveKeyLen=%u hash=0x%02X\n",
                     txChan, txName ? txName : "", ck.keyLen, effectiveKeyLen, ck.hash);
    const size_t cipherLen = encryptChannelPayload(ck, packetId, myNodeId, 0xFFFFFFFF,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;

    // Build MeshHdr
    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to      = 0xFFFFFFFF;     // broadcast
    hdr.from    = myNodeId;
    hdr.id      = packetId;
    hdr.channel = CHANNEL_KEYS[txChan].hash;
    hdr.flags   = meshOriginHopFlagsForChannel(txChan, 1 << 3);   // want_ack
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);
    size_t frameLen = sizeof(hdr) + cipherLen;

    char timePrefix[12];
    liveBuildPrefix(timePrefix, sizeof(timePrefix));
    char prefix[24];
    snprintf(prefix, sizeof(prefix), "%s<me> ", timePrefix);

    if (!Radio.transmit(frame, frameLen)) {
        liveFeedAddLine("T TXT B ER", TFT_RED);
        addMessage(txChan, prefix, text, TFT_RED, packetId, false, myNodeId, false, false,
                   replyId, emoji != 0);
        Channel &ch = _chans[txChan];
        for (int j = 0; j < min(ch.count, MAX_MSG_LINES); j++) {
            if (ch.lines[j].packetId == packetId) {
                ch.lines[j].ack = DisplayLine::TX_FAILED;
            }
        }
        return false;
    }

    // Mirror our own outgoing message to MQTT when this channel is uplink-enabled
    // (published once here, not on the reliability retry below).
    uplinkSelfFrame(/*txOk=*/true, okToMqtt, txChan, hdr, cipher, cipherLen);

    // Reliability nudge for broadcast text: send one additional copy with the
    // same from:id shortly after the first TX. Receivers dedupe by from:id, so
    // this boosts delivery when the first frame is lost without duplicating chat.
    {
        const uint16_t retryDelayMs = (uint16_t)(18 + (packetId & 0x0F));
        delay(retryDelayMs);
        (void)Radio.transmit(frame, frameLen);
    }

    {
        char live[56];
        snprintf(live, sizeof(live), "T TXT B c%d %08X",
                 txChan, packetId);
        liveFeedAddLine(live, TFT_WHITE);
    }

    // Add to display first so ACK updates always have a visible line to target.
    int firstLine = addMessage(txChan, prefix, text, TFT_WHITE, packetId, true, myNodeId,
                               false, false, replyId, emoji != 0);

    // Register ACK tracking. Records now hold their slot for seconds rather than
    // until the 1.5 s settle, so a burst of chat can fill all MAX_PENDING_ACK
    // entries. Evict the oldest instead of silently dropping the new message's
    // tracking — untracked, its line would sit at PENDING ("ME") forever, since
    // nothing else ever stamps it.
    {
        int slot = -1;
        int oldest = 0;
        for (int i = 0; i < MAX_PENDING_ACK; i++) {
            if (!_pending[i].active) { slot = i; break; }
            if (_pending[i].sentMs < _pending[oldest].sentMs) oldest = i;
        }
        if (slot < 0) {
            slot = oldest;
            // The evicted message loses its chance at an ACK upgrade, so settle
            // it now rather than leaving it stuck mid-flight. Every record here
            // is a broadcast (sendText is the only registrar), so relay status
            // is the honest end state.
            if (!_pending[slot].softAcked) {
                _applyAckToLines(_pending[slot].chanIdx, _pending[slot].packetId,
                                 DisplayLine::ACKED_RELAY);
            }
        }
        _pending[slot] = { packetId, millis(), txChan, firstLine, 0xFFFFFFFF, true };
    }

    return true;
}

#if GLOBAL_CHANNEL_ENABLED
// Global frames carry hop limit and hop start 0: there is no mesh to cross,
// and a stock gateway that downlinked one must not relay it on.
static bool publishGlobalFrame(uint32_t myNodeId, uint32_t toNodeId, uint32_t packetId,
                               const uint8_t *proto, size_t protoLen) {
    const ChannelKey &ck = globalChannelKey();
    uint8_t cipher[256 + MESH_AEAD_OVERHEAD];
    const size_t cipherLen = encryptChannelPayload(ck, packetId, myNodeId, toNodeId,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;
    MeshHdr hdr = {};
    hdr.to         = toNodeId;
    hdr.from       = myNodeId;
    hdr.id         = packetId;
    hdr.channel    = ck.hash;
    hdr.flags      = 0;
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    return mqttGlobalPublish(hdr, cipher, cipherLen, gch::kChannelName);
}
#endif

bool ChannelMgr::sendGlobalText(uint32_t myNodeId, const char *text,
                                uint32_t replyId, uint32_t emoji) {
#if GLOBAL_CHANNEL_ENABLED
    if (myNodeId == 0 || !text || !text[0] || !mqttGlobalConnected()) {
        liveFeedAddLine("T TXT G NC", TFT_RED);
        return false;
    }
    uint8_t proto[256];
    // OK_TO_MQTT set: Global only exists on MQTT.
    const size_t protoLen = encodeTextMessage(text, proto, sizeof(proto), 0x01, replyId, emoji);
    if (protoLen == 0) return false;
    const uint32_t packetId = nextMeshPacketId();
    if (!publishGlobalFrame(myNodeId, 0xFFFFFFFF, packetId, proto, protoLen)) {
        liveFeedAddLine("T TXT G ER", TFT_RED);
        return false;
    }
    {
        char live[40];
        snprintf(live, sizeof(live), "T TXT G %08X", (unsigned)packetId);
        liveFeedAddLine(live, TFT_WHITE);
    }
    char timePrefix[12];
    liveBuildPrefix(timePrefix, sizeof(timePrefix));
    char prefix[24];
    snprintf(prefix, sizeof(prefix), "%s<me> ", timePrefix);
    addMessage(CHAN_GLOBAL, prefix, text, TFT_WHITE, packetId, false, myNodeId, false, false,
               replyId, emoji != 0);
    return true;
#else
    (void)myNodeId; (void)text; (void)replyId; (void)emoji;
    return false;
#endif
}

bool ChannelMgr::sendPosition(uint32_t myNodeId, int32_t latI, int32_t lonI, int32_t alt,
                              bool okToMqtt, int chanIdx, uint8_t precisionBits, bool hasAlt) {
    if (!Radio.isReady()) return false;
    if (chanIdx < 0 || chanIdx >= MESH_CHANNELS) return false;

    // Cap the precision before anything reads it. A channel anyone can decrypt
    // is a channel anyone can read a position off, so an exact fix on one is
    // public broadcast of where you are; Meshtastic 2.8 enforces the same
    // ceiling and no setting there can raise it either. Deliberately a clamp
    // and not a default: a user who set 32 keeps 32 on a channel with a real
    // key, and only loses it where the key protects nobody.
    const ChannelKey &ck = CHANNEL_KEYS[chanIdx];
    if (precisionBits > MESH_MAX_POSITION_PRECISION_PUBLIC && channelKeyIsPublic(ck)) {
        precisionBits = MESH_MAX_POSITION_PRECISION_PUBLIC;
    }

    // Coarsened here rather than at the caller: this is the only path a
    // position takes onto the air, so it is the only place that cannot be
    // bypassed by a new caller forgetting to obfuscate. latI/lonI are by value,
    // so the caller's copy — and anything it later displays locally — still
    // holds the real fix.
    applyPositionPrecision(latI, lonI, precisionBits);

    uint8_t proto[64], cipher[64 + XEDDSA_SIGNATURE_FIELD_BYTES + MESH_AEAD_OVERHEAD];
    uint32_t bitfield = okToMqtt ? 0x01 : 0;
    size_t protoLen = encodePosition(latI, lonI, alt, proto, sizeof(proto), bitfield,
                                     precisionBits, hasAlt);
    if (protoLen == 0) return false;

    uint32_t packetId = nextMeshPacketId();
    const size_t cipherLen = encryptChannelPayload(ck, packetId, myNodeId, 0xFFFFFFFF,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to      = 0xFFFFFFFF;
    hdr.from    = myNodeId;
    hdr.id      = packetId;
    hdr.channel = ck.hash;
    hdr.flags   = meshOriginHopFlagsForChannel(chanIdx);
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);

    bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);
    debugLogMessages("[position] transmit ch%d %s\n", chanIdx, ok ? "OK" : "FAILED");
    // Uplinked per channel: an announce can walk several location-sharing
    // channels, and each one carries its own uplinkEnabled flag.
    uplinkSelfFrame(ok, okToMqtt, chanIdx, hdr, cipher, cipherLen);
    {
        // Position can now go out on several channels in one announce, so the
        // channel index is part of the line — otherwise the burst reads as a
        // duplicate transmission.
        char live[56];
        snprintf(live, sizeof(live), "T POS B%d %08X %s",
                 chanIdx, packetId, ok ? "OK" : "ER");
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
}

bool ChannelMgr::sendGlobalPosition(uint32_t myNodeId, int32_t latI, int32_t lonI,
                                    int32_t alt, uint8_t precisionBits, bool hasAlt) {
#if GLOBAL_CHANNEL_ENABLED
    if (myNodeId == 0 || !mqttGlobalConnected()) return false;
    precisionBits = gch::positionPrecision(precisionBits, MESH_MAX_POSITION_PRECISION_PUBLIC);
    applyPositionPrecision(latI, lonI, precisionBits);
    uint8_t proto[64];
    const size_t protoLen = encodePosition(latI, lonI, alt, proto, sizeof(proto), 0x01,
                                           precisionBits, hasAlt);
    if (protoLen == 0) return false;
    const uint32_t packetId = nextMeshPacketId();
    const bool ok = publishGlobalFrame(myNodeId, 0xFFFFFFFF, packetId, proto, protoLen);
    debugLogMessages("[global] position %s\n", ok ? "OK" : "FAILED");
    {
        char live[48];
        snprintf(live, sizeof(live), "T POS G %08X %s", (unsigned)packetId, ok ? "OK" : "ER");
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
#else
    (void)myNodeId; (void)latI; (void)lonI; (void)alt; (void)precisionBits; (void)hasAlt;
    return false;
#endif
}

bool ChannelMgr::sendPositionRequest(uint32_t myNodeId, uint32_t toNodeId,
                                     bool okToMqtt) {
    if (!Radio.isReady()) return false;
    if (toNodeId == 0 || toNodeId == 0xFFFFFFFF) return false;

    uint32_t bitfield = okToMqtt ? 0x01 : 0;

    uint8_t proto[32], cipher[32 + MESH_AEAD_OVERHEAD];
    size_t protoLen = encodePositionRequest(proto, sizeof(proto), bitfield);
    if (protoLen == 0) return false;

    const ChannelKey &ck = CHANNEL_KEYS[0]; // LongFast
    uint32_t packetId = nextMeshPacketId();
    const size_t cipherLen = encryptChannelPayload(ck, packetId, myNodeId, toNodeId,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to      = toNodeId;
    hdr.from    = myNodeId;
    hdr.id      = packetId;
    hdr.channel = ck.hash;
    hdr.flags   = meshOriginHopFlagsForChannel(0);
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);

    bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);
    debugLogMessages("[position] request to !%08X %s\n", toNodeId, ok ? "OK" : "FAILED");
    {
        char dst[16];
        liveNodeLabel(toNodeId, dst, sizeof(dst), true);
        char live[64];
        snprintf(live, sizeof(live), "T POS U %s %08X %s",
                 dst, packetId, ok ? "OK" : "ER");
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
}

// Current Unix epoch for Telemetry.time, or 0 when the wall clock isn't synced
// (matches the >= 1700000000 validity convention used for chat timestamps).
static uint32_t telemetryEpochNow() {
    time_t now = time(nullptr);
    return (now >= 1700000000) ? (uint32_t)now : 0;
}

bool ChannelMgr::sendTelemetryDevice(uint32_t myNodeId, bool okToMqtt) {
    if (!Radio.isReady()) return false;

    uint8_t proto[80], cipher[80 + XEDDSA_SIGNATURE_FIELD_BYTES + MESH_AEAD_OVERHEAD];
    uint32_t bitfield = okToMqtt ? 0x01 : 0;
    size_t protoLen = encodeTelemetryDevice(batteryReadPercent(), batteryReadVoltage(),
                                            Radio.channelUtilPercent(), Radio.airUtilTxPercent(),
                                            (uint32_t)(millis() / 1000UL),
                                            telemetryEpochNow(),
                                            proto, sizeof(proto), bitfield);
    if (protoLen == 0) return false;

    const ChannelKey &ck = CHANNEL_KEYS[0]; // LongFast
    uint32_t packetId = nextMeshPacketId();
    const size_t cipherLen = encryptChannelPayload(ck, packetId, myNodeId, 0xFFFFFFFF,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to      = 0xFFFFFFFF;
    hdr.from    = myNodeId;
    hdr.id      = packetId;
    hdr.channel = ck.hash;
    hdr.flags   = meshOriginHopFlagsForChannel(0);
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);

    bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);
    uplinkSelfFrame(ok, okToMqtt, 0, hdr, cipher, cipherLen);
    {
        char live[56];
        snprintf(live, sizeof(live), "T TEL D %08X %s",
                 packetId, ok ? "OK" : "ER");
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
}

bool ChannelMgr::sendTelemetryEnvironment(uint32_t myNodeId,
                                          float temperatureC, float humidityPct, float pressureHpa,
                                          bool okToMqtt) {
    if (!Radio.isReady()) return false;

    uint8_t proto[96], cipher[96 + XEDDSA_SIGNATURE_FIELD_BYTES + MESH_AEAD_OVERHEAD];
    uint32_t bitfield = okToMqtt ? 0x01 : 0;
    size_t protoLen = encodeTelemetryEnvironment(temperatureC, humidityPct, pressureHpa,
                                                 telemetryEpochNow(),
                                                 proto, sizeof(proto), bitfield);
    if (protoLen == 0) return false;

    const ChannelKey &ck = CHANNEL_KEYS[0]; // LongFast
    uint32_t packetId = nextMeshPacketId();
    const size_t cipherLen = encryptChannelPayload(ck, packetId, myNodeId, 0xFFFFFFFF,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to      = 0xFFFFFFFF;
    hdr.from    = myNodeId;
    hdr.id      = packetId;
    hdr.channel = ck.hash;
    hdr.flags   = meshOriginHopFlagsForChannel(0);
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);

    bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);
    uplinkSelfFrame(ok, okToMqtt, 0, hdr, cipher, cipherLen);
    {
        char live[56];
        snprintf(live, sizeof(live), "T TEL E %08X %s",
                 packetId, ok ? "OK" : "ER");
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
}

bool ChannelMgr::sendNeighborInfo(uint32_t myNodeId,
                                  uint32_t nodeBroadcastIntervalS,
                                  const NeighborEdgeInfo *neighbors,
                                  size_t neighborCount,
                                  bool okToMqtt) {
    if (!Radio.isReady()) return false;

    uint8_t proto[224], cipher[224 + XEDDSA_SIGNATURE_FIELD_BYTES + MESH_AEAD_OVERHEAD];
    uint32_t bitfield = okToMqtt ? 0x01 : 0;
    size_t protoLen = encodeNeighborInfo(myNodeId,
                                         nodeBroadcastIntervalS,
                                         neighbors,
                                         neighborCount,
                                         proto,
                                         sizeof(proto),
                                         bitfield);
    if (protoLen == 0) return false;

    const ChannelKey &ck = CHANNEL_KEYS[0]; // LongFast
    uint32_t packetId = nextMeshPacketId();
    const size_t cipherLen = encryptChannelPayload(ck, packetId, myNodeId, 0xFFFFFFFF,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to      = 0xFFFFFFFF;
    hdr.from    = myNodeId;
    hdr.id      = packetId;
    hdr.channel = ck.hash;
    hdr.flags   = meshOriginHopFlagsForChannel(0);
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);

    bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);
    uplinkSelfFrame(ok, okToMqtt, 0, hdr, cipher, cipherLen);
    {
        char live[64];
        snprintf(live, sizeof(live), "T NBR B %08X %s",
                 packetId, ok ? "OK" : "ER");
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
}

// Rate-limit broadcast NODEINFO to at most once per 15s. The periodic announce,
// request replies, the discovery sweep and manual sends all funnel through
// sendNodeInfoFrame(), so this is the single chokepoint that keeps a device from
// flooding the mesh. Unicast replies to a requester are not throttled.
//
// File scope rather than a function-local static so callers can ask how long is
// left: being inside the window is a wait, not a failure, and a caller that
// cannot tell the two apart reports the wrong thing to the user.
static constexpr uint32_t kNodeInfoBroadcastGapMs = 15000UL;
static uint32_t sLastNodeInfoBroadcastMs = 0;

// Shared body for both NODEINFO senders. hopLimit is a parameter because the
// discovery sweep deliberately runs shorter than MESH_HOP_LIMIT; reqReply is
// resolved by the callers, which is where the "no want_response on a broadcast"
// rule and its one sanctioned exception live.
static bool sendNodeInfoFrame(uint32_t myNodeId,
                              const char *longName, const char *shortName,
                              uint32_t toNodeId, bool reqReply, uint8_t hopLimit,
                              bool okToMqtt) {
    if (!Radio.isReady()) return false;

    bool isUnicast = (toNodeId != 0xFFFFFFFF);
    if (!isUnicast && sLastNodeInfoBroadcastMs != 0 &&
        (uint32_t)(millis() - sLastNodeInfoBroadcastMs) < kNodeInfoBroadcastGapMs) {
        // Logged because this used to be the one silent refusal in the path:
        // the caller only saw false and had to guess between "throttled" and
        // "the radio would not transmit".
        debugLogMessages("[nodeinfo] broadcast held: %lums left in the 15s window\n",
                         (unsigned long)(kNodeInfoBroadcastGapMs
                                         - (millis() - sLastNodeInfoBroadcastMs)));
        return false;
    }

    // Build a MAC address consistent with myNodeId.
    // Meshtastic derives nodeId from mac[2..5], so those bytes must match.
    // Keep the real OUI in bytes [0..1] and pack the node ID into [2..5].
    uint8_t realMac[6];
    esp_read_mac(realMac, ESP_MAC_WIFI_STA);
    uint8_t mac[6] = {
        realMac[0], realMac[1],
        (uint8_t)(myNodeId >> 24),
        (uint8_t)(myNodeId >> 16),
        (uint8_t)(myNodeId >>  8),
        (uint8_t)(myNodeId      )
    };

    uint8_t proto[256], cipher[256 + MESH_AEAD_OVERHEAD];
    uint32_t bitfield = okToMqtt ? 0x01 : 0;
    size_t protoLen = encodeNodeInfo(myNodeId, longName, shortName,
                                     mac, proto, sizeof(proto), reqReply, bitfield,
                                     lic::active());
    if (protoLen == 0) return false;

    // Always send NODEINFO on LongFast (index 0) for maximum visibility
    const ChannelKey &ck = CHANNEL_KEYS[0];
    uint32_t packetId = nextMeshPacketId();
    const size_t cipherLen = encryptChannelPayload(ck, packetId, myNodeId, toNodeId,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to      = toNodeId;
    hdr.from    = myNodeId;
    hdr.id      = packetId;
    hdr.channel = ck.hash;
    // Capped, not used as-is: a caller asking for 3 must not reach further than
    // a node configured to stay within 1.
    hdr.flags   = meshOriginHopFlagsCapped(hopLimit);
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);

    debugLogMessages("[nodeinfo] %s to !%08X  proto=%u bytes hops=%u reply=%d\n",
                     isUnicast ? "unicast" : "broadcast", toNodeId, (unsigned)protoLen,
                     (unsigned)hopLimit, (int)reqReply);

    bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);
    debugLogMessages("[nodeinfo] transmit %s\n", ok ? "OK" : "FAILED");
    // Start the 15s broadcast window only once a broadcast actually goes out,
    // so a failed transmit doesn't lock out the next attempt.
    if (ok && !isUnicast) sLastNodeInfoBroadcastMs = millis();
    // Broadcast only. A unicast reply is addressed to the node that asked, and
    // publishing it would put a one-to-one answer on a topic the whole broker
    // reads. The periodic broadcast is what a map needs anyway — it is the
    // packet that gives this node a name and a role.
    if (!isUnicast) uplinkSelfFrame(ok, okToMqtt, 0, hdr, cipher, cipherLen);
    {
        char dst[16];
        liveNodeLabel(toNodeId, dst, sizeof(dst), true);
        char live[64];
        // A want_response broadcast is the discovery sweep and nothing else, so
        // it gets its own tag rather than reading as one more periodic NOD B.
        const bool isSweep = (!isUnicast && reqReply);
        if (isSweep) {
            snprintf(live, sizeof(live), "T DSC B %s h%u %s",
                     dst, (unsigned)hopLimit, ok ? "OK" : "ER");
        } else {
            snprintf(live, sizeof(live), "T NOD %s %s %s",
                     isUnicast ? "U" : "B",
                     dst,
                     ok ? "OK" : "ER");
        }
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
}

bool ChannelMgr::sendNodeInfo(uint32_t myNodeId,
                              const char *longName, const char *shortName,
                              uint32_t toNodeId, bool wantResponse,
                              bool okToMqtt) {
    // Never set want_response on broadcast NODEINFO — that would trigger a
    // reply storm. For unicast, allow requesting peer NODEINFO. The one
    // sanctioned broadcast exception goes through sendDiscoverySweep().
    const bool isUnicast = (toNodeId != 0xFFFFFFFF);
    return sendNodeInfoFrame(myNodeId, longName, shortName, toNodeId,
                             isUnicast && wantResponse, meshHopLimit(), okToMqtt);
}

bool ChannelMgr::sendGlobalNodeInfo(uint32_t myNodeId, const char *longName,
                                    const char *shortName, uint32_t toNodeId,
                                    bool wantResponse) {
#if GLOBAL_CHANNEL_ENABLED
    if (myNodeId == 0 || !mqttGlobalConnected()) return false;
    const bool isUnicast = (toNodeId != 0xFFFFFFFF);
    uint8_t realMac[6];
    esp_read_mac(realMac, ESP_MAC_WIFI_STA);
    const uint8_t mac[6] = {
        realMac[0], realMac[1],
        (uint8_t)(myNodeId >> 24), (uint8_t)(myNodeId >> 16),
        (uint8_t)(myNodeId >> 8),  (uint8_t)(myNodeId)
    };
    uint8_t proto[256];
    // As sendNodeInfo(): want_response only on a unicast.
    const size_t protoLen = encodeNodeInfo(myNodeId, longName, shortName, mac, proto,
                                           sizeof(proto), isUnicast && wantResponse, 0x01,
                                           lic::active());
    if (protoLen == 0) return false;
    const bool ok = publishGlobalFrame(myNodeId, toNodeId, nextMeshPacketId(), proto, protoLen);
    debugLogMessages("[global] nodeinfo %s to !%08X %s\n", isUnicast ? "unicast" : "broadcast",
                     (unsigned)toNodeId, ok ? "OK" : "FAILED");
    {
        char dst[16];
        liveNodeLabel(toNodeId, dst, sizeof(dst), true);
        char live[64];
        snprintf(live, sizeof(live), "T NOD G %s %s", dst, ok ? "OK" : "ER");
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
#else
    (void)myNodeId; (void)longName; (void)shortName; (void)toNodeId; (void)wantResponse;
    return false;
#endif
}

bool ChannelMgr::sendSharedNodeInfo(uint32_t myNodeId, uint32_t sharedNodeId,
                                    const char *longName, const char *shortName,
                                    const uint8_t *pubKey32) {
    static uint32_t sLastShareMs = 0;
    static constexpr uint32_t kShareGapMs = 5000UL;
    if (!Radio.isReady() || sharedNodeId == 0 || sharedNodeId == myNodeId) return false;
    if (sLastShareMs != 0 && (uint32_t)(millis() - sLastShareMs) < kShareGapMs) {
        debugLogMessages("[share] held: %lums left in the 5s window\n",
                         (unsigned long)(kShareGapMs - (millis() - sLastShareMs)));
        return false;
    }

    uint8_t proto[256], cipher[256 + MESH_AEAD_OVERHEAD];
    const size_t protoLen = encodeSharedNodeInfo(sharedNodeId, longName, shortName,
                                                 pubKey32, proto, sizeof(proto));
    if (protoLen == 0) return false;

    // The primary channel, like every NODEINFO this firmware sends.
    const ChannelKey &ck = CHANNEL_KEYS[0];
    const uint32_t packetId = nextMeshPacketId();
    // The nonce is built from the sender, so it has to be the node the packet
    // claims to come from, or no receiver could decrypt it.
    const size_t cipherLen = encryptChannelPayload(ck, packetId, sharedNodeId, 0xFFFFFFFF,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to         = 0xFFFFFFFF;
    hdr.from       = sharedNodeId;
    hdr.id         = packetId;
    hdr.channel    = ck.hash;
    hdr.flags      = 0;   // hop_limit 0, hop_start 0: zero-hop, nothing relays it
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);

    const bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);
    if (ok) sLastShareMs = millis();
    debugLogMessages("[share] !%08X nodeinfo zero-hop %s\n",
                     (unsigned)sharedNodeId, ok ? "OK" : "FAILED");
    {
        char who[16];
        liveNodeLabel(sharedNodeId, who, sizeof(who), true);
        char live[64];
        snprintf(live, sizeof(live), "T SHR B %s %s", who, ok ? "OK" : "ER");
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
}

bool ChannelMgr::sendMeshBeacon(uint32_t myNodeId, const uint8_t *payload, size_t len,
                                const ChannelKey &key) {
    if (!Radio.isReady() || payload == nullptr || len == 0) return false;

    uint8_t proto[256], cipher[256 + MESH_AEAD_OVERHEAD];
    const size_t protoLen = encodeMeshBeaconData(payload, len, proto, sizeof(proto));
    if (protoLen == 0) return false;

    const uint32_t packetId = nextMeshPacketId();
    const size_t cipherLen = encryptChannelPayload(key, packetId, myNodeId, 0xFFFFFFFF,
                                                   proto, protoLen, cipher, sizeof(cipher));
    if (cipherLen == 0) return false;

    uint8_t frame[sizeof(MeshHdr) + sizeof(cipher)];
    MeshHdr hdr = {};
    hdr.to         = 0xFFFFFFFF;
    hdr.from       = myNodeId;
    hdr.id         = packetId;
    hdr.channel    = key.hash;
    hdr.flags      = meshOriginHopFlagsCapped(0);   // zero-hop, no want_ack
    hdr.relay_node = (uint8_t)(myNodeId & 0xFF);
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, cipherLen);

    // Never uplinked: the beacon goes out on a foreign preset, not our channel.
    const bool ok = Radio.transmit(frame, sizeof(hdr) + cipherLen);
    debugLogMessages("[beacon] tx id=%08X hash=0x%02X proto=%u bytes %s\n",
                     (unsigned)packetId, (unsigned)key.hash, (unsigned)protoLen,
                     ok ? "OK" : "FAILED");
    {
        char live[32];
        snprintf(live, sizeof(live), "T BCN B %02X %s", (unsigned)key.hash, ok ? "OK" : "ER");
        liveFeedAddLine(live, ok ? TFT_DARKGREY : TFT_RED);
    }
    return ok;
}

uint32_t ChannelMgr::nodeInfoBroadcastCooldownMs() const {
    if (sLastNodeInfoBroadcastMs == 0) return 0;
    const uint32_t since = millis() - sLastNodeInfoBroadcastMs;
    return (since >= kNodeInfoBroadcastGapMs) ? 0 : (kNodeInfoBroadcastGapMs - since);
}

bool ChannelMgr::sendDiscoverySweep(uint32_t myNodeId,
                                    const char *longName, const char *shortName,
                                    uint8_t hopLimit) {
    // The only broadcast in the firmware that asks the mesh to answer. Every
    // node that hears it replies, so the blast radius is set by hop limit and
    // nothing else: 3 hops reaches a useful neighborhood, MESH_HOP_LIMIT (7)
    // would ask a very large number of nodes to transmit at once. Callers own
    // the rate limit and the channel-utilization check — this only refuses to
    // send an unbounded one.
    if (hopLimit == 0 || hopLimit > 3) hopLimit = 3;
    // okToMqtt=false, unlike every other broadcast: this is the one frame that
    // asks the mesh to answer, so neither the OK_TO_MQTT bit nor our own uplink
    // should hand it to a broker — that would ask every MQTT-connected node to
    // reply at once, well past the hop limit that is supposed to bound it.
    return sendNodeInfoFrame(myNodeId, longName, shortName, 0xFFFFFFFF,
                             /*reqReply=*/true, hopLimit, /*okToMqtt=*/false);
}
