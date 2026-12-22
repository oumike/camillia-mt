// SPDX-License-Identifier: GPL-3.0-or-later
// camillia-gtk's chat, on the core thread (core_thread.h).
//
// The texts the core receives are filed into the channel and DM stores the way
// camillia-desktop files them (src/ui/27_rx_relay.inc, LvglMeshListener),
// because the apps share those stores' files: whichever runs next shows what
// the other heard. The stores keep a message as text with its time and sender
// baked in, the channel store as display lines, so the conversations the GTK
// side gets are put back together from them here.
#include <Arduino.h>

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "channel_mgr.h"
#include "config.h"
#include "config_io.h"
#include "core/core_state.h"
#include "core/mesh_rx.h"
#include "core_thread.h"
#include "dm_mgr.h"
#include "global_channel.h"
#include "hal/display.h"
#include "i18n.h"
#include "licensed_mode.h"
#include "live_line.h"
#include "live_util.h"
#include "mecp.h"
#include "mesh_proto.h"
#include "mesh_radio.h"
#include "mqtt_bridge.h"
#include "node_db.h"
#include "utf8_utils.h"

static_assert(corehost::kMaxTextBytes == MESH_TEXT_MAX_LEN, "core_host.h's copy of the limit");
static_assert(corehost::kMecpMayday == mecp::SEV_MAYDAY, "core_host.h's copy of the severity");

namespace {

using corehost::ChannelInfo;
using corehost::ChatMessage;
using corehost::ConversationId;
using corehost::DirectInfo;
using corehost::selfName;
using liveline::routingErrorName;

// What camillia-desktop files in front of a received message, for how it came:
// LVGL symbol glyphs (src/ui/01_core.inc, msgTransportIcon()).
constexpr char kIconRadio[] = "\xEF\x80\xA8";        // LV_SYMBOL_VOLUME_MAX
constexpr char kIconMqtt[] = "\xEF\x87\xAB";         // LV_SYMBOL_WIFI
constexpr char kIconChatServer[] = "\xEF\x80\xA1";   // LV_SYMBOL_REFRESH

constexpr uint32_t kServiceIntervalMs = 50;

ConversationId s_view;
bool           s_haveView = false;
bool           s_visible = false;
bool           s_viewSent = false;       // its ChatHistory has gone out since it was set
uint64_t       s_viewStamp = 0;          // viewStamp() when that ChatHistory was made
bool           s_viewClock12 = false;    // and the clock format and our names it was made with
corehost::NodeName s_viewSelf;
bool           s_freshCleared = false;   // since the view or its visibility changed
uint32_t       s_clearedFreshSeq = 0;
uint32_t       s_lastServiceMs = 0;
bool           s_channelsSent = false;
std::vector<ChannelInfo> s_channels;     // as last sent
bool           s_directsSent = false;
std::vector<DirectInfo>  s_directs;      // as last sent

struct UnreadCache {
    bool     valid = false;
    uint32_t revision = 0;
    int      unread = 0;
};
UnreadCache s_unread[MAX_CHANNELS];

// The Global channel's tab, as the LVGL UI shows it (globalTabShown(),
// src/ui/01_core.inc): compiled in and turned on.
bool globalShown() {
#if GLOBAL_CHANNEL_ENABLED
    return s_cfg.globalEnabled;
#else
    return false;
#endif
}

bool isGlobalChannel(uint32_t id) {
#if GLOBAL_CHANNEL_ENABLED
    return id == (uint32_t)CHAN_GLOBAL && globalShown();
#else
    (void)id;
    return false;
#endif
}

// A channel there is to chat on: a mesh slot, or Global while it is shown.
bool isChatChannel(uint32_t id) {
    return id < (uint32_t)MESH_CHANNELS || isGlobalChannel(id);
}

// ── Filing ───────────────────────────────────────────────────────────────────

// chatSenderLabel() (src/ui/01_core.inc).
void senderLabel(uint32_t nodeId, char *out, size_t outLen) {
    if (s_cfg.chatNameStyle == CHAT_NAME_LONG) {
        NodeEntry *n = Nodes.find(nodeId);
        if (n && n->hasName && n->longName[0]) {
            snprintf(out, outLen, "%s", n->longName);
            return;
        }
    }
    liveNodeLabel(nodeId, out, outLen, false);
}

// appendRxText() (src/ui/27_rx_relay.inc), as the desktop build files it.
void fileChannelText(const core::TextMessage &m, const char *text) {
    char timePrefix[12];
    char sender[48];
    char prefix[80];
    liveBuildPrefix(timePrefix, sizeof(timePrefix));
    senderLabel(m.from, sender, sizeof(sender));
    snprintf(prefix, sizeof(prefix), "%s  %s[%s] ",
             m.via == core::Transport::Mqtt ? kIconMqtt : kIconRadio, timePrefix, sender);
    const bool reaction = (m.emoji != 0 && m.replyId != 0);
    Channels.addMessage(m.chanIdx, prefix, text, TFT_WHITE, m.packetId, false, m.from, !reaction,
                        false, m.replyId, reaction);
}

// LvglMeshListener::fileDirectMessage().
void fileDirectMessage(const core::TextMessage &m, const char *text) {
    NodeEntry *sender = Nodes.find(m.from);
    char senderShort[5] = {};
    if (sender && sender->shortName[0]) {
        utf8util::copyTruncate(senderShort, sizeof(senderShort), sender->shortName);
    }
    char timePrefix[12];
    char prefix[32];
    liveBuildPrefix(timePrefix, sizeof(timePrefix));
    if (senderShort[0]) {
        snprintf(prefix, sizeof(prefix), "%s[%s] ", timePrefix, senderShort);
    } else {
        char who[16];
        liveNodeLabel(m.from, who, sizeof(who), false);
        snprintf(prefix, sizeof(prefix), "%s[%s] ", timePrefix, who);
    }
    const bool onScreen = s_haveView && s_visible && s_view.direct && s_view.id == m.from;
    DMs.addMessage(m.from, senderShort[0] ? senderShort : nullptr, prefix, text, TFT_WHITE,
                   !onScreen, m.chanIdx, m.packetId, true);
    if (onScreen) DMs.markRead(m.from);
}

// LvglMeshListener::fileChatServerMessage().
void fileChatServerMessage(const core::TextMessage &m, const char *text) {
    char clock[LIVE_CLOCK_BUF] = "--:--";
    if (m.epoch) {
        time_t e = (time_t)m.epoch;
        struct tm tmv;
        localtime_r(&e, &tmv);
        liveFormatClock(tmv, clock, sizeof(clock));
    }
    char sender[48];
    char prefix[96];
    senderLabel(m.from, sender, sizeof(sender));
    snprintf(prefix, sizeof(prefix), "%s  %s [%s] ", kIconChatServer, clock, sender);
    Channels.insertMessageByEpoch(m.chanIdx, prefix, text, TFT_WHITE, m.packetId, m.from, m.epoch,
                                  true);
}

// ── Reading the channel store back ───────────────────────────────────────────

// _wordWrap() (src/channel_mgr.cpp) indents every line of a message but its
// first by two spaces.
bool isContinuation(const char *line) {
    return line[0] == ' ' && line[1] == ' ';
}

// The length of the UTF-8 sequence that `lead` starts.
size_t sequenceLength(uint8_t lead) {
    return lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
}

// Whether the wrap after `line`, whose text is `seg`, cut a word in two, `next`
// being the text after it. _wordWrap() breaks at a space wherever one fits and
// drops it. It cuts a word only when none does, and fills the line then, short
// only of a UTF-8 sequence that would not fit and so starts `next`. A word that
// ends a line exactly where a cut would has the same lines, and reads as one.
bool cutAWord(const char *line, const char *seg, const char *next) {
    if (strchr(seg, ' ')) return false;
    const size_t  len = strlen(line);
    const uint8_t lead = (uint8_t)next[0];
    return len >= MSG_CHARS || (lead >= 0xC0 && len + sequenceLength(lead) > MSG_CHARS);
}

// The first line of a message: "<icon>  14:32 [Name] text" received, "14:32
// <me> text" sent, and the other forms the LVGL apps file (the compact build's,
// the chat server's, the 12-hour clock's, "--:--" before the clock is set).
struct Head {
    const char     *body = nullptr;   // the line itself when it has no prefix
    std::string     clock;            // as filed; empty when it has none
    std::string     label;            // the name in the tag
    bool            tagged = false;   // "[Name] " or "<me> "
    bool            timed = false;    // a clock, or "--:--", before the tag
    bool            meTag = false;
    core::Transport via = core::Transport::Radio;
};

Head parseHead(const char *line) {
    Head h;
    h.body = line;
    // chatStripPrefix() (src/ui/29_chat_view.inc): the prefix ends at the first
    // "] " or "> ", within a window wide enough for a long name.
    const char *close = nullptr;
    for (const char *p = line; *p && p - line < 64; p++) {
        if ((p[0] == ']' || p[0] == '>') && p[1] == ' ') {
            close = p;
            break;
        }
    }
    if (!close) return h;
    const char open = (*close == ']') ? '[' : '<';
    const char *tag = close;
    while (tag > line && *tag != open) tag--;
    if (*tag != open) return h;

    h.body = close + 2;
    h.tagged = true;
    h.label.assign(tag + 1, (size_t)(close - tag - 1));
    h.meTag = (open == '<' && h.label == "me");
    const char *start = nullptr;
    const char *end = liveFindClock(line, 24, &start);
    if (end && start && end <= tag) {
        h.clock.assign(start, (size_t)(end - start));
        h.timed = true;
    } else if (const char *ph = strstr(line, "--:--"); ph && ph < tag) {
        h.timed = true;
    }
    if (!strncmp(line, kIconMqtt, sizeof(kIconMqtt) - 1)) {
        h.via = core::Transport::Mqtt;
    } else if (!strncmp(line, kIconChatServer, sizeof(kIconChatServer) - 1) ||
               !strncmp(line, "CS ", 3)) {
        h.via = core::Transport::ChatServer;
    }
    return h;
}

std::string personName(const corehost::NodeName &n, const std::string &label) {
    if (!n.longName.empty()) return n.longName;
    if (!n.shortName.empty()) return n.shortName;
    if (!label.empty()) return label;
    char id[12];
    snprintf(id, sizeof(id), "!%08x", (unsigned)n.id);
    return id;
}

// The time as the core writes times (the clock format setting), or as it was
// filed when the line has no date.
std::string clockFor(uint32_t epoch, const std::string &filed) {
    if (epoch < 1700000000u) return filed;
    time_t t = (time_t)epoch;
    struct tm tmv;
    localtime_r(&t, &tmv);
    char buf[LIVE_CLOCK_BUF];
    liveFormatClock(tmv, buf, sizeof(buf));
    return buf;
}

std::string trimmed(const std::string &s) {
    const size_t a = s.find_first_not_of(' ');
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(' ') - a + 1);
}

// An MECP message read out (chatstore::readMecp()).
void decodeMecp(ChatMessage &m) {
    if (!m.notice) chatstore::readMecp(m.text.c_str(), m.decoded, m.severity);
}

std::vector<ChatMessage> channelMessages(int chanIdx) {
    std::vector<ChatMessage> out;
    Channel &ch = Channels.get(chanIdx);
    if (!ch.lines || ch.count <= 0) return out;
    auto line = [&ch](int i) -> const DisplayLine & { return ch.lines[i % MAX_MSG_LINES]; };

    struct Tap {
        uint32_t    target;
        std::string emoji;
        std::string who;
        bool        mine;
    };
    std::vector<Tap> taps;

    // A message is its continuation lines followed by its first line, which
    // _wordWrap() stores last, all with the packet id and sender of the message.
    // (The CSV export, 08_api_data.inc, groups by packet id alone; ending a run
    // at its first line also keeps a message filed twice in a row apart.)
    int i = std::max(0, ch.count - MAX_MSG_LINES);
    while (i < ch.count) {
        const DisplayLine &first = line(i);
        int j = i + 1;
        while (j < ch.count && isContinuation(line(j - 1).text) &&
               line(j).packetId == first.packetId && line(j).senderNodeId == first.senderNodeId) {
            j++;
        }
        const DisplayLine &head = line(j - 1);
        const Head h = parseHead(head.text);
        const bool mine = (s_myNodeId != 0 && head.senderNodeId == s_myNodeId) ||
                          head.ack != DisplayLine::NONE || (head.senderNodeId == 0 && h.meTag);
        const bool notice = !mine && head.senderNodeId == 0 && !(h.tagged && h.timed);

        const char *body = notice ? head.text : h.body;
        std::string text = body;
        const char *prevLine = head.text;
        const char *prevSeg = body;
        for (int k = j - 2; k >= i; k--) {
            const char *t = line(k).text;
            const char *seg = isContinuation(t) ? t + 2 : t;
            if (!text.empty() && !cutAWord(prevLine, prevSeg, seg)) text += ' ';
            text += seg;
            prevLine = t;
            prevSeg = seg;
        }

        ChatMessage m;
        m.mine = mine;
        if (mine) {
            m.sender = selfName();
        } else if (!notice) {
            m.sender = corehost::nodeName(head.senderNodeId);
        }
        if (head.reaction && head.replyId) {
            // A tapback: a chip on the message it answers, not a message.
            taps.push_back({head.replyId, trimmed(text), personName(m.sender, h.label), mine});
            i = j;
            continue;
        }
        m.packetId = head.packetId;
        m.label = h.label;
        m.notice = notice;
        m.alert = notice && head.color == TFT_RED;
        m.epoch = head.epoch;
        m.clock = clockFor(head.epoch, h.clock);
        m.via = h.via;
        m.ack = (core::AckState)head.ack;
        m.replyId = head.replyId;
        m.fresh = head.fresh;
        m.text = std::move(text);
        decodeMecp(m);
        out.push_back(std::move(m));
        i = j;
    }

    for (Tap &t : taps) {
        if (t.emoji.empty()) continue;
        for (auto it = out.rbegin(); it != out.rend(); ++it) {
            if (it->packetId != t.target || it->notice) continue;
            corehost::Reaction *r = nullptr;
            for (auto &existing : it->reactions) {
                if (existing.emoji == t.emoji) r = &existing;
            }
            if (!r) {
                it->reactions.emplace_back();
                r = &it->reactions.back();
                r->emoji = t.emoji;
            }
            r->who.push_back(std::move(t.who));
            r->mine = r->mine || t.mine;
            break;
        }
    }
    return out;
}

// What the channel's unread badge counts: messages not seen yet.
int countUnread(int chanIdx) {
    const Channel &ch = Channels.get(chanIdx);
    if (!ch.lines) return 0;
    int n = 0;
    for (int i = std::max(0, ch.count - MAX_MSG_LINES); i < ch.count; i++) {
        const DisplayLine &dl = ch.lines[i % MAX_MSG_LINES];
        if (dl.fresh && !dl.reaction && !isContinuation(dl.text)) n++;
    }
    return n;
}

// The web config's chat targets (src/web_config/07_api_ui.inc): Global first
// when it is on, then every slot that is not disabled and has a name.
std::vector<ChannelInfo> channelList() {
    std::vector<ChannelInfo> out;
    auto add = [&out](int i, std::string name, bool muted, bool global) {
        UnreadCache &c = s_unread[i];
        const uint32_t rev = Channels.get(i).revision;
        if (!c.valid || c.revision != rev) {
            c.unread = countUnread(i);
            c.revision = rev;
            c.valid = true;
        }
        ChannelInfo info;
        info.index = i;
        info.name = std::move(name);
        info.unread = c.unread;
        info.muted = muted;
        info.global = global;
        out.push_back(std::move(info));
    };
#if GLOBAL_CHANNEL_ENABLED
    if (globalShown()) add(CHAN_GLOBAL, gch::kChannelName, false, true);
#endif
    for (int i = 0; i < MESH_CHANNELS; i++) {
        const ChannelKey &ck = CHANNEL_KEYS[i];
        if (ck.role == 2) continue;
        const char *nm = ck.name_buf[0] ? ck.name_buf : ck.name;
        if (!nm || !nm[0]) continue;
        add(i, std::string(nm, strnlen(nm, sizeof(ck.name_buf))), ck.muted, false);
    }
    return out;
}

// ── Reading the DM store back ────────────────────────────────────────────────

// The DM store keeps a message as one line: "14:32 [SHRT] text" received,
// "14:32 <me> text" sent, a notice ("! NAK …") bare.
std::vector<ChatMessage> directMessages(uint32_t nodeId) {
    std::vector<ChatMessage> out;
    const DmConv *c = DMs.find(nodeId);
    if (!c || !c->lines || c->count <= 0) return out;
    const corehost::NodeName peer = corehost::nodeName(nodeId);
    const corehost::NodeName self = selfName();
    for (int i = std::max(0, c->count - MAX_DM_LINES); i < c->count; i++) {
        const DmLine &dl = c->lines[i % MAX_DM_LINES];
        const Head h = parseHead(dl.text);
        ChatMessage m;
        m.mine = h.meTag;
        m.notice = !m.mine && !(h.tagged && h.timed);
        if (m.mine) m.sender = self;
        else if (!m.notice) m.sender = peer;
        m.packetId = dl.packetId;
        m.label = h.label;
        m.alert = m.notice && dl.color == TFT_RED;
        m.epoch = dl.epoch;
        m.clock = clockFor(dl.epoch, h.clock);
        // A received line keeps its sender's packet id, and with it a pending
        // mark that means nothing.
        if (m.mine) m.ack = (core::AckState)dl.ack;
        m.fresh = dl.fresh;
        m.text = m.notice ? dl.text : h.body;
        decodeMecp(m);
        out.push_back(std::move(m));
    }
    return out;
}

// Changes whenever what directMessages() makes of the conversation would: a
// DmConv keeps no revision. FNV-1a.
uint64_t directSignature(uint32_t nodeId) {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&h](const void *data, size_t len) {
        const uint8_t *p = (const uint8_t *)data;
        for (size_t i = 0; i < len; i++) {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    };
    const DmConv *c = DMs.find(nodeId);
    if (!c || !c->lines) return h;
    mix(&c->count, sizeof c->count);
    for (int i = std::max(0, c->count - MAX_DM_LINES); i < c->count; i++) {
        const DmLine &dl = c->lines[i % MAX_DM_LINES];
        mix(dl.text, strnlen(dl.text, sizeof dl.text) + 1);
        mix(&dl.color, sizeof dl.color);
        mix(&dl.packetId, sizeof dl.packetId);
        mix(&dl.ack, sizeof dl.ack);
        mix(&dl.epoch, sizeof dl.epoch);
        mix(&dl.fresh, sizeof dl.fresh);
    }
    const corehost::NodeName peer = corehost::nodeName(nodeId);
    mix(peer.longName.c_str(), peer.longName.size() + 1);
    mix(peer.shortName.c_str(), peer.shortName.size() + 1);
    return h;
}

// The time of a conversation's newest message, 0 when none has one.
uint32_t latestEpoch(const DmConv &c) {
    uint32_t latest = 0;
    if (!c.lines) return 0;
    for (int i = std::max(0, c.count - MAX_DM_LINES); i < c.count; i++) {
        latest = std::max(latest, c.lines[i % MAX_DM_LINES].epoch);
    }
    return latest >= 1700000000u ? latest : 0;
}

// The DM screen's list (src/ui/21_dm.inc): favourites first, then the latest.
// DmMgr orders by when a message came, which it does not keep across a
// restart, so the times on the messages decide; its order where they do not.
std::vector<DirectInfo> directList() {
    std::vector<std::pair<uint32_t, DirectInfo>> ranked;
    for (int i = 0; i < DMs.count(); i++) {
        const DmConv *c = DMs.getByRank(i);
        if (!c || c->nodeId == 0) continue;
        DirectInfo d;
        d.node = corehost::nodeName(c->nodeId);
        // findOrCreate() files a conversation with no name under "????".
        const std::string filed(c->shortName, strnlen(c->shortName, sizeof(c->shortName)));
        if (filed != "????") d.label = filed;
        d.unread = c->unreadCount;
        const NodeEntry *n = Nodes.find(c->nodeId);
        d.favorite = n && n->favorite;
        ranked.emplace_back(latestEpoch(*c), std::move(d));
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) {
        if (a.second.favorite != b.second.favorite) return a.second.favorite;
        return a.first > b.first;
    });
    std::vector<DirectInfo> out;
    out.reserve(ranked.size());
    for (auto &r : ranked) out.push_back(std::move(r.second));
    return out;
}

// DMs.sendDm() files what it sends only in a conversation there already is. It
// fails for a node whose key it has not heard, and asks the node for it.
corehost::SendResult::Outcome sendDirect(uint32_t nodeId, const char *text, uint32_t replyId,
                                         uint32_t emoji) {
    using Outcome = corehost::SendResult::Outcome;
    if (!DMs.find(nodeId)) {
        const NodeEntry *n = Nodes.find(nodeId);
        DMs.findOrCreate(nodeId, n && liveShortNameUsable(n->shortName) ? n->shortName : nullptr);
    }
    if (DMs.sendDm(s_myNodeId, nodeId, text, replyId, emoji)) return Outcome::Sent;
    // Found again: sendDm() reorders the node table.
    const NodeEntry *n = Nodes.find(nodeId);
    return !lic::active() && (!n || !n->hasPubKey) ? Outcome::NoKey : Outcome::Failed;
}

// The composer's checks, then the send: chatstore::send()'s and
// sendFromWeb()'s.
corehost::SendResult::Outcome sendText(const corehost::SendRequest &req) {
    using Outcome = corehost::SendResult::Outcome;
    std::string text = req.text;
    // MECP allows no trailing whitespace.
    if (mecp::looksLikeMecp(text.c_str())) {
        while (!text.empty() && (text.back() == ' ' || text.back() == '\t' ||
                                 text.back() == '\r' || text.back() == '\n')) {
            text.pop_back();
        }
    }
    mecp::Envelope env;
    if (!req.maydayConfirmed && mecp::parse(text.c_str(), env) && env.severity == mecp::SEV_MAYDAY) {
        return Outcome::ConfirmMayday;
    }
    if (text.empty() || s_myNodeId == 0) return Outcome::Failed;
    if (text.size() > corehost::kMaxTextBytes) return Outcome::TooLong;
#if GLOBAL_CHANNEL_ENABLED
    // uiSendChannelText() (src/ui/07_compose.inc): Global goes out on its own
    // connection, never the radio, and a failure says so in the channel.
    if (!req.conv.direct && isGlobalChannel(req.conv.id)) {
        if (Channels.sendGlobalText(s_myNodeId, text.c_str(), req.replyId, req.emoji)) {
            return Outcome::Sent;
        }
        Channels.addMessage(CHAN_GLOBAL, "",
                            mqttGlobalConnected() ? TR("! TX failed") : TR(gch::kOfflineHint),
                            TFT_RED, 0);
        return Outcome::Failed;
    }
#endif
    if (!Radio.isReady()) return Outcome::NoRadio;
    if (req.conv.direct) {
        return req.conv.id ? sendDirect(req.conv.id, text.c_str(), req.replyId, req.emoji)
                           : Outcome::Failed;
    }
    if (req.conv.id >= (uint32_t)MESH_CHANNELS) return Outcome::Failed;
    return Channels.sendText(s_myNodeId, text.c_str(), s_cfg.okToMqtt, (int)req.conv.id,
                             req.replyId, req.emoji)
               ? Outcome::Sent : Outcome::Failed;
}

// ── The view ─────────────────────────────────────────────────────────────────

bool viewIsChannel() {
    return s_haveView && !s_view.direct && isChatChannel(s_view.id);
}

bool viewIsDirect() {
    return s_haveView && s_view.direct && s_view.id != 0;
}

// Changes whenever the conversation in view does.
uint64_t viewStamp() {
    if (viewIsChannel()) return Channels.get((int)s_view.id).revision;
    if (viewIsDirect()) return directSignature(s_view.id);
    return 0;
}

void pushView() {
    corehost::ChatHistory h;
    h.conv = s_view;
    if (viewIsChannel()) h.messages = channelMessages((int)s_view.id);
    else if (viewIsDirect()) h.messages = directMessages(s_view.id);
    s_viewStamp = viewStamp();
    s_viewClock12 = liveClockIs12Hour();
    s_viewSelf = selfName();
    s_viewSent = true;
    corehost::push(std::move(h));
}

// The conversation in view, drawn again for a setting it is drawn with.
bool viewLookChanged() {
    return liveClockIs12Hour() != s_viewClock12 || !(selfName() == s_viewSelf);
}

// What arrives where the user is looking is seen. The ChatHistory still marks
// it fresh, for the window's "New messages" line; clearing the mark only stops
// it counting unread.
void markViewSeen() {
    const bool channel = viewIsChannel();
    if (!channel && !viewIsDirect()) return;
    const uint32_t id = s_view.id;
    // A conversation with a node counts its unread messages apart.
    if (!channel) DMs.markRead(id);
    const uint32_t seq = channel ? Channels.freshSeq((int)id) : DMs.freshSeq(id);
    if (s_freshCleared && seq == s_clearedFreshSeq) return;
    if (channel ? Channels.clearFresh((int)id) : DMs.clearFresh(id)) s_viewStamp = viewStamp();
    s_freshCleared = true;
    s_clearedFreshSeq = seq;
}

void refresh() {
    if (s_haveView && (!s_viewSent || viewStamp() != s_viewStamp || viewLookChanged())) pushView();
    if (s_visible) markViewSeen();
    std::vector<ChannelInfo> channels = channelList();
    if (!s_channelsSent || channels != s_channels) {
        s_channels = channels;
        s_channelsSent = true;
        corehost::push(corehost::ChannelsChanged{std::move(channels)});
    }
    std::vector<DirectInfo> directs = directList();
    if (!s_directsSent || directs != s_directs) {
        s_directs = directs;
        s_directsSent = true;
        corehost::push(corehost::DirectsChanged{std::move(directs)});
    }
}

}  // namespace

void chatstore::fileText(const core::TextMessage &m) {
    const char *text = m.text ? m.text : "";
    if (m.via == core::Transport::ChatServer) {
        fileChatServerMessage(m, text);
    } else if (m.direct) {
        fileDirectMessage(m, text);
    } else {
        fileChannelText(m, text);
    }
}

// LvglMeshListener::onRouting(): a DM of ours that was refused says so in the
// conversation.
void chatstore::fileRouting(const core::RoutingResult &r) {
    if (r.errorReason == 0 || !r.dmMatched || !DMs.find(r.from)) return;
    const char *errName = routingErrorName(r.errorReason);
    char errMsg[44];
    if (errName) {
        snprintf(errMsg, sizeof(errMsg), TR("! NAK %s(%lu)"), errName, (unsigned long)r.errorReason);
    } else {
        snprintf(errMsg, sizeof(errMsg), TR("! NAK err=%lu"), (unsigned long)r.errorReason);
    }
    DMs.addMessage(r.from, nullptr, "", errMsg, TFT_RED, false, -1, 0);
}

void chatstore::service(uint32_t nowMs) {
    if (s_channelsSent && nowMs - s_lastServiceMs < kServiceIntervalMs) return;
    s_lastServiceMs = nowMs;
    refresh();
}

void chatstore::setView(const ConversationId &conv, bool visible) {
    if (!s_haveView || conv != s_view) {
        s_view = conv;
        s_haveView = true;
        s_viewSent = false;
        if (viewIsChannel()) Channels.setActive((int)conv.id);
    }
    s_visible = visible;
    s_freshCleared = false;
    refresh();
}

// sendComposeMessage() (src/ui/07_compose.inc), less what is the composer's.
void chatstore::send(const corehost::SendRequest &req) {
    corehost::SendResult res;
    res.id = req.id;
    res.conv = req.conv;
    res.outcome = sendText(req);
    // The message is in the conversation now, not at the next pass.
    refresh();
    corehost::push(std::move(res));
}

// serviceWebChatSend() (src/ui/27_rx_relay.inc), which sends as the composer
// does but asks nothing first: a MAYDAY typed in the browser goes as it is.
void chatstore::sendFromWeb(bool direct, uint32_t target, const char *text, uint32_t replyId,
                            uint32_t emoji) {
    corehost::SendRequest req;
    req.conv.direct = direct;
    // A channel it does not have is the one in view.
    req.conv.id = direct || isChatChannel(target) ? target : (uint32_t)Channels.activeIdx();
    req.text = text ? text : "";
    req.replyId = replyId;
    req.emoji = emoji;
    req.maydayConfirmed = true;
    using Outcome = corehost::SendResult::Outcome;
    const Outcome outcome = sendText(req);
    refresh();
    if (outcome == Outcome::Sent) return;
    const char *why = outcome == Outcome::NoRadio   ? "the radio is not running"
                      : outcome == Outcome::TooLong ? "too long"
                      : outcome == Outcome::NoKey   ? "no key for the node yet"
                                                    : "it failed";
    if (direct) printf("[web] chat send to !%08lx not sent: %s\n", (unsigned long)req.conv.id, why);
    else printf("[web] chat send to channel %lu not sent: %s\n", (unsigned long)req.conv.id, why);
}

void chatstore::deleteDirect(uint32_t nodeId) {
    DMs.deleteConversation(nodeId);
    refresh();
}

// The Nodes screen's Send DM (src/ui/17_nodes_actions.inc), less the screen:
// the window opens the conversation when the result comes.
void chatstore::openDirect(uint32_t nodeId) {
    using corehost::NodeActionResult;
    using Outcome = NodeActionResult::Outcome;
    Outcome outcome = Outcome::Failed;
    if (nodeId != 0 && nodeId != s_myNodeId) {
        const DmConv *c = DMs.find(nodeId);
        if (!c) {
            const NodeEntry *n = Nodes.find(nodeId);
            c = DMs.findOrCreate(nodeId, n && liveShortNameUsable(n->shortName) ? n->shortName : nullptr);
        }
        // findOrCreate() has room for MAX_DM_CONVS.
        outcome = c ? Outcome::Done : Outcome::Full;
    }
    refresh();
    corehost::push(NodeActionResult{nodeId, NodeActionResult::Action::OpenDirect, outcome});
}

// The Tools screen's Chat Server (src/ui/18_live_tools_mecp.inc), less the
// screen and its "Check now?": like the Nodes view's requests, it is asked for
// by name.
void chatstore::checkChatServer() {
    using corehost::ChatServerCheck;
    using Outcome = ChatServerCheck::Outcome;
    ChatServerCheck res;
    const char *why = nullptr;
    if (lic::active()) {
        res.outcome = Outcome::Licensed;
    } else if (s_cfg.chatServerMode == CHAT_SERVER_MODE_OFF) {
        res.outcome = Outcome::Off;
    } else if (!Radio.isReady()) {
        res.outcome = Outcome::NoRadio;
    } else if (chatServerCheckNow(&why)) {
        // why is set only when there is no server to ask yet.
        res.outcome = why ? Outcome::Searching : Outcome::Checking;
        if (!why) res.server = corehost::nodeName(s_cfg.chatServerNodeId);
    } else {
        // The refusals left, in the words chatServerCheckNow() gives them.
        res.outcome = why && !strcmp(why, TR("Checked recently, try again in a few minutes")) ? Outcome::Recently
                                                                                                 : Outcome::Busy;
    }
    corehost::push(std::move(res));
}

bool chatstore::readMecp(const char *text, std::string &decoded, int &severity) {
    mecp::Envelope env;
    if (!text || !mecp::looksLikeMecp(text) || !mecp::parse(text, env)) return false;
    char buf[384];
    if (!mecp::render(text, i18nGetLang(), buf, sizeof(buf))) return false;
    decoded = buf;
    severity = env.severity;
    return true;
}
