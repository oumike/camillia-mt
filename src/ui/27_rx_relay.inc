// SPDX-License-Identifier: GPL-3.0-or-later
// Part of main_lvgl.cpp: the UI end of the receive path (core/mesh_rx.cpp), the
// admin terminal, and web config requests served on the main loop.
// Included in order from main_lvgl.cpp as one translation unit; not built on its own.

// True when the given real channel has been muted via Channel Actions. Muted
// channels still buffer incoming messages, but raise no visual or audio alert.
static inline bool channelIsMuted(int chanIdx) {
    return chanIdx >= 0 && chanIdx < MESH_CHANNELS && CHANNEL_KEYS[chanIdx].muted;
}

// True when our position should actually go out on this channel. The global
// switch wins: with Share Location off in Settings no channel qualifies,
// whatever its own flag says. A disabled or unnamed slot never qualifies either
// — those are empty channel slots, not places to announce coordinates.
static bool channelSharesLocation(int chanIdx) {
    if (!s_cfg.shareLocation) return false;
    if (chanIdx < 0 || chanIdx >= MESH_CHANNELS) return false;
    const ChannelKey &ck = CHANNEL_KEYS[chanIdx];
    if (!ck.shareLocation) return false;
    if (ck.role == 2) return false;              // DISABLED
    const char *nm = ck.name_buf[0] ? ck.name_buf : ck.name;
    return nm && nm[0];
}

// Long name, else short name, else "!aabbccdd" -- the most human thing known.
static void nodeFriendlyName(uint32_t nodeId, char *out, size_t outLen) {
    if (!out || outLen == 0) return;
    if (nodeId == s_myNodeId && s_cfg.nodeLong[0]) {
        snprintf(out, outLen, TR("%s (this node)"), s_cfg.nodeLong);
        return;
    }
    const NodeEntry *e = Nodes.find(nodeId);
    if (e && e->longName[0]) {
        utf8util::copyTruncate(out, outLen, e->longName);
    } else if (e && e->shortName[0]) {
        utf8util::copyTruncate(out, outLen, e->shortName);
    } else {
        snprintf(out, outLen, "!%08lx", (unsigned long)nodeId);
    }
}

#if HAS_MESSAGE_ACTIONS
// The relayer, from the one byte the radio header carries: the low byte of the
// node that transmitted the copy we heard. Any known node ending in that byte
// could be it. One match is an answer; several are listed, directly heard ones
// first since the relayer is by definition a direct neighbour; none means a
// node this one has never heard from itself.
static void describeRelayByte(uint8_t relay, char *out, size_t outLen) {
    uint32_t direct[4] = {};
    uint32_t other[4] = {};
    int nDirect = 0, nOther = 0;
    const int total = Nodes.count();
    for (int i = 0; i < total; i++) {
        const NodeEntry *e = Nodes.at(i);
        if (!e || e->nodeId == 0 || e->nodeId == s_myNodeId) continue;
        if ((uint8_t)(e->nodeId & 0xFF) != relay) continue;
        const bool isDirect = e->hasHops && e->hops == 0;
        if (isDirect && nDirect < 4) direct[nDirect++] = e->nodeId;
        else if (!isDirect && nOther < 4) other[nOther++] = e->nodeId;
    }
    const int n = nDirect + nOther;
    if (n == 0) {
        snprintf(out, outLen, TR("unknown node (id ends ..%02x)"), (unsigned)relay);
        return;
    }
    size_t used = 0;
    if (n > 1) used = (size_t)snprintf(out, outLen, TR("one of: "));
    for (int i = 0; i < n && used < outLen; i++) {
        const uint32_t id = (i < nDirect) ? direct[i] : other[i - nDirect];
        char name[48];
        nodeFriendlyName(id, name, sizeof(name));
        used += (size_t)snprintf(out + used, outLen - used, "%s%s",
                                 (i == 0) ? "" : ", ", name);
    }
}

static void closeMsgSenderInfoModal() {
    lvObjDeleteSafe(s_msgInfoModal);
}

// Who sent a message and how it got here: over LoRa or MQTT -- marked with the
// same icon the chat view puts in front of it (msgTransportIcon()) -- and the
// node that handed it to us on the last leg: the relayer over the air, the
// uplinking gateway over MQTT.
static void openMsgSenderInfoModal(uint32_t from, uint32_t packetId) {
    if (!s_rootScreen) return;
    closeMsgSenderInfoModal();

    char lines[8][112] = {};
    int n = 0;
    char name[64];
    nodeFriendlyName(from, name, sizeof(name));
    snprintf(lines[n++], sizeof(lines[0]), TR("From: %s"), name);
    snprintf(lines[n++], sizeof(lines[0]), TR("Node id: !%08lx"), (unsigned long)from);

    const MsgRxInfo *rx = findMsgRxInfo(from, packetId);
    if (from == s_myNodeId) {
        snprintf(lines[n++], sizeof(lines[0]), TR("Sent by this node."));
    } else if (!rx) {
        snprintf(lines[n++], sizeof(lines[0]),
                 TR("Delivery details not recorded: received before this boot, "
                 "or too many messages ago."));
    } else {
        const bool viaMqtt = (rx->flags & 0x10) != 0;
        const int hopLimit = rx->flags & 0x07;
        const int hopStart = (rx->flags >> 5) & 0x07;
        const int hopsTaken = (hopStart >= hopLimit) ? (hopStart - hopLimit) : -1;
        char who[96];
        snprintf(lines[n++], sizeof(lines[0]), TR("Received over: %s %s"),
                 msgTransportIcon(viaMqtt), viaMqtt ? "MQTT" : "LoRa");
        if (viaMqtt) {
            uint32_t gw = 0;
            if (mqttBridgeGatewayFor(from, packetId, gw)) {
                if (gw == from) {
                    snprintf(lines[n++], sizeof(lines[0]),
                             TR("Uplinked by: the sender itself"));
                } else {
                    nodeFriendlyName(gw, who, sizeof(who));
                    snprintf(lines[n++], sizeof(lines[0]), TR("Uplinked by: %s"), who);
                }
            } else if (rx->relayNode != 0) {
                // Arrived over the air with via_mqtt already set: a node on this
                // mesh downlinked it from a broker and relayed it to us by radio.
                describeRelayByte(rx->relayNode, who, sizeof(who));
                snprintf(lines[n++], sizeof(lines[0]),
                         TR("Relayed to us by: %s (from MQTT)"), who);
            } else {
                snprintf(lines[n++], sizeof(lines[0]), TR("Gateway: not known"));
            }
        } else {
            if (hopStart > 0 && hopsTaken == 0) {
                snprintf(lines[n++], sizeof(lines[0]),
                         TR("Relayed to us by: nobody, heard directly"));
            } else if (rx->relayNode == 0) {
                // Firmware before Meshtastic 2.6 leaves relay_node unset.
                snprintf(lines[n++], sizeof(lines[0]),
                         TR("Relayed to us by: not reported by the relaying node"));
            } else if (rx->relayNode == (uint8_t)(from & 0xFF)) {
                snprintf(lines[n++], sizeof(lines[0]), TR("Relayed to us by: the sender itself"));
            } else {
                describeRelayByte(rx->relayNode, who, sizeof(who));
                snprintf(lines[n++], sizeof(lines[0]), TR("Relayed to us by: %s"), who);
            }
            if (hopsTaken >= 0 && hopStart > 0) {
                snprintf(lines[n++], sizeof(lines[0]), TR("Hops: %d of %d"), hopsTaken, hopStart);
            }
            snprintf(lines[n++], sizeof(lines[0]), TR("Signal: SNR %.1f dB, RSSI %.0f dBm"),
                     (double)rx->snr, (double)rx->rssi);
        }
    }

    int modalW = lv_disp_get_hor_res(NULL) - 24;
    if (modalW < 180) modalW = lv_disp_get_hor_res(NULL) - 8;
    if (modalW > 360) modalW = 360;
#if defined(DEVICE_TDECK) || defined(DEVICE_TDISPLAY_P4)
    const lv_font_t *bodyFont = &lv_font_montserrat_12;
#else
    const lv_font_t *bodyFont = &lv_font_montserrat_10;
#endif

    s_msgInfoModal = lv_obj_create(s_rootScreen);
    lv_obj_set_size(s_msgInfoModal, modalW, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(s_msgInfoModal, lv_disp_get_ver_res(NULL) - 16, 0);
    lv_obj_align(s_msgInfoModal, LV_ALIGN_CENTER, 0, 0);
    setupVScroll(s_msgInfoModal);
    lv_obj_set_scrollbar_mode(s_msgInfoModal, LV_SCROLLBAR_MODE_AUTO);
#if defined(DEVICE_TDECK_PRO)
    lv_obj_set_style_bg_color(s_msgInfoModal, lv_color_make(255, 255, 255), 0);
    lv_obj_set_style_border_color(s_msgInfoModal, lv_color_make(0, 0, 0), 0);
    const lv_color_t ink = lv_color_make(0, 0, 0);
    const lv_color_t dim = ink;
#else
    lv_obj_set_style_bg_color(s_msgInfoModal, lv_color_hex(0x0E285B), 0);
    lv_obj_set_style_border_color(s_msgInfoModal, lv_color_hex(0x5C86C6), 0);
    const lv_color_t ink = lv_color_hex(0xD9E8FF);
    const lv_color_t dim = lv_color_hex(0xA7C7FF);
#endif
    lv_obj_set_style_bg_opa(s_msgInfoModal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_msgInfoModal, 1, 0);
    lv_obj_set_style_pad_all(s_msgInfoModal, 6, 0);
    lv_obj_set_style_pad_row(s_msgInfoModal, 3, 0);
    lv_obj_set_flex_flow(s_msgInfoModal, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_msgInfoModal, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);

    lv_obj_t *title = lv_label_create(s_msgInfoModal);
    lv_obj_set_width(title, lv_pct(100));
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title, ink, 0);
    lv_label_set_text(title, TR("Message Info"));
#if UI_TOUCH_ONLY_PROFILE
    reserveHeltecCloseXRow(title);
    appendHeltecCloseX(s_msgInfoModal,
                       [](lv_event_t *ev) { LV_UNUSED(ev); closeMsgSenderInfoModal(); });
#endif

    for (int i = 0; i < n; i++) {
        lv_obj_t *row = lv_label_create(s_msgInfoModal);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_style_text_font(row, emojiFont(bodyFont), 0);
        lv_obj_set_style_text_color(row, ink, 0);
        // Wrapped, not ellipsised: a list of relay candidates is the point.
        lv_label_set_long_mode(row, LV_LABEL_LONG_WRAP);
        setLabelTextEmojiSafe(row, lines[i]);
    }

#if !UI_TOUCH_ONLY_PROFILE
    lv_obj_t *hint = lv_label_create(s_msgInfoModal);
    lv_obj_set_width(hint, lv_pct(100));
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(hint, dim, 0);
    lv_obj_set_style_pad_top(hint, 3, 0);
    lv_label_set_text_fmt(hint, TR("%s = Close"), modalCloseKeyLabel());
#else
    LV_UNUSED(dim);
#endif
    lv_obj_move_foreground(s_msgInfoModal);
}
#endif  // HAS_MESSAGE_ACTIONS

static void appendRxText(int chanIdx, uint32_t fromNode, const char *text, uint32_t packetId, bool viaMqtt,
                         uint32_t replyId = 0, uint32_t emoji = 0) {
    char timePrefix[12];
    char sender[48];
    char prefix[80];

    liveBuildPrefix(timePrefix, sizeof(timePrefix));
#if UI_CARDPUTER_COMPACT
    LV_UNUSED(viaMqtt);
    chatSenderLabel(fromNode, sender, sizeof(sender));
    snprintf(prefix, sizeof(prefix), "%s[%s] ", timePrefix, sender);
#else
    chatSenderLabel(fromNode, sender, sizeof(sender));
    const char *transportIcon = msgTransportIcon(viaMqtt);
    // Keep a small visual buffer between transport icon and timestamp.
    snprintf(prefix, sizeof(prefix), "%s  %s[%s] ", transportIcon, timePrefix, sender);
#endif

    // A tapback is folded into a chip on the message it reacts to, so it has
    // no line of its own to mark new.
    const bool reaction = (emoji != 0 && replyId != 0);
    Channels.addMessage(chanIdx, prefix, text, TFT_WHITE, packetId, false, fromNode, !reaction,
                        false, replyId, reaction);
    // Being the active channel is not the same as being on screen. Behind the
    // glance overlay the chat view is not visible, so the channel the firmware
    // was last on has to notify like any other -- treating it as read is what
    // used to leave its messages off the lock screen entirely.
    const bool chanOnScreen = (chanIdx == s_activeChannel) && !glanceOverlayHidesUi();
    if (chanIdx >= 0 && chanIdx < MESH_CHANNELS && !chanOnScreen
        && !channelIsMuted(chanIdx)) {
        s_channelNeedsAttention[chanIdx] = true;
#if HAS_SLEEP_OVERLAY
        // Same condition, so the lock screen previews exactly the messages the
        // device is raising an alert for -- a muted channel stays silent there
        // too. The unwrapped body is recorded here, before addMessage() bakes a
        // prefix into it and splits it across rows.
        tdeckProNoteRecentMessage(chanIdx, fromNode, text, packetId);
#endif
    }
}

#if HAS_ADMIN_TERMINAL
// ── Remote admin transport ───────────────────────────────────────────────────
// One session at a time, shared by the device terminal and the web terminal:
// opening the browser onto a node the device already has open continues the same
// conversation rather than starting a rival one with its own session key.
static AdminClient::Session s_adminSession;

// PKI only, on both transports. The target accepts a remote admin message when
// it is pki_encrypted and our public key is in its security.admin_key -- a
// channel-key path exists upstream but needs a deprecated setting that ships
// off, and would put admin commands under a key every channel member holds.
static uint32_t adminSendPacket(uint32_t nodeId, AdminClient::Transport via,
                                const uint8_t *payload, size_t len, void *) {
    // Every admin send funnels here; remote admin is PKI-only, and PKI is off
    // while licensed. The session and probe entry points refuse first.
    if (lic::active()) {
        Serial.printf("[admin] !%08lx refused - licensed mode (no PKI)\n",
                      (unsigned long)nodeId);
        return 0;
    }
    NodeEntry *node = Nodes.find(nodeId);
    if (!node || !node->hasPubKey) {
        Serial.printf("[admin] !%08lx has no public key - cannot send\n",
                      (unsigned long)nodeId);
        return 0;
    }

    // A read asks for a reply; a write is answered by a routing ACK only.
    const bool wantResponse = AdminProto::isReadRequest(payload, len);

    uint8_t proto[256];
    const size_t protoLen = encodeAdminData(payload, len, s_myNodeId, nodeId,
                                            wantResponse, proto, sizeof(proto));
    if (!protoLen) return 0;

    const uint32_t packetId = nextMeshPacketId();
    MeshHdr hdr = {};
    hdr.to    = nodeId;
    hdr.from  = s_myNodeId;
    hdr.id    = packetId;
    hdr.channel = 0;   // PKI marker: channel 0 is not a channel-key hash
    hdr.flags = meshOriginHopFlagsForChannel(node->chanIdx, 1 << 3);   // want_ack
    hdr.relay_node = (uint8_t)(s_myNodeId & 0xFF);

    uint8_t cipher[288];
    if (!encryptPki(packetId, s_myNodeId, node->pubKey, proto, protoLen, cipher)) {
        Serial.println("[admin] PKI encrypt failed");
        return 0;
    }
    const size_t payloadLen = protoLen + 12;   // ciphertext + tag(8) + extraNonce(4)

    if (via == AdminClient::TRANSPORT_MQTT) {
        // The broker path rides the PKI pseudo-channel. mqttBridgePublishRaw
        // already takes an arbitrary channel name and builds
        // <root>/2/e/PKI/<gateway id>, so the send half needs nothing new.
        if (!mqttBridgeConnected()) return 0;
        mqttBridgePublishRaw(hdr, cipher, payloadLen, "PKI");
        Serial.printf("[admin] sent id %08lx to !%08lx via mqtt\n",
                      (unsigned long)packetId, (unsigned long)nodeId);
        return packetId;
    }

    uint8_t frame[sizeof(MeshHdr) + 288];
    memcpy(frame, &hdr, sizeof(hdr));
    memcpy(frame + sizeof(hdr), cipher, payloadLen);
    if (!Radio.transmit(frame, sizeof(MeshHdr) + payloadLen)) {
        Serial.println("[admin] radio TX failed");
        return 0;
    }
    Serial.printf("[admin] sent id %08lx to !%08lx via rf\n",
                  (unsigned long)packetId, (unsigned long)nodeId);
    return packetId;
}

// "Heard on the radio recently" for the AUTO transport. Ten minutes is the same
// order as the node list's own idea of recent, and the question being asked is
// only "is RF plausible", not "is it guaranteed".
static bool adminRfRecent(uint32_t nodeId, void *) {
    const NodeEntry *n = Nodes.find(nodeId);
    if (!n || !n->lastHeardMs) return false;
    if (n->lastHeardViaMqtt) return false;
    return (uint32_t)(millis() - n->lastHeardMs) < 600000UL;
}

static bool adminMqttUp(void *) { return mqttBridgeConnected(); }

static uint32_t adminEpochNow(void *) {
    // Same floor the rest of this file uses to mean "the clock has actually been
    // set": pushing an unset clock to a remote is worse than refusing to.
    const time_t now = time(nullptr);
    return (now >= 1700000000) ? (uint32_t)now : 0;
}

static bool adminPeerAt(int index, uint32_t &nodeId, const char *&state, void *) {
    const AdminPeer *p = AdminPeerList.at(index);
    if (!p) return false;
    nodeId = p->nodeId;
    state = AdminPeers::stateName(p->state);
    return true;
}

static AdminClient::Hooks adminHooks() {
    AdminClient::Hooks h{};
    h.send = adminSendPacket;
    h.rfRecent = adminRfRecent;
    h.mqttUp = adminMqttUp;
    h.epochNow = adminEpochNow;
    h.peerAt = adminPeerAt;
    h.ctx = nullptr;
    return h;
}

// Opening and closing are the UI's business, but both UIs do it identically, so
// the rule about the gate lives here rather than twice over.
static bool adminOpenSession(uint32_t nodeId) {
    if (lic::active()) {
        // Opened only to carry the reason, so the operator reads why at once
        // instead of waiting out a timeout; every send is refused anyway.
        if (s_adminSession.isOpen() && s_adminSession.nodeId() == nodeId) return true;
        if (!s_adminSession.open(nodeId, adminHooks())) return false;
        // LINE_ERR: the device gutter prints the leading "! ".
        s_adminSession.notify(AdminClient::LINE_ERR,
                              TR("Remote admin unavailable in licensed mode (no PKI)"));
        return true;
    }
    if (!AdminPeerList.mayOpenTerminal(nodeId)) {
        Serial.printf("[admin] refusing !%08lx - not a listed peer\n",
                      (unsigned long)nodeId);
        return false;
    }
    return s_adminSession.open(nodeId, adminHooks());
}

// A 33/37 NAK closes the session from inside; the peer list is demoted here,
// because the session does not own it.
static void adminNoteUnauthorized(uint32_t nodeId) {
    AdminPeerList.deny(nodeId);
}
#endif  // HAS_ADMIN_TERMINAL

#if HAS_ADMIN_TERMINAL
// ── Terminal modal ───────────────────────────────────────────────────────────
// Transcript above, one input line below. The transcript is the session's ring
// buffer rendered; nothing is stored here that the session does not already own,
// so closing the window costs the screen and not the conversation -- the remote
// holds its session key for 300 s and reopening continues where this left off.
// Command history, walked with up/down. Small: this is a terminal for a handful
// of commands, not a shell.
static constexpr int kAdminHistory = 8;
static char s_adminHist[kAdminHistory][AdminClient::kLineLen] = {};
static int  s_adminHistCount = 0;
static int  s_adminHistPos = -1;    // -1 = editing a fresh line
static uint32_t s_adminRenderedRev = 0;

static lv_color_t adminLineColor(uint8_t kind) {
#if defined(DEVICE_TDECK_PRO)
    LV_UNUSED(kind);
    return lv_color_make(0, 0, 0);   // one-bit panel: everything is ink
#else
    switch (kind) {
        case AdminClient::LINE_ECHO: return lv_color_hex(0x8FB8FF);
        case AdminClient::LINE_INFO: return lv_color_hex(0xA7C7FF);
        case AdminClient::LINE_OK:   return lv_color_hex(0x8EF2B8);
        case AdminClient::LINE_ERR:  return lv_color_hex(0xFF9F9F);
        default:                     return lv_color_hex(0xFFFFFF);
    }
#endif
}

// The transcript's font and how many characters fit across it. Measured at
// open and held, because every line drawn needs the same answer and the panel
// does not change size while the modal is up.
static const lv_font_t *s_adminFont = &lv_font_montserrat_10;
static int              s_adminCols = 40;

// Average advance of the transcript's alphabet, rounded up.
//
// Rounded up on purpose: the count it feeds is a budget, and a budget that is a
// character too small costs one early break, while one that is a character too
// large overruns the panel -- which is the ragged edge this is here to stop.
static int adminAvgCharW(const lv_font_t *font) {
    static const char kSample[] = "abcdefghijklmnopqrstuvwxyz0123456789 .=_";
    lv_point_t sz = {0, 0};
    lv_text_get_size(&sz, kSample, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
    const int n = (int)(sizeof(kSample) - 1);
    if (n <= 0 || sz.x <= 0) return 6;
    return ((int)sz.x + n - 1) / n;
}

// The largest font that still leaves the terminal usably wide.
//
// Measured rather than chosen per board: this fleet runs from a 240 px panel to
// a 480 px one across eleven environments, and a table of device names is a
// table that goes stale the next time one is added. A terminal is judged on its
// column count -- below about 52 the session's `key = value` replies wrap on
// nearly every line -- so the rule is "biggest font that still clears 52", with
// montserrat_10 as the floor for the panels where nothing does.
static const lv_font_t *adminPickFont(int availW, int &colsOut) {
    static const lv_font_t *const kCandidates[] = {
        &lv_font_montserrat_14,
        &lv_font_montserrat_12,
        &lv_font_montserrat_10,
    };
    constexpr int kWantCols = 52;
    constexpr int kLast = (int)(sizeof(kCandidates) / sizeof(kCandidates[0])) - 1;

    for (int i = 0; i <= kLast; i++) {
        const int cw = adminAvgCharW(kCandidates[i]);
        const int cols = cw > 0 ? availW / cw : 0;
        if (cols >= kWantCols || i == kLast) {
            colsOut = cols > 8 ? cols : 8;
            return kCandidates[i];
        }
    }
    colsOut = 8;
    return &lv_font_montserrat_10;
}

// A two character gutter naming what kind of line this is.
//
// The colour panels answer this with adminLineColor and need nothing here. The
// Pro cannot: it is one bit, so echo, info, ok and error all resolve to the
// same black and the transcript arrives as an undifferentiated wall of text
// with no way to tell what you typed from what came back.
//
// Two characters because the echo already carries "> " from the session, so
// that is the width the rest have to match to line up under it. PLAIN gets
// blanks rather than a mark -- it is the body of whatever OK line came before
// it, and marking a continuation as its own thing is the confusion this is
// meant to remove.
static const char *adminKindGutter(uint8_t kind) {
#if defined(DEVICE_TDECK_PRO)
    switch (kind) {
        case AdminClient::LINE_ECHO: return "";     // already "> " in the text
        case AdminClient::LINE_INFO: return "- ";
        case AdminClient::LINE_OK:   return "+ ";
        case AdminClient::LINE_ERR:  return "! ";
        default:                     return "  ";
    }
#else
    LV_UNUSED(kind);
    return "";
#endif
}

// One transcript line, broken to fit and emitted as one label per visual row.
//
// Done here rather than left to LV_LABEL_LONG_WRAP because LVGL restarts a
// wrapped row flush left, which makes the tail of a long reply look like a new
// entry -- on a 40 column panel half the transcript reads as lines nobody sent.
// Continuations carry a two space hanging indent instead, so a wrapped line
// stays one line to the eye.
//
// Breaks at the last space in the window when there is one worth using, and
// mid-token when there is not: a 64 character public key has no spaces in it
// and still has to go somewhere. LONG_WRAP stays on each row as a backstop --
// the budget is an average-width estimate, so a row of unusually wide glyphs
// can still need LVGL to break it, and wrapping beats clipping when it does.
static void adminEmitLine(lv_obj_t *parent, const char *text, uint8_t kind) {
    const int cols = s_adminCols;
    constexpr int kIndent = 2;

    // Bound once so the arithmetic below never has to consider null.
    const char  *t   = text ? text : "";
    const size_t len = strlen(t);
    // Same width as the continuation indent by construction, so a wrapped line
    // lands exactly under the first character of the one it continues.
    const char  *gut = adminKindGutter(kind);
    const int    gutLen = (int)strlen(gut);
    size_t pos = 0;
    bool first = true;
    char buf[AdminClient::kLineLen + kIndent + 1];

    do {
        int budget = cols - (first ? gutLen : kIndent);
        if (budget < 4) budget = 4;

        size_t take = len - pos;
        if (take > (size_t)budget) {
            take = (size_t)budget;
            size_t brk = 0;
            for (size_t i = take; i > 0; i--) {
                if (t[pos + i - 1] == ' ') { brk = i; break; }
            }
            // Only if it leaves a reasonable amount on this row. A space in the
            // first few characters would break after one word and hand the rest
            // of the panel back empty.
            if (brk > (size_t)(budget / 3)) take = brk - 1;   // drop the space
        }

        int n = 0;
        if (first) { memcpy(buf, gut, (size_t)gutLen); n = gutLen; }
        else       { buf[0] = ' '; buf[1] = ' '; n = kIndent; }
        if (take > sizeof(buf) - 1 - (size_t)n) take = sizeof(buf) - 1 - (size_t)n;
        // Neither branch above can reach zero with budget >= 4, but the loop
        // only terminates because `take` advances `pos`, and that is too much
        // to rest on arithmetic nobody will re-check.
        if (take == 0 && pos < len) take = 1;
        memcpy(buf + n, t + pos, take);
        buf[n + take] = '\0';

        lv_obj_t *lbl = lv_label_create(parent);
        lv_obj_set_width(lbl, lv_pct(100));
        lv_obj_set_style_text_font(lbl, s_adminFont, 0);
        lv_obj_set_style_text_color(lbl, adminLineColor(kind), 0);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
        lv_label_set_text(lbl, buf);

        pos += take;
        while (pos < len && t[pos] == ' ') pos++;   // eat the break
        first = false;
    } while (pos < len);
}

#if defined(DEVICE_TDECK_PRO)
// Width of the scroll arrow column. Two thumb-sized targets on a 240 px panel:
// wide enough to hit without a stylus, narrow enough that the transcript keeps
// the columns the wrap budget was measured against.
static constexpr int kAdminArrowW = 26;

// Paged rather than nudged. E-paper spends most of a second on every refresh,
// so a scroll that moves a line at a time costs a full repaint per line; three
// quarters of a screen keeps a couple of lines of overlap for the eye to land
// on and asks the panel for one refresh to do it.
static void onAdminScrollArrow(lv_event_t *e) {
    if (!s_adminScroll || !lvObjValid(s_adminScroll)) return;
    const int dir = (int)(intptr_t)lv_event_get_user_data(e);
    int page = lv_obj_get_height(s_adminScroll) * 3 / 4;
    if (page < 16) page = 16;
    // Through scrollListClamped, not lv_obj_scroll_by: the raw call is
    // unbounded and runs off the end of the transcript into blank space, which
    // on a panel that takes most of a second to repaint is a very slow way to
    // find out you were already at the bottom. Its sign convention is this
    // one -- positive dy reveals what is above, which is what Up means.
    scrollListClamped(s_adminScroll, (lv_coord_t)(dir * page));
    s_lastActivityMs = millis();
}
#endif

static void refreshAdminTranscript() {
    if (!s_adminScroll || !lvObjValid(s_adminScroll)) return;
    // Repainted whole rather than appended to: the session's buffer is a ring,
    // so once it wraps there is no "new lines only" that is still correct.
    // Forty labels is cheap next to getting the wrap wrong.
    if (s_adminSession.revision() == s_adminRenderedRev) return;
    s_adminRenderedRev = s_adminSession.revision();

    lv_obj_clean(s_adminScroll);
    for (int i = 0; i < s_adminSession.lineCount(); i++) {
        const AdminClient::Line *ln = s_adminSession.line(i);
        if (!ln) continue;
        adminEmitLine(s_adminScroll, ln->text, ln->kind);
    }
    lv_obj_scroll_to_y(s_adminScroll, LV_COORD_MAX, LV_ANIM_OFF);

    if (s_adminTitle && lvObjValid(s_adminTitle)) {
        const AdminClient::Transport t = s_adminSession.transport();
        // The name, falling back the way the rest of the UI does. A hex id is
        // nine characters of the title row spent on something the operator
        // already knows -- they picked the node to open it.
        const NodeEntry *n = Nodes.find(s_adminSession.nodeId());
        char who[24];
        if (n && n->longName[0])        snprintf(who, sizeof(who), "%s", n->longName);
        else if (n && n->shortName[0])  snprintf(who, sizeof(who), "%s", n->shortName);
        else snprintf(who, sizeof(who), "!%08lx", (unsigned long)s_adminSession.nodeId());

        lv_label_set_text_fmt(s_adminTitle, TR("%s  %s%s"), who,
                              t == AdminClient::TRANSPORT_RF ? "rf"
                                : t == AdminClient::TRANSPORT_MQTT ? "mqtt" : "auto",
                              s_adminSession.awaitingConfirm() ? TR("  CONFIRM?") : "");
    }
}

static void closeAdminTerminalModal() {
    if (lvObjValid(s_adminBackdrop)) {
        lv_obj_del(s_adminBackdrop);
    } else if (lvObjValid(s_adminModal)) {
        lv_obj_del(s_adminModal);
    }
    s_adminBackdrop = nullptr;
    s_adminModal = nullptr;
    s_adminScroll = nullptr;
    s_adminInput = nullptr;
    s_adminTitle = nullptr;
#if UI_TOUCH_ONLY_PROFILE
    s_adminKeyboard = nullptr;
#endif
    s_adminHistPos = -1;
    s_adminRenderedRev = 0;
    // The session is deliberately left open. The remote's key is good for five
    // minutes and reopening inside that window should not cost a round trip.
    s_lastActivityMs = millis();
}

static void adminSubmitCurrentLine() {
    if (!s_adminInput || !lvObjValid(s_adminInput)) return;
    const char *text = lv_textarea_get_text(s_adminInput);
    if (!text) return;

    if (text[0]) {
        // Newest first, de-duplicated against the immediately previous entry so
        // repeating a command does not fill the history with it.
        if (!s_adminHistCount || strcmp(s_adminHist[0], text) != 0) {
            for (int i = kAdminHistory - 1; i > 0; i--) {
                memcpy(s_adminHist[i], s_adminHist[i - 1], AdminClient::kLineLen);
            }
            snprintf(s_adminHist[0], AdminClient::kLineLen, "%s", text);
            if (s_adminHistCount < kAdminHistory) s_adminHistCount++;
        }
    }
    s_adminHistPos = -1;

    s_adminSession.submit(text, millis());
    lv_textarea_set_text(s_adminInput, "");
    refreshAdminTranscript();

    // `exit`, or an unauthorized NAK, closes the session from underneath us.
    if (!s_adminSession.isOpen()) closeAdminTerminalModal();
}

static void adminRecallHistory(int delta) {
    if (!s_adminInput || !lvObjValid(s_adminInput) || !s_adminHistCount) return;
    int pos = s_adminHistPos + delta;
    if (pos < -1) pos = -1;
    if (pos >= s_adminHistCount) pos = s_adminHistCount - 1;
    s_adminHistPos = pos;
    lv_textarea_set_text(s_adminInput, pos < 0 ? "" : s_adminHist[pos]);
}

#if UI_TOUCH_ONLY_PROFILE
static void onAdminKeyboardEvent(lv_event_t *e) {
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY)  adminSubmitCurrentLine();
    if (code == LV_EVENT_CANCEL) closeAdminTerminalModal();
}
#endif

static void onAdminBackdropPressed(lv_event_t *e) {
    if (lv_event_get_target_obj(e) != s_adminBackdrop) return;
    closeAdminTerminalModal();
}

static void openAdminTerminalModal(uint32_t nodeId) {
    if (!s_rootScreen || s_adminModal) return;
    // The gate, applied here as well as at the row: the row is what a user sees,
    // this is what a stray call would have to get past.
    if (!adminOpenSession(nodeId)) return;

    const int w = lv_disp_get_hor_res(NULL);
    const int h = lv_disp_get_ver_res(NULL);

    s_adminBackdrop = lv_obj_create(s_rootScreen);
    lv_obj_set_size(s_adminBackdrop, w, h);
    lv_obj_align(s_adminBackdrop, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(s_adminBackdrop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_adminBackdrop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_adminBackdrop, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_adminBackdrop, LV_OPA_50, 0);
    lv_obj_set_style_border_width(s_adminBackdrop, 0, 0);
    lv_obj_set_style_pad_all(s_adminBackdrop, 0, 0);
    lv_obj_add_event_cb(s_adminBackdrop, onAdminBackdropPressed, LV_EVENT_CLICKED, nullptr);

    s_adminModal = lv_obj_create(s_adminBackdrop);
    lv_obj_set_size(s_adminModal, w - 8, h - 8);
    lv_obj_align(s_adminModal, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(s_adminModal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_adminModal, LV_OBJ_FLAG_SCROLLABLE);
#if defined(DEVICE_TDECK_PRO)
    lv_obj_set_style_bg_color(s_adminModal, lv_color_make(255, 255, 255), 0);
    lv_obj_set_style_border_color(s_adminModal, lv_color_make(0, 0, 0), 0);
#else
    lv_obj_set_style_bg_color(s_adminModal, lv_color_hex(0x0A0A18), 0);
    lv_obj_set_style_border_color(s_adminModal, lv_color_hex(0x5C86C6), 0);
#endif
    lv_obj_set_style_bg_opa(s_adminModal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_adminModal, 1, 0);
    lv_obj_set_style_pad_all(s_adminModal, 4, 0);
    lv_obj_set_style_pad_row(s_adminModal, 2, 0);
    lv_obj_set_flex_flow(s_adminModal, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_adminModal, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);

    s_adminTitle = lv_label_create(s_adminModal);
    lv_obj_set_width(s_adminTitle, lv_pct(100));
    // Always the small font, whatever the transcript ended up with: this is one
    // status row, and on the narrow panels every pixel it gives back is a line
    // of transcript.
    lv_obj_set_style_text_font(s_adminTitle, &lv_font_montserrat_10, 0);
    lv_label_set_long_mode(s_adminTitle, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(s_adminTitle, adminLineColor(AdminClient::LINE_INFO), 0);
    lv_label_set_text(s_adminTitle, "");

    // On the Pro the transcript shares its row with a pair of scroll arrows,
    // so it gets a row container to sit in; everywhere else it is the row.
    //
    // The arrows exist because this is the one board where the obvious keys are
    // already spoken for: j and k are letters the moment there is a text field
    // on screen, and the Pro's terminal always has one.
    lv_obj_t *scrollParent = s_adminModal;
#if defined(DEVICE_TDECK_PRO)
    lv_obj_t *body = lv_obj_create(s_adminModal);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_pad_all(body, 0, 0);
    lv_obj_set_style_pad_column(body, 2, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    scrollParent = body;
#endif

    s_adminScroll = lv_obj_create(scrollParent);
#if defined(DEVICE_TDECK_PRO)
    // In a row, flex_grow divides the width and the height is the row's.
    lv_obj_set_height(s_adminScroll, lv_pct(100));
#else
    lv_obj_set_width(s_adminScroll, lv_pct(100));
#endif
    lv_obj_set_flex_grow(s_adminScroll, 1);
    setupVScroll(s_adminScroll);
    lv_obj_set_scrollbar_mode(s_adminScroll, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_opa(s_adminScroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_adminScroll, 0, 0);
    lv_obj_set_style_pad_all(s_adminScroll, 0, 0);
    lv_obj_set_style_pad_right(s_adminScroll, 2, 0);
    lv_obj_set_flex_flow(s_adminScroll, LV_FLEX_FLOW_COLUMN);
    // pad_all does not touch pad_row, and the default theme's row gap is set
    // for cards rather than for text -- left alone it put several blank pixels
    // between every line of the transcript, which on a 240 px panel is most of
    // a row given away per line. A terminal wants its lines touching.
    lv_obj_set_style_pad_row(s_adminScroll, 0, 0);
    lv_obj_set_style_text_line_space(s_adminScroll, 0, 0);

#if defined(DEVICE_TDECK_PRO)
    {
        lv_obj_t *arrows = lv_obj_create(body);
        lv_obj_set_width(arrows, kAdminArrowW);
        lv_obj_set_height(arrows, lv_pct(100));
        lv_obj_clear_flag(arrows, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(arrows, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(arrows, 0, 0);
        lv_obj_set_style_pad_all(arrows, 0, 0);
        lv_obj_set_style_pad_row(arrows, 2, 0);
        lv_obj_set_flex_flow(arrows, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(arrows, LV_FLEX_ALIGN_SPACE_BETWEEN,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        struct { const char *glyph; int dir; } kArrows[] = {
            { LV_SYMBOL_UP,   +1 },
            { LV_SYMBOL_DOWN, -1 },
        };
        for (size_t i = 0; i < sizeof(kArrows) / sizeof(kArrows[0]); i++) {
            lv_obj_t *b = lv_btn_create(arrows);
            lv_obj_remove_style_all(b);
            lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_width(b, lv_pct(100));
            lv_obj_set_flex_grow(b, 1);
            // Outlined, not filled: a filled button on a one-bit panel is a
            // black block, and the glyph inside it disappears.
            lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, lv_color_make(0, 0, 0), 0);
            lv_obj_set_style_radius(b, 0, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_add_event_cb(b, onAdminScrollArrow, LV_EVENT_CLICKED,
                                (void *)(intptr_t)kArrows[i].dir);

            lv_obj_t *g = lv_label_create(b);
            lv_obj_set_style_text_font(g, &lv_font_montserrat_12, 0);
            lv_obj_set_style_text_color(g, lv_color_make(0, 0, 0), 0);
            lv_label_set_text(g, kArrows[i].glyph);
            lv_obj_center(g);
        }
    }
#endif

    // Measured against the width the lines will actually be drawn in: the
    // modal's content box, less the scrollbar gutter reserved just above, less
    // the arrow column where there is one. Getting this wrong is not cosmetic
    // -- it is the budget every line is broken to.
    {
        int availW = (w - 8) - 2 * 4 - 2;
#if defined(DEVICE_TDECK_PRO)
        availW -= kAdminArrowW + 2;   // the column and the row gap before it
#endif
        s_adminFont = adminPickFont(availW, s_adminCols);
    }

#if defined(DEVICE_TDECK_PRO)
    // A seam between the transcript and the line being typed. Same rule idiom
    // as the sleep header's, turned on its side.
    //
    // Only on the Pro because only the Pro needs it: the colour panels tell the
    // two apart by ink -- the transcript is blue and green and red against a
    // dark card, the textarea is a lighter well -- and on a one-bit panel all
    // of that collapses to black on white, leaving the input as one more row of
    // text under the last reply.
    {
        lv_obj_t *seam = lv_obj_create(s_adminModal);
        lv_obj_set_width(seam, lv_pct(100));
        lv_obj_set_height(seam, 1);
        lv_obj_clear_flag(seam, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_width(seam, 0, 0);
        lv_obj_set_style_radius(seam, 0, 0);
        lv_obj_set_style_pad_all(seam, 0, 0);
        lv_obj_set_style_bg_color(seam, lv_color_make(0, 0, 0), 0);
        lv_obj_set_style_bg_opa(seam, LV_OPA_COVER, 0);
    }
#endif

    s_adminInput = lv_textarea_create(s_adminModal);
    lv_obj_set_width(s_adminInput, lv_pct(100));
    lv_textarea_set_one_line(s_adminInput, true);
    lv_textarea_set_max_length(s_adminInput, AdminClient::kLineLen - 1);
    lv_textarea_set_placeholder_text(s_adminInput, "help");
    // The same font the echo will be drawn in, so a typed line does not change
    // size when it lands in the transcript. The theme's textarea padding is
    // sized for a form field; here it was costing more height than the text.
    lv_obj_set_style_text_font(s_adminInput, s_adminFont, 0);
    lv_obj_set_style_pad_all(s_adminInput, 2, 0);

#if UI_TOUCH_ONLY_PROFILE
    // Not with a physical keyboard attached (the T-Display P4's expansion):
    // adminTerminalHandleKey() takes what is typed on it, and the transcript
    // gets the room.
    if (!keyboardAttached()) {
        s_adminKeyboard = lv_keyboard_create(s_adminModal);
        configureOnScreenKeyboard(s_adminKeyboard);
        lv_keyboard_set_textarea(s_adminKeyboard, s_adminInput);
        lv_obj_add_event_cb(s_adminKeyboard, onAdminKeyboardEvent, LV_EVENT_READY, nullptr);
        lv_obj_add_event_cb(s_adminKeyboard, onAdminKeyboardEvent, LV_EVENT_CANCEL, nullptr);
    }
#endif

    lv_obj_move_foreground(s_adminBackdrop);
    s_adminRenderedRev = 0;
    refreshAdminTranscript();
}

// Physical keys, for the boards that have them. Returns true when the key was
// consumed -- which is every key while this modal is up, because a terminal that
// let stray letters reach the chat screen underneath would be unusable.
static bool adminTerminalHandleKey(char k) {
    if (!s_adminModal || !s_adminInput || !lvObjValid(s_adminInput)) return false;

    if (k == KEY_ENTER) { adminSubmitCurrentLine(); return true; }
    if (isModalCloseKey(k) && !lv_textarea_get_text(s_adminInput)[0]) {
        // Close on an empty line only: with text in it the close key is a
        // backspace, which is what someone mid-command means by it.
        closeAdminTerminalModal();
        return true;
    }
    if (isBackspaceKey(k)) { lv_textarea_delete_char(s_adminInput); return true; }
    if (textFieldCaretKey(s_adminInput, k)) return true;
    if (k == KEY_SCROLL_UP)  { adminRecallHistory(+1); return true; }
    if (k == KEY_SCROLL_DN)  { adminRecallHistory(-1); return true; }
    if (k == KEY_PAGE_UP)    { scrollListClamped(s_adminScroll, 24); return true; }
    if (k == KEY_PAGE_DN)    { scrollListClamped(s_adminScroll, -24); return true; }
    if ((uint8_t)k >= 0x20 && (uint8_t)k < 0x7F) {
        lv_textarea_add_char(s_adminInput, (uint32_t)(uint8_t)k);
        return true;
    }
    return true;   // swallow everything else
}
#endif  // HAS_ADMIN_TERMINAL

#if HAS_ADMIN_TERMINAL
// ── Boot probe of favourites ─────────────────────────────────────────────────
// Once per boot, ask each favourite node whether it will take administration
// from us, so the terminal is offered on the ones that will without anyone
// having to go and find out by hand.
//
// Favourites rather than the whole node table, and that is the whole safety
// argument: a favourite is a short, deliberate, user-curated list. Probing
// everything we have ever heard would put an admin packet in front of every
// stranger on the mesh once per reboot, which is traffic they never asked for
// and a fair description of scanning.
//
// Sequential, never concurrent: one probe outstanding at a time, spaced, so a
// device with a dozen favourites does not key up twelve times in a row on a
// mesh that has other users. It runs on its own state rather than through
// Session, so it cannot clobber a transcript the user is reading -- and it
// stands aside entirely while a terminal is open.
namespace {

constexpr uint32_t kAdminProbeStartDelayMs = 45000;   // let the radio and node table settle
constexpr uint32_t kAdminProbeGapMs        = 8000;    // between one probe and the next
constexpr uint32_t kAdminProbeTimeoutMs    = 30000;   // matches the session's

struct AdminBootProbe {
    bool     done;          // the sweep has finished for this boot
    bool     started;
    int      rank;          // where the walk has reached in the node table
    uint32_t nextAtMs;
    uint32_t pendingId;     // packet id outstanding, 0 for none
    uint32_t pendingNode;
    uint32_t sentAtMs;
    uint8_t  probed;
    uint8_t  confirmed;
};

AdminBootProbe s_adminProbe{};

// The rescan button's cooldown. Separate from the sweep's own timers: those
// pace the packets inside one sweep, this paces how often a sweep may be
// started. `used` rather than a zero sentinel so the first press after boot is
// judged on its own merits and not on how close millis() still is to zero.
constexpr uint32_t kAdminRescanCooldownMs = 30000;
uint32_t s_adminRescanAtMs = 0;
bool     s_adminRescanUsed = false;

}  // namespace

// Tells an open session what a probe just found out about its own peer.
//
// The sweep and the terminal can be pointed at the same node at the same time,
// and the sweep is the one that gets the answer: the probe's reply is matched
// by packet id, so it never reaches the session's own handler. Without this an
// operator mid-session would learn that their grant had been revoked from the
// next write failing, several commands later.
//
// Silent for any other node -- a sweep across a dozen favourites has no
// business narrating itself into someone's terminal.
static void adminProbeTellSession(uint32_t nodeId, bool authorised) {
    if (!s_adminSession.isOpen() || s_adminSession.nodeId() != nodeId) return;
    if (authorised) {
        s_adminSession.notify(AdminClient::LINE_INFO,
                              "re-verified: this node still accepts us");
    } else {
        s_adminSession.notify(AdminClient::LINE_ERR,
                              "this node no longer accepts administration from us");
    }
    if (s_adminModal) refreshAdminTranscript();
}

// Called from the RX arms. Returns true when the packet belonged to the probe,
// so the session is not also handed a reply that was never its request.
static bool adminProbeOnReply(uint32_t fromNode, uint32_t requestId, const uint8_t *payload,
                              size_t len, AdminClient::Transport via) {
    if (!s_adminProbe.pendingId || s_adminProbe.pendingId != requestId) return false;
    if (fromNode != s_adminProbe.pendingNode) return false;

    AdminProto::Response r;
    const bool authorised = decodeResponse(payload, len, r) && r.hasPasskey;
    if (authorised) {
        // A session passkey is the proof: an unauthorized sender never gets one.
        AdminPeerList.add(s_adminProbe.pendingNode);   // no-op when already listed
        AdminPeerList.confirm(s_adminProbe.pendingNode,
                              via == AdminClient::TRANSPORT_MQTT ? ADMIN_VIA_MQTT : ADMIN_VIA_RF,
                              adminEpochNow(nullptr));
        s_adminProbe.confirmed++;
    }
    adminProbeTellSession(s_adminProbe.pendingNode, authorised);
    s_adminProbe.pendingId = 0;
    s_adminProbe.pendingNode = 0;
    return true;
}

static bool adminProbeOnRouting(uint32_t requestId, uint32_t errorReason) {
    if (!s_adminProbe.pendingId || s_adminProbe.pendingId != requestId) return false;
    if (AdminClient::errorMeansUnauthorized(errorReason)) {
        // Recorded rather than ignored: "this node refuses us" is worth knowing
        // and worth showing on the peers screen, and it stops the terminal being
        // offered on a node that will only ever say no.
        AdminPeerList.add(s_adminProbe.pendingNode);
        AdminPeerList.deny(s_adminProbe.pendingNode);
        adminProbeTellSession(s_adminProbe.pendingNode, false);
    }
    // Every other outcome -- an ack, a no-route, a duty-cycle refusal -- leaves
    // the peer exactly as it was. Only 33/37 mean anything about authorization.
    s_adminProbe.pendingId = 0;
    s_adminProbe.pendingNode = 0;
    return true;
}

static void serviceAdminBootProbe(uint32_t nowMs) {
    if (s_adminProbe.done || !s_radioReady) return;
    if (lic::active()) {
        // PKI-only, so nothing to ask while licensed.
        s_adminProbe.done = true;
        Serial.println("[admin-probe] skipped - licensed mode (no PKI)");
        return;
    }

    // Not while one of the operator's own commands is in flight: that is the
    // case where a probe would be a second admin exchange competing with the
    // first, and the operator's command is what the airtime is for.
    //
    // busy(), not isOpen(). A session deliberately outlives its window -- the
    // remote holds its key for 300 s and reopening inside that window should
    // not cost a round trip -- so isOpen() stays true long after the terminal
    // has been closed, and gating on it meant the first terminal of a boot
    // stopped the sweep for the rest of that boot. Between commands there is
    // nothing to collide with.
    if (s_adminSession.busy()) return;

    if (!s_adminProbe.started) {
        s_adminProbe.started = true;
        s_adminProbe.nextAtMs = nowMs + kAdminProbeStartDelayMs;
        return;
    }

    if (s_adminProbe.pendingId) {
        if ((uint32_t)(nowMs - s_adminProbe.sentAtMs) < kAdminProbeTimeoutMs) return;
        // Silence is not a refusal -- out of range, asleep, or a broker that is
        // down all look like this -- so the peer is left exactly as it was.
        Serial.printf("[admin-probe] !%08lx did not answer\n",
                      (unsigned long)s_adminProbe.pendingNode);
        s_adminProbe.pendingId = 0;
        s_adminProbe.pendingNode = 0;
        s_adminProbe.nextAtMs = nowMs + kAdminProbeGapMs;
        return;
    }

    if ((int32_t)(nowMs - s_adminProbe.nextAtMs) < 0) return;

    // Next favourite with a public key. No key means PKI is impossible, which
    // means the answer is already known without asking.
    while (s_adminProbe.rank < Nodes.count()) {
        NodeEntry *n = Nodes.getByRank(s_adminProbe.rank);
        s_adminProbe.rank++;
        if (!n || !n->favorite || !n->hasPubKey || !n->nodeId) continue;

        uint8_t msg[64];
        const size_t len = AdminProto::encodeGetRequest(
            msg, sizeof(msg), AdminProto::GET_DEVICE_METADATA_REQUEST, 1);
        const uint32_t id = adminSendPacket(n->nodeId,
                                            adminRfRecent(n->nodeId, nullptr)
                                                ? AdminClient::TRANSPORT_RF
                                                : AdminClient::TRANSPORT_MQTT,
                                            msg, len, nullptr);
        if (!id) {
            // Could not send -- no route today. Try the next one rather than
            // stalling the sweep on it.
            s_adminProbe.nextAtMs = nowMs + kAdminProbeGapMs;
            return;
        }
        s_adminProbe.pendingId = id;
        s_adminProbe.pendingNode = n->nodeId;
        s_adminProbe.sentAtMs = nowMs;
        s_adminProbe.probed++;
        Serial.printf("[admin-probe] asking !%08lx\n", (unsigned long)n->nodeId);
        return;
    }

    s_adminProbe.done = true;
    Serial.printf("[admin-probe] sweep done: %u favourite%s asked, %u confirmed\n",
                  (unsigned)s_adminProbe.probed,
                  s_adminProbe.probed == 1 ? "" : "s",
                  (unsigned)s_adminProbe.confirmed);
}

// ── Web terminal accessors ───────────────────────────────────────────────────
// Declared in web_config.h. The web terminal drives the same session the device
// does; nothing here keeps state of its own.
bool webCfgAdminSessionOpen() { return s_adminSession.isOpen(); }
uint32_t webCfgAdminNodeId()  { return s_adminSession.nodeId(); }
uint32_t webCfgAdminRevision(){ return s_adminSession.revision(); }
bool webCfgAdminBusy()        { return s_adminSession.busy(); }
bool webCfgAdminAwaitingConfirm() { return s_adminSession.awaitingConfirm(); }
int  webCfgAdminLineCount()   { return s_adminSession.lineCount(); }

const char *webCfgAdminLine(int i, uint8_t &kind) {
    const AdminClient::Line *l = s_adminSession.line(i);
    if (!l) { kind = 0; return nullptr; }
    kind = l->kind;
    return l->text;
}

bool webCfgAdminOpen(uint32_t nodeId) {
    // Already on this node: leave it alone. Reopening would clear the transcript
    // the operator is reading and, worse, look like a fresh session while the
    // remote still holds the old one.
    if (s_adminSession.isOpen() && s_adminSession.nodeId() == nodeId) return true;
    return adminOpenSession(nodeId);
}

void webCfgAdminSubmit(const char *line) {
    if (!line || !s_adminSession.isOpen()) return;
    s_adminSession.submit(line, millis());
    // The device modal, if it is up, is looking at the same buffer.
    if (s_adminModal) refreshAdminTranscript();
}

bool webCfgAdminVerify(uint32_t nodeId) {
    // Through the probe, not the session. The session refuses to open on a peer
    // that is not already CONFIRMED -- which is every peer worth verifying, so
    // routing Verify through it made the button useless on exactly the rows that
    // needed it. The probe has no such gate, because it is the thing that
    // decides whether the gate opens.
    if (s_adminProbe.pendingId) return false;   // one outstanding at a time
    NodeEntry *n = Nodes.find(nodeId);
    if (!n || !n->hasPubKey) return false;      // PKI is the only path in

    uint8_t msg[64];
    const size_t len = AdminProto::encodeGetRequest(
        msg, sizeof(msg), AdminProto::GET_DEVICE_METADATA_REQUEST, 1);
    const uint32_t id = adminSendPacket(nodeId,
                                        adminRfRecent(nodeId, nullptr)
                                            ? AdminClient::TRANSPORT_RF
                                            : AdminClient::TRANSPORT_MQTT,
                                        msg, len, nullptr);
    if (!id) return false;

    // Handed to the same state the boot sweep uses, so the reply and the NAK are
    // read by one piece of code rather than two that could disagree.
    s_adminProbe.pendingId = id;
    s_adminProbe.pendingNode = nodeId;
    s_adminProbe.sentAtMs = millis();
    Serial.printf("[admin-probe] verify asked !%08lx\n", (unsigned long)nodeId);
    return true;
}

int webCfgAdminRescanFavorites(uint32_t &waitSecs) {
    waitSecs = 0;

    // No session gate. A session outlives the window it was opened in, so
    // "is a session open" was answering a question nobody asked -- it refused
    // the button for five minutes after a terminal had been closed, and there
    // is no terminal on screen to be interrupted. The sweep itself stands aside
    // for a command actually in flight; that is where the conflict is.

    // Thirty seconds between sweeps. The limit is on the button, not on the
    // sweep itself -- a sweep is a packet every 8 s for as long as the
    // favourites last, and letting someone restart it from the top on every
    // click is how one browser tab turns into a node that will not stop
    // transmitting. The cooldown is measured from the last *accepted* press, so
    // holding the button down does not extend it.
    const uint32_t nowMs = millis();
    if (s_adminRescanUsed) {
        const uint32_t since = nowMs - s_adminRescanAtMs;
        if (since < kAdminRescanCooldownMs) {
            waitSecs = (kAdminRescanCooldownMs - since + 999) / 1000;
            return ADMIN_RESCAN_COOLING;
        }
    }

    // Is there anything to ask? A favourite with no public key can never answer
    // a PKI admin request, so a sweep over none of them would report "started"
    // and then do nothing visible for the rest of the minute.
    int candidates = 0;
    for (int i = 0; i < Nodes.count(); i++) {
        const NodeEntry *n = Nodes.getByRank(i);
        if (n && n->favorite && n->hasPubKey && n->nodeId) candidates++;
    }
    if (candidates == 0) return ADMIN_RESCAN_NOTHING;

    s_adminRescanUsed = true;
    s_adminRescanAtMs = nowMs;

    // Rewind the sweep. `started` stays true and nextAtMs is now, so this one
    // begins on the next loop pass rather than after the 45 s settling delay the
    // boot sweep wants -- the radio and the node table are long since settled by
    // the time anyone is clicking buttons in a browser.
    //
    // pendingId is deliberately left alone. A probe already in flight belongs to
    // a request that has not been answered yet; the service loop waits it out
    // and then walks from the top, which costs one extra spacing gap and keeps
    // the invariant that only one admin packet is ever outstanding.
    s_adminProbe.done      = false;
    s_adminProbe.started   = true;
    s_adminProbe.rank      = 0;
    s_adminProbe.nextAtMs  = nowMs;
    s_adminProbe.probed    = 0;
    s_adminProbe.confirmed = 0;

    Serial.printf("[admin-probe] rescan requested: %d favourite%s to ask\n",
                  candidates, candidates == 1 ? "" : "s");
    return candidates;
}
#endif  // HAS_ADMIN_TERMINAL

// Drain a clock set queued by the web config form. Same reason as the chat send
// below: the form handler runs on the web server task, and the system clock is
// set from here.
static void serviceWebCommunityPreset() {
    int idx = -1;
    if (!webCfgTakeCommunityPreset(idx)) return;
    const char *err = communityPresetApply(idx);   // reboots on success
    Serial.printf("[web] community preset not applied: %s\n", err ? err : "nothing changed");
    snprintf(s_cfgStatus, sizeof(s_cfgStatus), TR("Web preset not applied: %s"),
             err ? err : TR("nothing changed"));
}

static void serviceWebManualTime() {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    if (!webCfgTakeManualTime(y, mo, d, h, mi)) return;
    if (applyManualClock(y, mo, d, h, mi)) {
        snprintf(s_cfgStatus, sizeof(s_cfgStatus), "%s", TR("Clock set from web config"));
    } else {
        Serial.printf("[time] web manual clock rejected: %04d-%02d-%02d %02d:%02d\n",
                      y, mo, d, h, mi);
    }
}

#if HAS_VNC_HOST
static void serviceVncPinNotice() {
    if (!vncHostEnabled() || !vncHostPin()[0] || s_onboardingModal) return;
    const uint32_t serial = vncHostPinSerial();
    if (serial == s_vncPinNoticeSerial) return;
    const bool redrawn = vncHostSession() == s_vncPinNoticeSession;
    s_vncPinNoticeSerial = serial;
    s_vncPinNoticeSession = vncHostSession();
    if (redrawn) {
        snprintf(s_cfgStatus, sizeof(s_cfgStatus),
                 TR("Too many wrong VNC PINs\nNew PIN: %s"), vncHostPin());
    } else {
        snprintf(s_cfgStatus, sizeof(s_cfgStatus),
                 TR("VNC Host on - PIN %s\nEnter it in the web config's Remote tab"),
                 vncHostPin());
    }
    openCfgActionMessageModal(s_cfgStatus);
}

static void serviceWebVncToggle() {
    bool enabled = false;
    if (webCfgTakeVncToggle(enabled)) {
        if (applyVncEnabled(enabled)) {
            Serial.printf("[vnc] web checkbox: %s\n", enabled ? "enabled" : "disabled");
        } else {
            Serial.println("[vnc] web checkbox: enable rejected");
        }
    }
    serviceVncPinNotice();
}
#endif

// Drain a pending Chat-tab send (queued by the web server) on the main loop,
// where we own the node id and the LoRa TX path.
static void serviceWebChatSend() {
    bool isDm = false;
    uint32_t target = 0, replyId = 0, emoji = 0;
    char text[MESH_TEXT_MAX_LEN + 1];
    if (!webCfgTakeChatSend(isDm, target, text, sizeof(text), replyId, emoji)) return;
    if (!text[0]) return;
    if (s_myNodeId == 0) deriveNodeId();
    if (s_myNodeId == 0) return;

    if (isDm) {
        DMs.sendDm(s_myNodeId, target, text, replyId, emoji);
        refreshDmModal(true);
    } else {
        int ch = (int)target;
        if (ch < 0 || ch >= MESH_CHANNELS) ch = s_activeChannel;
        Channels.sendText(s_myNodeId, text, s_cfg.okToMqtt, ch, replyId, emoji);
        refreshChatView(true);
    }
}

// The web config cannot reach the chat server client (core/mesh_rx.cpp); it
// queues its requests, and the loop passes them on here after
// chatServerService().
static void serviceWebChatServer() {
    if (s_myNodeId == 0) return;
    uint32_t webNode = 0;
    if (webCfgTakeChatServerSet(webNode)) {
        if (webNode) chatServerSetManual(webNode);
        else chatServerClear();
    }
    if (webCfgTakeChatServerCheck()) {
        const char *why = nullptr;
        webCfgSetChatServerResult(chatServerCheckNow(&why) ? (why ? TR("searching") : TR("checking"))
                                                            : (why ? why : TR("unavailable")));
    }
}

// ── The LVGL end of the receive path ─────────────────────────────────────────
// What this UI does with what the core receives (core/mesh_rx.cpp): files texts
// into the channel and DM stores, raises the alerts, and feeds the Live charts,
// the traceroute and admin screens and the beacon offers.
class LvglMeshListener : public core::Listener {
public:
    // True once after a change to what the open chat or DM view shows.
    bool takeDirty() {
        const bool d = m_dirty;
        m_dirty = false;
        return d;
    }

    void onTextMessage(const core::TextMessage &m) override {
        if (m.via == core::Transport::ChatServer) {
            fileChatServerMessage(m);
            return;   // one alert for the batch: onChatServerBatch()
        }
        if (m.direct) {
            fileDirectMessage(m);
        } else {
            appendRxText(m.chanIdx, m.from, m.text, m.packetId, m.via == core::Transport::Mqtt,
                         m.replyId, m.emoji);
        }
        if (m.direct || !channelIsMuted(m.chanIdx)) {
            triggerMessageAlert(m.direct ? MSG_ALERT_VISUAL_DM : MSG_ALERT_VISUAL_CHANNEL);
        }
        if (m.direct ? (s_dmModal != nullptr) : (m.chanIdx == s_activeChannel)) m_dirty = true;
    }

    void onChatServerBatch(int chanIdx, int /*count*/) override {
        if (!channelIsMuted(chanIdx)) {
            const bool chanOnScreen = (chanIdx == s_activeChannel) && !glanceOverlayHidesUi();
            if (!chanOnScreen && chanIdx < MESH_CHANNELS) s_channelNeedsAttention[chanIdx] = true;
            triggerMessageAlert(MSG_ALERT_VISUAL_CHANNEL);
        }
        if (chanIdx == s_activeChannel) m_dirty = true;
    }

    void onRouting(const core::RoutingResult &r) override {
#if HAS_ADMIN_TERMINAL
        // The boot sweep first: its packets are not the session's, and a NAK
        // for one must not close a terminal open on a different node.
        if (!adminProbeOnRouting(r.requestId, r.errorReason)
            // A write is answered by this and nothing else, so the session's
            // notion of "done" lives here rather than in onAdminReply().
            && s_adminSession.isOpen() && s_adminSession.nodeId() == r.from) {
            const uint32_t peer = s_adminSession.nodeId();
            s_adminSession.onRouting(r.requestId, r.errorReason,
                                     r.viaMqtt ? AdminClient::TRANSPORT_MQTT : AdminClient::TRANSPORT_RF,
                                     millis());
            // The session closes itself on 33/37; demoting the peer is this
            // side's job, because the session does not own the list.
            if (AdminClient::errorMeansUnauthorized(r.errorReason)) {
                adminNoteUnauthorized(peer);
            }
        }
#endif
        tracerouteProgressOnRouting(r.from, r.requestId, r.errorReason, r.routeReply, r.routeReplyLen,
                                    r.viaMqtt);

        if (r.errorReason == 0) {
#if HAS_HAPTIC
            // A tap on the first ACK for one of our messages, channel or DM.
            // Off with the rest of vibration.
            if ((r.chanMatched || r.dmMatched) && cfgHapticStyle(s_cfg) != HAPTIC_CFG_OFF) {
                tdisplayP4HapticTick();
            }
#endif
        } else if (r.dmMatched && DMs.find(r.from)) {
            const char *errName = routingErrorName(r.errorReason);
            char errMsg[44];
            if (errName) {
                snprintf(errMsg, sizeof(errMsg), TR("! NAK %s(%lu)"), errName,
                         (unsigned long)r.errorReason);
            } else {
                snprintf(errMsg, sizeof(errMsg), TR("! NAK err=%lu"), (unsigned long)r.errorReason);
            }
            DMs.addMessage(r.from, nullptr, "", errMsg, TFT_RED, false, -1, 0);
        }
    }

#if HAS_ADMIN_TERMINAL
    // Client only: the one admin traffic acted on is a reply to something we
    // sent, to the boot sweep or to the session open on that node.
    void onAdminReply(const MeshPacket &pkt) override {
        // via_mqtt is flags bit 4 (see MeshHdr), not a member.
        const AdminClient::Transport via = (pkt.hdr.flags & 0x10)
            ? AdminClient::TRANSPORT_MQTT : AdminClient::TRANSPORT_RF;
        if (!adminProbeOnReply(pkt.hdr.from, pkt.requestId, pkt.payload, pkt.payloadLen, via)
            && s_adminSession.isOpen() && s_adminSession.nodeId() == pkt.hdr.from) {
            s_adminSession.onAdminReply(pkt.requestId, pkt.payload, pkt.payloadLen, via, millis());
        }
    }
#endif

    // Live SNR/RSSI sparkline samples, one per received packet.
    void onPacket(const MeshPacket &pkt) override {
        chartPushSample(s_snrHist, pkt.snr);
        chartPushSample(s_rssiHist, pkt.rssi);
    }

    void onTelemetry(uint32_t /*from*/, const TelemetryInfo &t) override {
        if (t.hasDeviceMetrics) {
            chartPushSample(s_chUtilHist, t.chUtil);
            chartPushSample(s_airUtilHist, t.airUtil);
        }
    }

    void onTracerouteReply(const MeshPacket &pkt) override { tracerouteProgressOnResponse(pkt); }

    void onKeyConflict(uint32_t nodeId) override { noteKeyConflictRaised(nodeId); }

    void onIdentityRefused(uint32_t nodeId, const UserInfo &claimed) override {
        noteRefusedUnsignedIdentity(nodeId, claimed);
    }

    void onBeacon(const MeshPacket &pkt, const MeshBeaconPayload &b, int chanIdx) override {
        beaconOfferStore(pkt, b, chanIdx);
    }

    void onBeaconText(uint32_t from, int chanIdx, const char *text) override {
        beaconOfferPairSplitText(from, chanIdx, text);
    }

private:
    bool m_dirty = false;

    static void fileDirectMessage(const core::TextMessage &m) {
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

        // Open in the DM modal *and* actually visible: with the glance overlay
        // up the conversation the user was last in is as unseen as any other,
        // so it must not auto-read.
        const bool dmOnScreen = dmConversationOnScreen(m.from);

        DMs.addMessage(m.from,
                       senderShort[0] ? senderShort : nullptr,
                       prefix,
                       m.text,
                       TFT_WHITE,
                       !dmOnScreen,
                       m.chanIdx,
                       m.packetId,   // retain sender pid for web reply/tapback targeting
                       true);        // blinks until the conversation is left
        if (dmOnScreen) {
            DMs.markRead(m.from);
        }
#if HAS_SLEEP_OVERLAY
        else {
            // -1, not chanIdx: the row should read "DM", not the channel the
            // DM happened to arrive on.
            tdeckProNoteRecentMessage(-1, m.from, m.text, m.packetId);
        }
#endif
    }

    // A message the chat server caught us up on, filed at its place in time.
    static void fileChatServerMessage(const core::TextMessage &m) {
        char clock[LIVE_CLOCK_BUF] = "--:--";
        if (m.epoch) {
            time_t e = (time_t)m.epoch;
            struct tm tmv;
            localtime_r(&e, &tmv);
            liveFormatClock(tmv, clock, sizeof(clock));
        }
        char sender[48], prefix[96];
        chatSenderLabel(m.from, sender, sizeof(sender));
#if UI_CARDPUTER_COMPACT
        snprintf(prefix, sizeof(prefix), "CS %s [%s] ", clock, sender);
#else
        // The refresh mark where LoRa/MQTT messages show their transport icon:
        // "this arrived from the chat server" (v1 marker; to be refined).
        snprintf(prefix, sizeof(prefix), "%s  %s [%s] ", LV_SYMBOL_REFRESH, clock, sender);
#endif
        Channels.insertMessageByEpoch(m.chanIdx, prefix, m.text, TFT_WHITE, m.packetId, m.from, m.epoch,
                                      true);
    }
};

static LvglMeshListener s_lvglMeshListener;
