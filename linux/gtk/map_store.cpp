// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's map tiles, on the core thread (core_thread.h): each from the
// tile cache, else from the map server, kept in the cache once fetched, as the
// Nodes screen's Locate gets them (src/ui/16_node_locate.inc).
#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include <stdio.h>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "config_io.h"
#include "core/core_state.h"
#include "core_thread.h"
#include "map_tiles.h"
#include "storage.h"

namespace {

using corehost::MapTile;
using corehost::MapTileKey;
using Outcome = MapTile::Outcome;

// kLiveDetailMapTileProxyBase (src/ui/01_core.inc): plain HTTP, the proxy
// there ending TLS.
constexpr const char *kTileServer = "http://maps.camillia.sumat.org";
// kNodeLocateMaxTileBytes: no tile is bigger.
constexpr size_t kMaxTileBytes = 256 * 1024;
// Read from the cache in a pass of the core's loop: a window's tiles take a
// few passes.
constexpr int kReadsPerPass = 8;

// The request answered now, and its tiles: those not yet looked for in the
// cache, then those not in it, to fetch in order.
struct Miss {
    MapTileKey key;
    bool       told = false;   // answered NoNetwork
};
uint32_t               s_token = 0;   // 0: none
std::deque<MapTileKey> s_queue;
std::vector<Miss>      s_misses;

// A fetch, on a thread of its own as the LVGL app's tile task: the HTTP client
// blocks.
struct Fetch {
    MapTileKey  key;
    uint32_t    epoch = 0;   // the cache's as it started: a cleared cache is not refilled by it
    bool        ok = false;
    std::string png;
};
std::mutex              s_mu;
std::condition_variable s_cv;
bool                    s_jobReady = false;    // s_job is for the thread
bool                    s_doneReady = false;   // s_done is the thread's
Fetch                   s_job, s_done;
// The core thread's own.
bool                    s_threadStarted = false;
bool                    s_fetching = false;
MapTileKey              s_fetchKey;
uint32_t                s_fetchToken = 0;      // whom what it brings goes to; 0: no one

void send(uint32_t token, const MapTileKey &key, Outcome outcome, std::string png = {}) {
    MapTile t;
    t.token = token;
    t.key = key;
    t.outcome = outcome;
    t.png = std::move(png);
    corehost::push(std::move(t));
}

// nodesPanelCanDownloadTiles(), and the Wi-Fi setting, as MQTT Monitor takes
// it: switched off here, it leaves the shim in station mode. On the core
// thread only: the Wi-Fi shim keeps what it last found unguarded.
bool canDownload() {
    return s_cfg.wifiEnabled && WiFi.status() == WL_CONNECTED && WiFi.getMode() != WIFI_AP;
}

// The body, taken until it is more than a tile can be: the HTTP client's read
// then ends, with HTTPC_ERROR_STREAM_WRITE. It reads chunked bodies as well,
// which the LVGL app's read from the socket does not.
class TileSink : public Stream {
public:
    explicit TileSink(std::string &out) : m_out(out) {}
    size_t write(uint8_t b) override { return write(&b, 1); }
    size_t write(const uint8_t *buf, size_t n) override {
        if (m_out.size() + n > kMaxTileBytes) return 0;
        m_out.append((const char *)buf, n);
        return n;
    }
    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }

private:
    std::string &m_out;
};

// nodeLocateDownloadTile(), on the fetch's thread.
bool download(const MapTileKey &key, std::string &png) {
    char url[96];
    snprintf(url, sizeof url, "%s/%d/%ld/%ld.png", kTileServer, key.zoom, (long)key.x, (long)key.y);
    WiFiClient client;
    HTTPClient http;
    http.setReuse(false);
    http.setConnectTimeout(5000);
    http.setTimeout(12000);
    if (!http.begin(client, url)) return false;
    http.addHeader("User-Agent", "Camillia-MT/" APP_VERSION " (+https://github.com/oumike/camillia-mt)");
    const char *wanted[] = {"x-blocked"};
    http.collectHeaders(wanted, 1);
    const int code = http.GET();
    const bool blocked = http.hasHeader("x-blocked");
    if (code != HTTP_CODE_OK || blocked) {
        printf("[map] live tile rejected HTTP=%d blocked=%s z=%d x=%ld y=%ld\n", code,
               blocked ? http.header("x-blocked").c_str() : "no", key.zoom, (long)key.x, (long)key.y);
        http.end();
        client.stop();
        return false;
    }
    bool ok = http.getSize() <= (int)kMaxTileBytes;
    if (ok) {
        TileSink sink(png);
        ok = http.writeToStream(&sink) > 0 && nodesMapTilePngValid((const uint8_t *)png.data(), png.size());
    }
    http.end();
    client.stop();
    if (!ok) printf("[map] live tile not a tile z=%d x=%ld y=%ld, %u bytes\n", key.zoom, (long)key.x, (long)key.y,
                    (unsigned)png.size());
    return ok;
}

void fetchThread() {
    for (;;) {
        Fetch job;
        {
            std::unique_lock<std::mutex> lock(s_mu);
            s_cv.wait(lock, [] { return s_jobReady; });
            job = std::move(s_job);
            s_jobReady = false;
        }
        job.ok = download(job.key, job.png);
        if (!job.ok) job.png.clear();
        std::lock_guard<std::mutex> lock(s_mu);
        s_done = std::move(job);
        s_doneReady = true;
    }
}

bool startFetch(const MapTileKey &key) {
    if (!s_threadStarted) {
        // Never joined: the app ends with _exit().
        try {
            std::thread(fetchThread).detach();
        } catch (const std::system_error &e) {
            printf("[map] no thread for tile fetches: %s\n", e.what());
            return false;
        }
        s_threadStarted = true;
    }
    {
        std::lock_guard<std::mutex> lock(s_mu);
        s_job = Fetch{};
        s_job.key = key;
        s_job.epoch = nodesMapTileCacheEpoch();
        s_jobReady = true;
    }
    s_cv.notify_one();
    s_fetching = true;
    s_fetchKey = key;
    s_fetchToken = s_token;
    return true;
}

// nodeLocateLoadCachedTile(): a file that is not a whole tile is removed, to
// be fetched again.
bool readCached(const MapTileKey &key, std::string &png) {
    const String path = nodesMapTilePath(key.zoom, key.x, key.y);
    if (path.isEmpty() || !sdBegin() || !storageFs().exists(path.c_str())) return false;
    File f = storageFs().open(path.c_str(), FILE_READ);
    if (!f) return false;
    const size_t bytes = (size_t)f.size();
    if (bytes < 24 || bytes > kMaxTileBytes) {
        f.close();
        storageFs().remove(path.c_str());
        return false;
    }
    png.resize(bytes);
    const size_t got = f.read((uint8_t *)&png[0], bytes);
    f.close();
    if (got != bytes || !nodesMapTilePngValid((const uint8_t *)png.data(), bytes)) {
        storageFs().remove(path.c_str());
        png.clear();
        return false;
    }
    return true;
}

// nodeLocatePersistTile(): written under a temporary name, then renamed, so a
// write cut short never passes for a tile.
void persist(const Fetch &f) {
    if (f.epoch != nodesMapTileCacheEpoch()) return;
    const MapTileKey &k = f.key;
    const String path = nodesMapTilePath(k.zoom, k.x, k.y);
    const String temp = nodesMapTileLiveTempPath(k.zoom, k.x, k.y);
    if (path.isEmpty() || temp.isEmpty() || !sdBegin() || !nodesMapTileEnsureParentDirs(k.zoom, k.x)) return;
    if (storageFs().exists(path.c_str()) && nodesMapTileFileValid(path.c_str())) return;
    if (storageFs().exists(temp.c_str())) storageFs().remove(temp.c_str());
    File file = storageFs().open(temp.c_str(), FILE_WRITE);
    if (!file) return;
    const size_t written = file.write((const uint8_t *)f.png.data(), f.png.size());
    file.close();
    if (written != f.png.size()) {
        storageFs().remove(temp.c_str());
        return;
    }
    if (storageFs().exists(path.c_str())) storageFs().remove(path.c_str());
    if (!storageFs().rename(temp.c_str(), path.c_str())) {
        storageFs().remove(temp.c_str());
        return;
    }
    printf("[map] tile cached z=%d x=%ld y=%ld, %u bytes\n", k.zoom, (long)k.x, (long)k.y, (unsigned)f.png.size());
}

}  // namespace

void mapstore::request(uint32_t token, std::vector<MapTileKey> tiles) {
    s_token = token;
    s_queue.clear();
    s_misses.clear();
    for (const MapTileKey &k : tiles) {
        if (!nodesMapTileCoordsValid(k.zoom, k.x, k.y)) {
            send(token, k, Outcome::Failed);
        } else if (s_fetching && k == s_fetchKey) {
            // Being fetched: what comes answers this.
            s_fetchToken = token;
        } else {
            s_queue.push_back(k);
        }
    }
}

void mapstore::cancel(uint32_t token) {
    if (!token) return;
    if (s_token == token) {
        s_token = 0;
        s_queue.clear();
        s_misses.clear();
    }
    if (s_fetchToken == token) s_fetchToken = 0;
}

void mapstore::service() {
    if (s_fetching) {
        Fetch done;
        bool ended = false;
        {
            std::lock_guard<std::mutex> lock(s_mu);
            if (s_doneReady) {
                done = std::move(s_done);
                s_doneReady = false;
                ended = true;
            }
        }
        if (ended) {
            s_fetching = false;
            // Kept whoever asked, as the LVGL app keeps a tile fetched for a
            // view it has since left.
            if (done.ok) persist(done);
            if (s_fetchToken) send(s_fetchToken, done.key, done.ok ? Outcome::Loaded : Outcome::Failed, std::move(done.png));
            s_fetchToken = 0;
        }
    }
    if (!s_token) return;
    for (int i = 0; i < kReadsPerPass && !s_queue.empty(); i++) {
        const MapTileKey key = s_queue.front();
        s_queue.pop_front();
        std::string png;
        if (readCached(key, png)) send(s_token, key, Outcome::Loaded, std::move(png));
        else s_misses.push_back(Miss{key});
    }
    if (s_fetching || s_misses.empty()) return;
    // The misses stay, to be fetched when there is a network.
    if (!canDownload()) {
        for (Miss &m : s_misses) {
            if (m.told) continue;
            send(s_token, m.key, Outcome::NoNetwork);
            m.told = true;
        }
        return;
    }
    const MapTileKey key = s_misses.front().key;
    s_misses.erase(s_misses.begin());
    if (!startFetch(key)) send(s_token, key, Outcome::Failed);
}
