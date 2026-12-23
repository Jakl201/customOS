/* Wireless networks, as far as they are the same for every adapter: the list of what is there, joining, the keys of WPA2,
 * and the translation between the frames of 802.11 and those of Ethernet.
 *
 * Everything that takes time happens in the thread of the driver, in wifi_run(). Frames are taken in by whoever looks first,
 * that thread or the one of the network; it only sorts them into two queues. What comes from the air is not to be trusted:
 * every length is examined, and nothing but the exchange of keys is accepted unencrypted in a protected network. */
#include <wifi.h>
#include <crypt.h>
#include <irq.h>
#include <klog.h>

#define MSEC 1000000ull
#define SEC 1000000000ull
enum { ASSOC_ASK = 0, ASSOC_ANSWER = 1, PROBE_ASK = 4, PROBE_ANSWER = 5, BEACON = 8, DISASSOC = 10, AUTH = 11, DEAUTH = 12, KEYS = 100 };
enum { K_PAIR = 8, K_ACK = 0x80, K_MIC = 0x100, K_SECURE = 0x200, K_ERROR = 0x400, K_REQUEST = 0x800, K_CRYPT = 0x1000 };
#define KEY_HEAD 99             /* bytes of a key message before its data */

static struct wifi *wifi;       /* one is enough */
static const u8 all[6] = {255, 255, 255, 255, 255, 255}, snap[6] = {0xAA, 0xAA, 3, 0, 0, 0}, our_rsn[] = {48, 20, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 2, 0, 0};

static u32 le16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
static u32 be16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static u64 be64(const u8 *p) { u64 v = 0; for (int i = 0; i < 8; i++) v = v << 8 | p[i]; return v; }
static void put16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void put64(u8 *p, u64 v) { for (int i = 7; i >= 0; i--, v >>= 8) p[i] = (u8)v; }

/* ---- queues ---- */
static void enqueue(struct wqueue *q, struct wframe *f) {
    if (!q->tail) q->tail = &q->head;
    f->next = NULL;
    *q->tail = f;
    q->tail = &f->next;
    q->n++;
}
static struct wframe *dequeue(struct wqueue *q) {
    struct wframe *f = q->head;
    if (!f) return NULL;
    q->head = f->next;
    if (!q->head) q->tail = &q->head;
    q->n--;
    return f;
}
static void drain(struct wqueue *q) { for (struct wframe *f; (f = dequeue(q));) kfree(f); }
static void keep(struct wifi *w, u32 kind, const u8 *d, size_t n, bool decrypted) { /* for the state machine */
    struct wframe *f = w->mgmt.n < 32 ? kmalloc(sizeof *f + n) : NULL;
    if (!f) return;
    *f = (struct wframe){.kind = kind, .len = (u32)n, .decrypted = decrypted};
    memcpy(f->d, d, n);
    enqueue(&w->mgmt, f);
    wifi_wake(w);
}
void wifi_wake(struct wifi *w) { w->event = true; wq_wake_all(&w->q); }
void wifi_wait(struct wifi *w, u64 deadline) {
    u64 f = irq_save();
    if (!w->event && !w->mgmt.head && now_ns() < deadline) wq_wait_io(&w->q, deadline);
    w->event = false;
    irq_restore(f);
    w->ops->poll(w);
}
static void changed(struct wifi *w) { w->changes++; poll_notify(); }
static void set_state(struct wifi *w, u32 state) { if (w->state != state) { w->state = state; changed(w); } }

/* ---- what is there ---- */
/* Reads the description of the protection. Only what we can do ourselves becomes WIFI_WPA2. */
static u8 protection(const u8 *p, u32 n) {
    static const u8 oui[3] = {0, 0x0F, 0xAC};
    bool ccmp = false, psk = false, sae = false, other = false;
    if (n < 8 || le16(p) != 1) return WIFI_ENTERPRISE;
    bool group = !memcmp(p + 2, oui, 3) && p[5] == 4;
    u32 at = 6, k = le16(p + at);
    for (at += 2; k && at + 4 <= n; k--, at += 4) ccmp |= !memcmp(p + at, oui, 3) && p[at + 3] == 4;
    if (k || at + 2 > n) return WIFI_ENTERPRISE;
    k = le16(p + at);
    for (at += 2; k && at + 4 <= n; k--, at += 4) {
        u8 kind = memcmp(p + at, oui, 3) ? 0 : p[at + 3];
        if (kind == 2) psk = true; else if (kind == 8 || kind == 24) sae = true; else other = true;
    }
    if (k) return WIFI_ENTERPRISE;
    bool must = at + 2 <= n && le16(p + at) & 0x40; /* protected management frames are demanded */
    if (psk && !must) return ccmp && group ? WIFI_WPA2 : WIFI_WPA1;
    return sae || (psk && must) ? WIFI_WPA3 : other ? WIFI_ENTERPRISE : WIFI_WPA1;
}
static void beacon(struct wifi *w, const u8 *f, size_t n, const struct wifi_rxinfo *info) {
    static struct wifi_bss b;
    bool wpa1 = false, rsn = false, newer = false;
    if (n < 36 || memcmp(f + 10, f + 16, 6)) return;
    memset(&b, 0, sizeof b);
    memcpy(b.bssid, f + 16, 6);
    for (int i = 7; i >= 0; i--) b.tsf = b.tsf << 8 | f[24 + i];
    b.interval = (u16)le16(f + 32);
    b.caps = (u16)le16(f + 34);
    b.privacy = b.caps & 0x10;
    b.channel = info->channel;
    b.signal = info->signal;
    b.stamp = info->stamp;
    b.seen = now_ns();
    b.dtim_period = 1;
    if (!(b.caps & 1) || !b.interval) return; /* not an access point */
    for (size_t at = 36; at + 2 <= n; at += 2u + f[at + 1]) {
        const u8 *p = f + at + 2;
        u32 l = f[at + 1];
        if (at + 2 + l > n) break;
        switch (f[at]) {
        case 0: if (l <= 32) { memcpy(b.ssid, p, l); b.ssid_len = (u8)strlen(b.ssid); } break; /* a name with a zero in it cannot be shown or chosen */
        case 1: case 50: for (u32 i = 0; i < l; i++) if ((p[i] & 0x7F) >= 122) newer |= p[i] >> 7; else if (b.nrates < sizeof b.rates) b.rates[b.nrates++] = p[i]; break;
        case 3: if (l == 1) b.channel = p[0]; break;
        case 5: if (l >= 2) { b.dtim_count = p[0]; b.dtim_period = MAX(p[1], 1); } break;
        case 48: rsn = true; b.security = protection(p, l); if (l <= sizeof b.rsn) { memcpy(b.rsn, p, l); b.rsn_len = (u8)l; } else b.security = WIFI_ENTERPRISE; break;
        case 61: if (l >= 1) b.channel = p[0]; break;
        case 221: wpa1 |= l >= 4 && !memcmp(p, (const u8[]){0, 0x50, 0xF2, 1}, 4); break;
        }
    }
    b.five = b.channel > 14;
    if (!rsn) b.security = wpa1 ? WIFI_WPA1 : b.privacy ? WIFI_WEP : WIFI_OPEN;
    if (newer) b.security = WIFI_FAST_ONLY;
    if (w->prepared && !memcmp(b.bssid, w->cur.bssid, 6)) {
        w->heard = b.seen;
        w->cur.signal = w->cur.signal ? (w->cur.signal * 7 + b.signal) / 8 : b.signal;
        w->cur.tsf = b.tsf; w->cur.seen = b.seen; w->cur.stamp = b.stamp; w->cur.dtim_count = b.dtim_count; w->cur.dtim_period = b.dtim_period;
    }
    struct wifi_bss *to = NULL, *old = &w->list[0];
    for (u32 i = 0; i < w->nlist && !to; i++) {
        struct wifi_bss *o = &w->list[i];
        if (!memcmp(o->bssid, b.bssid, 6) && o->five == b.five) to = o;
        if (strcmp(o->ssid, w->want.ssid) && (!strcmp(old->ssid, w->want.ssid) || o->signal < old->signal)) old = o; /* the weakest one makes room, but not one that is wanted */
    }
    if (to) {
        if (!b.ssid_len && to->ssid_len) { memcpy(b.ssid, to->ssid, sizeof b.ssid); b.ssid_len = to->ssid_len; } /* it hides its name, but has told us */
        if (b.seen - to->seen < 5 * SEC) b.signal = (to->signal * 3 + b.signal) / 4;
    } else if (w->nlist < MAX_BSS) to = &w->list[w->nlist++];
    else if (old->signal < b.signal || (*w->want.ssid && !strcmp(b.ssid, w->want.ssid))) to = old;
    else return;
    *to = b;
}
static void forget_old(struct wifi *w) {
    u32 n = 0;
    for (u32 i = 0; i < w->nlist; i++) if (now_ns() - w->list[i].seen < 60 * SEC) { if (n != i) w->list[n] = w->list[i]; n++; }
    w->nlist = n;
}

/* ---- frames that arrive ---- */
static void data_frame(struct wifi *w, const u8 *f, size_t n, const struct wifi_rxinfo *info) {
    bool qos = f[0] & 0x80, group = f[4] & 1, protected = f[1] & 0x40;
    size_t at = 24 + (qos ? 2 : 0) + (qos && f[1] & 0x80 ? 4 : 0);
    if (!w->associated || f[0] & 0x40 || (f[1] & 3) != 2 || n < at || memcmp(f + 10, w->cur.bssid, 6)) return;
    w->heard = now_ns();
    if ((!group && memcmp(f + 4, w->nd.mac, 6)) || !memcmp(f + 16, w->nd.mac, 6)) return; /* also our own, sent to all by the access point */
    u32 tid = qos ? f[24] & 15u : 16;
    if (f[1] & 4 || f[22] & 15 || (qos && f[24] & 0x80)) { w->nd.rx_dropped++; return; } /* parts and bundles: we have not agreed to them */
    if (!group) {
        if (f[1] & 8 && w->last_seq[tid] == le16(f + 22)) return;
        w->last_seq[tid] = (u16)le16(f + 22);
    }
    if (protected) {
        if (!info->decrypted || n < at + 8 || !(f[at + 3] & 0x20)) { w->undecrypted++; w->nd.rx_dropped++; return; }
        const u8 *iv = f + at;
        u64 pn = iv[0] | (u64)iv[1] << 8 | (u64)iv[4] << 16 | (u64)iv[5] << 24 | (u64)iv[6] << 32 | (u64)iv[7] << 40;
        u64 *last = group ? &w->group_pn[iv[3] >> 6] : &w->pn[tid];
        if (group ? !w->have_gtk[iv[3] >> 6] : !w->have_ptk) { w->nd.rx_dropped++; return; }
        if (pn <= *last) { w->replays++; w->nd.rx_dropped++; return; } /* somebody plays back what he has recorded */
        *last = pn;
        at += 8;
    }
    if (n < at + 8 || memcmp(f + at, snap, 5) || (f[at + 5] && f[at + 5] != 0xF8)) return;
    u32 type = be16(f + at + 6);
    at += 8;
    if (type == 0x888E) { if (!group) keep(w, KEYS, f + at, n - at, protected); return; }
    if (!w->open || (w->cur.security != WIFI_OPEN && !protected)) { w->nd.rx_dropped++; return; }
    struct wframe *o = w->data.n < 256 && n - at <= 2304 ? kmalloc(sizeof *o + 14 + n - at) : NULL;
    if (!o) { w->nd.rx_dropped++; return; }
    o->len = (u32)(14 + n - at); /* eight bytes of the encryption may still be at the end. They harm nobody: the protocols know their lengths */
    memcpy(o->d, f + 4, 6);
    memcpy(o->d + 6, f + 16, 6);
    put16(o->d + 12, type);
    memcpy(o->d + 14, f + at, n - at);
    if (!w->data.head) net_wake();
    enqueue(&w->data, o);
}
void wifi_rx(struct wifi *w, const u8 *f, size_t n, const struct wifi_rxinfo *info) {
    if (n < 24 || n > 4096 || f[0] & 3) return;
    u32 kind = f[0] >> 4;
    if ((f[0] & 0xC) == 8) { data_frame(w, f, n, info); return; }
    if (f[0] & 0xC || f[1] & 0x44) return;
    if (kind == BEACON || kind == PROBE_ANSWER) { beacon(w, f, n, info); return; }
    if (!w->prepared || memcmp(f + 10, w->cur.bssid, 6) || memcmp(f + 16, w->cur.bssid, 6)) return;
    if (memcmp(f + 4, w->nd.mac, 6) && (memcmp(f + 4, all, 6) || (kind != DEAUTH && kind != DISASSOC))) return;
    w->heard = now_ns();
    if (kind == AUTH || kind == ASSOC_ANSWER || kind == DEAUTH || kind == DISASSOC) keep(w, kind, f + 24, n - 24, false);
}

/* ---- frames that are sent ---- */
static void head(struct wifi *w, u8 *h, u8 fc0, u8 fc1, const u8 *a1, const u8 *a3) {
    h[0] = fc0; h[1] = fc1; h[2] = h[3] = 0;
    memcpy(h + 4, a1, 6);
    memcpy(h + 10, w->nd.mac, 6);
    memcpy(h + 16, a3, 6);
    u16 seq = (u16)(w->seq++ << 4);
    h[22] = (u8)seq; h[23] = (u8)(seq >> 8);
}
static bool tell(struct wifi *w, u32 kind, const u8 *body, size_t n) {
    u8 h[24];
    head(w, h, (u8)(kind << 4), 0, w->cur.bssid, w->cur.bssid);
    return w->ops->tx(w, h, 24, body, n, WTX_PLAIN | WTX_SURE);
}
static bool send_data(struct wifi *w, const u8 *to, u32 type, const void *body, size_t n, u32 flags) {
    u8 h[32];
    head(w, h, 8, (u8)(1 | (flags & WTX_PLAIN ? 0 : 0x40)), w->cur.bssid, to);
    memcpy(h + 24, snap, 6);
    put16(h + 30, type);
    return w->ops->tx(w, h, 32, body, n, flags);
}
static bool nd_tx(struct netdev *nd, const void *frame, size_t len) {
    struct wifi *w = nd->priv;
    const u8 *f = frame;
    if (!w->open || w->failed || len < 14 || len > 1514) return false;
    return send_data(w, f, be16(f + 12), f + 14, len - 14, w->cur.security == WIFI_OPEN ? WTX_PLAIN : 0);
}
static void nd_poll(struct netdev *nd) {
    struct wifi *w = nd->priv;
    if (!w->failed && w->on) w->ops->poll(w);
    int i = 0;
    for (struct wframe *f; i < 256 && (f = dequeue(&w->data)); i++) { net_rx_frame(nd, f->d, f->len); kfree(f); }
    if (w->data.head) net_wake();
}
static bool nd_link(struct netdev *nd) { return ((struct wifi *)nd->priv)->open; }

/* ---- keys ---- */
static bool send_key(struct wifi *w, u32 info, u64 replay, const u8 *nonce, const u8 *kck, const u8 *data, u32 n, bool plain) {
    u8 m[KEY_HEAD + 64] = {2, 3, 0, 0, 2}, mic[20];
    put16(m + 2, KEY_HEAD - 4 + n);
    put16(m + 5, info);
    put64(m + 9, replay);
    if (nonce) memcpy(m + 17, nonce, 32);
    put16(m + 97, n);
    if (n) memcpy(m + KEY_HEAD, data, n);
    hmac_sha1(kck, 16, m, KEY_HEAD + n, mic);
    memcpy(m + 81, mic, 16);
    return send_data(w, w->cur.bssid, 0x888E, m, KEY_HEAD + n, WTX_SURE | (plain ? WTX_PLAIN : 0));
}
static void derive(struct wifi *w) { /* both sides get the same keys out of the password, the two addresses and the two random numbers */
    u8 d[76];
    bool first = memcmp(w->cur.bssid, w->nd.mac, 6) < 0;
    memcpy(d, first ? w->cur.bssid : w->nd.mac, 6);
    memcpy(d + 6, first ? w->nd.mac : w->cur.bssid, 6);
    first = memcmp(w->anonce, w->snonce, 32) < 0;
    memcpy(d + 12, first ? w->anonce : w->snonce, 32);
    memcpy(d + 44, first ? w->snonce : w->anonce, 32);
    wpa_prf(w->want.pmk, 32, "Pairwise key expansion", d, sizeof d, w->next_ptk, sizeof w->next_ptk);
    w->have_next = true;
}
static int set_group(struct wifi *w, const u8 *kde, u32 n, const u8 *rsc) {
    struct wifi_key k = {.group = true, .id = n ? kde[0] & 3 : 0};
    if (n != 18) return -EINVAL;
    if (w->have_gtk[k.id] && !memcmp(w->gtk[k.id], kde + 2, 16)) return 0; /* the same again must not start counting anew */
    memcpy(k.key, kde + 2, 16);
    for (int i = 5; i >= 0; i--) k.pn = k.pn << 8 | rsc[i];
    int e = w->ops->key(w, &k);
    if (e) return e;
    memcpy(w->gtk[k.id], k.key, 16);
    w->group_pn[k.id] = k.pn;
    w->have_gtk[k.id] = true;
    return 0;
}
/* A message with keys. 1: the connection is protected now, 0: nothing new, or an error */
static int key_frame(struct wifi *w, const struct wframe *f) {
    const u8 *p = f->d, *gtk = NULL, *rsn = NULL;
    if (f->len < KEY_HEAD || p[1] != 3 || p[4] != 2) return 0;
    u32 n = be16(p + 2) + 4, info = be16(p + 5), len = be16(p + 97), gtk_n = 0, rsn_n = 0;
    u64 replay = be64(p + 9);
    bool plain = !f->decrypted;
    if (n > f->len || n < KEY_HEAD || len > n - KEY_HEAD || (info & 7) != 2 || !(info & K_ACK) || info & (K_ERROR | K_REQUEST)) return 0;
    if (w->have_replay && replay <= w->replay) return 0;
    if (!(info & K_MIC)) { /* the first of four: its random number. Anybody could have sent this one, so nothing is changed by it yet */
        if (!(info & K_PAIR) || (w->open && plain)) return 0;
        w->asked++;
        if (!w->have_next || memcmp(w->anonce, p + 17, 32)) {
            memcpy(w->anonce, p + 17, 32);
            random_bytes(w->snonce, 32);
            derive(w);
        }
        send_key(w, 2 | K_PAIR | K_MIC, replay, w->snonce, w->next_ptk, our_rsn, sizeof our_rsn, plain);
        return 0;
    }
    bool pair = info & K_PAIR, next = pair && w->have_next;
    const u8 *ptk = next ? w->next_ptk : w->ptk;
    if (!next && !w->have_ptk) return 0;
    u8 *m = kmalloc(n), mic[20], *data = kmalloc(MAX(len, 32u));
    int e = -ENOMEM;
    if (!m || !data) goto out;
    memcpy(m, p, n);
    memset(m + 81, 0, 16);
    hmac_sha1(ptk, 16, m, n, mic);
    e = 0;
    if (!same_bytes(mic, p + 81, 16)) goto out;
    if (!(info & K_CRYPT) || !aes_unwrap(ptk + 16, p + KEY_HEAD, len, data)) goto out;
    if (pair && memcmp(w->anonce, p + 17, 32)) goto out;
    for (u32 at = 0; at + 2 <= len - 8 && data[at + 1] && at + 2 + data[at + 1] <= len - 8; at += 2u + data[at + 1]) {
        u32 l = data[at + 1];
        if (data[at] == 48 && !rsn) { rsn = data + at + 2; rsn_n = l; }
        if (data[at] == 0xDD && l >= 6 && !memcmp(data + at + 2, (const u8[]){0, 0x0F, 0xAC, 1}, 4)) { gtk = data + at + 6; gtk_n = l - 4; }
    }
    if (pair) { /* the third: somebody could have changed the description of the protection on its way through the air, but not here */
        if (!rsn || rsn_n != w->cur.rsn_len || memcmp(rsn, w->cur.rsn, rsn_n)) { klog("wifi: the protection of the network is not what it says\n"); e = -EACCES; goto out; }
        if (!gtk && !w->have_ptk) goto out;
    } else if (!gtk) goto out;
    w->replay = replay;
    w->have_replay = true;
    send_key(w, 2 | (info & K_PAIR) | K_MIC | K_SECURE, replay, NULL, ptk, NULL, 0, plain);
    if (next && !(w->have_ptk && !memcmp(w->ptk, w->next_ptk, 48))) {
        struct wifi_key k = {0};
        memcpy(k.key, w->next_ptk + 32, 16);
        if ((e = w->ops->key(w, &k))) goto out;
        memcpy(w->ptk, w->next_ptk, 48);
        memset(w->pn, 0, sizeof w->pn);
        w->have_ptk = true;
    }
    if (next) { w->have_next = false; memset(w->next_ptk, 0, 48); }
    if (gtk && (e = set_group(w, gtk, gtk_n, p + 65))) goto out;
    e = pair;
out:
    if (data) memset(data, 0, len);
    kfree(m);
    kfree(data);
    return e;
}
static void forget_keys(struct wifi *w) {
    memset(w->ptk, 0, sizeof w->ptk); memset(w->next_ptk, 0, sizeof w->next_ptk); memset(w->gtk, 0, sizeof w->gtk);
    memset(w->have_gtk, 0, sizeof w->have_gtk); memset(w->pn, 0, sizeof w->pn); memset(w->group_pn, 0, sizeof w->group_pn);
    memset(w->last_seq, 0xFF, sizeof w->last_seq);
    w->have_ptk = w->have_next = w->have_replay = false;
    w->replay = 0;
    w->asked = 0;
}

/* ---- joining and leaving ---- */
/* A name for the log. Somebody else has chosen it: nothing in it may look like another line or control a terminal */
static const char *shown(char out[33], const char *ssid) {
    u32 n = 0;
    for (u32 i = 0; i < 32 && ssid[i]; i++) {
        u8 c = (u8)ssid[i];
        bool behind = c == 0xC2 && (u8)ssid[i + 1] >= 0x80 && (u8)ssid[i + 1] < 0xA0; /* control characters behind ASCII, as UTF-8 */
        out[n++] = c < 32 || c == 127 || behind ? '?' : (char)c;
        i += behind;
    }
    out[n] = 0;
    return out;
}
static void part(struct wifi *w, bool say) {
    if (w->open) klog("%s: disconnected from “%s”\n", w->nd.name, shown((char[33]){0}, w->cur.ssid));
    w->open = false;
    if (w->associated && say && !w->failed) { tell(w, DEAUTH, (const u8[]){3, 0}, 2); wifi_wait(w, now_ns() + 20 * MSEC); }
    if (w->prepared && !w->failed) w->ops->leave(w);
    w->prepared = w->associated = false;
    drain(&w->mgmt);
    drain(&w->data);
    forget_keys(w);
}
static void leave(struct wifi *w, u32 why, bool say) {
    part(w, say);
    w->why = why;
    set_state(w, WIFI_IDLE);
    net_wake();
}
/* Waits for an answer. NULL: there is none (*why says what has happened instead) */
static struct wframe *answer(struct wifi *w, u32 kind, u64 until, u32 *why) {
    *why = WIFI_NO_ANSWER;
    while (!w->failed && w->on && w->joins == w->joins_done) {
        struct wframe *f = dequeue(&w->mgmt);
        if (!f) { if (now_ns() >= until) break; wifi_wait(w, until); continue; }
        if (f->kind == kind) return f;
        bool out = f->kind == DEAUTH || f->kind == DISASSOC;
        if (out) klog("wifi: refused, reason %u\n", f->len >= 2 ? le16(f->d) : 0);
        kfree(f);
        if (out) { *why = WIFI_REFUSED; break; }
    }
    return NULL;
}
static struct wifi_bss *best(struct wifi *w, u8 (*tried)[6], u32 n) {
    struct wifi_bss *b = NULL;
    for (u32 i = 0; i < w->nlist; i++) {
        struct wifi_bss *o = &w->list[i];
        if (strcmp(o->ssid, w->want.ssid) || o->security != w->want.security || now_ns() - o->seen > 30 * SEC) continue;
        bool again = false;
        for (u32 k = 0; k < n; k++) again |= !memcmp(tried[k], o->bssid, 6);
        if (again) continue;
        if (!b || o->signal + (o->five && o->signal > -70 ? 10 : 0) > b->signal + (b->five && b->signal > -70 ? 10 : 0)) b = o; /* 5 GHz is less crowded */
    }
    return b;
}
static int search(struct wifi *w, const char *ssid) {
    w->scan_wanted = false;
    w->scanning = true;
    changed(w);
    int e = w->ops->scan(w, ssid);
    forget_old(w);
    w->scanning = false;
    w->scanned = now_ns();
    w->heard = w->scanned;          /* we have been elsewhere */
    changed(w);
    return e;
}
static u32 associate(struct wifi *w) {
    static const u8 slow[] = {2, 4, 11, 22}, fast[] = {12, 18, 24, 36, 48, 72, 96, 108};
    u8 b[128], rates[12];
    u32 n = 0, why, status = 0;
    struct wframe *f = NULL;
    for (int i = 0; i < 3 && !f; i++) {
        if (i && why != WIFI_NO_ANSWER) return why;
        w->ops->stay(w);
        tell(w, AUTH, (const u8[]){0, 0, 1, 0, 0, 0}, 6);
        f = answer(w, AUTH, now_ns() + 250 * MSEC, &why);
    }
    if (!f) return why;
    status = f->len >= 6 ? le16(f->d + 4) : 1;
    kfree(f);
    f = NULL;
    if (status) { klog("wifi: no permission, status %u\n", status); return WIFI_REFUSED; }

    for (u32 i = 0; i < 12; i++) { /* what both of us know */
        u8 r = i < 4 ? slow[i] : fast[i - 4];
        for (u32 k = 0; k < w->cur.nrates && !(w->cur.five && i < 4); k++) if ((w->cur.rates[k] & 0x7F) == r) { rates[n++] = w->cur.rates[k]; break; }
    }
    u8 *p = b;
    u32 caps = 1 | (w->cur.privacy ? 0x10 : 0) | (w->cur.five ? 0 : 0x20) | (w->cur.caps & 0x400), first = MIN(n, 8u);
    *p++ = (u8)caps; *p++ = (u8)(caps >> 8); *p++ = 10; *p++ = 0;
    *p++ = 0; *p++ = w->cur.ssid_len; memcpy(p, w->cur.ssid, w->cur.ssid_len); p += w->cur.ssid_len;
    *p++ = 1; *p++ = (u8)first; memcpy(p, rates, first); p += first;
    if (n > first) { *p++ = 50; *p++ = (u8)(n - first); memcpy(p, rates + first, n - first); p += n - first; }
    if (w->cur.security != WIFI_OPEN) { memcpy(p, our_rsn, sizeof our_rsn); p += sizeof our_rsn; }
    for (int i = 0; i < 3 && !f; i++) {
        if (i && why != WIFI_NO_ANSWER) return why;
        w->ops->stay(w);
        tell(w, ASSOC_ASK, b, (size_t)(p - b));
        w->associated = true;       /* the first key can come right behind the answer */
        f = answer(w, ASSOC_ANSWER, now_ns() + 250 * MSEC, &why);
    }
    if (!f) return why;
    status = f->len >= 6 ? le16(f->d + 2) : 1;
    u32 aid = f->len >= 6 ? le16(f->d + 4) & 0x3FFF : 0;
    kfree(f);
    if (status) { klog("wifi: the access point does not take us, status %u\n", status); return WIFI_REFUSED; }
    if (w->ops->joined(w, &w->cur, aid)) return WIFI_BROKEN;
    if (w->cur.security == WIFI_OPEN) return WIFI_FINE;

    for (u64 until = now_ns() + 10 * SEC;;) {
        if (!(f = answer(w, KEYS, until, &why))) return w->asked && !w->failed ? WIFI_PASSWORD : why; /* with a wrong password the answer to the first message is useless to it */
        int e = key_frame(w, f);
        kfree(f);
        if (e < 0) return e == -EACCES ? WIFI_REFUSED : WIFI_BROKEN;
        if (e) return WIFI_FINE;
        if (w->asked > 3) return WIFI_PASSWORD;
    }
}
static void join(struct wifi *w) {
    u32 why = WIFI_NOT_FOUND;
    set_state(w, WIFI_JOINING);
    u8 tried[4][6];                 /* a network often has several access points, and the strongest one may be gone or full */
    bool searched = false;
    for (u32 n = 0; n < ARRAY_LEN(tried) && !w->failed && w->joins == w->joins_done;) {
        struct wifi_bss *b = best(w, tried, n);
        if (!b && searched) break;
        if (w->prepared) part(w, true);
        if (!b) { searched = true; search(w, w->want.ssid); continue; }
        memcpy(tried[n++], b->bssid, 6);
        w->cur = *b;
        forget_keys(w);
        drain(&w->mgmt);
        w->prepared = true;
        w->heard = now_ns();
        why = w->ops->prepare(w, &w->cur) ? WIFI_BROKEN : associate(w);
        if (why != WIFI_NO_ANSWER && why != WIFI_REFUSED) break;
    }
    if (why == WIFI_NOT_FOUND) for (u32 i = 0; i < w->nlist; i++) if (!strcmp(w->list[i].ssid, w->want.ssid)) why = WIFI_UNSUPPORTED; /* there, but protected in another way */
    if (why == WIFI_FINE && !w->failed) {
        w->why = why;
        w->open = true;
        w->heard = now_ns();
        set_state(w, WIFI_JOINED);
        klog("%s: connected to “%s”, channel %u, %d dBm\n", w->nd.name, shown((char[33]){0}, w->cur.ssid), w->cur.channel, w->cur.signal);
        net_wake();
    } else leave(w, why, true);
}
/* While there is a connection */
static void tend(struct wifi *w) {
    for (struct wframe *f; w->open && !w->failed && (f = dequeue(&w->mgmt)); kfree(f)) {
        if (f->kind == KEYS) { if (key_frame(w, f) < 0) { leave(w, WIFI_LOST, true); } }
        else if (f->kind == DEAUTH || f->kind == DISASSOC) { klog("wifi: the access point has ended it, reason %u\n", f->len >= 2 ? le16(f->d) : 0); leave(w, WIFI_LOST, false); }
    }
    u64 t = now_ns(), silent = t > w->heard ? t - w->heard : 0;
    if (!w->open || silent < 2 * SEC) return;
    if (silent > 5 * SEC) { klog("wifi: nothing is heard from the access point any more\n"); leave(w, WIFI_LOST, true); return; }
    if (t - w->probed < 500 * MSEC) return;
    static const u8 rates[] = {1, 8, 12, 18, 24, 36, 48, 72, 96, 108};
    u8 b[64] = {0, w->cur.ssid_len};
    memcpy(b + 2, w->cur.ssid, w->cur.ssid_len);
    memcpy(b + 2 + w->cur.ssid_len, rates, sizeof rates);
    w->probed = t;
    tell(w, PROBE_ASK, b, 2 + w->cur.ssid_len + sizeof rates);
}
void wifi_run(struct wifi *w) {
    w->failed = false;
    w->nlist = 0;                   /* the clock of the adapter has begun anew */
    w->why = WIFI_FINE;
    set_state(w, WIFI_IDLE);
    while (!w->failed && w->on) {
        if (w->joins != w->joins_done) {
            w->joins_done = w->joins;
            if (w->prepared) leave(w, WIFI_FINE, true);
            if (*w->want.ssid) join(w); else { w->why = WIFI_FINE; changed(w); }
        } else if (w->scan_wanted) search(w, NULL);
        else {
            wifi_wait(w, now_ns() + (w->open ? 500 * MSEC : 60 * SEC));
            if (w->open) tend(w); else drain(&w->mgmt);
        }
    }
    if (w->prepared) leave(w, WIFI_LOST, true);
}
void wifi_down(struct wifi *w, u32 why) {
    if (w->prepared) leave(w, WIFI_LOST, false);
    w->why = why;
    w->joins_done = w->joins;
    w->scan_wanted = w->scanning = false;
    if (w->state != WIFI_OFF) set_state(w, WIFI_OFF); else changed(w);
}
void wifi_register(struct wifi *w) {
    if (w->known) return;
    w->known = true;
    w->nd.priv = w;
    w->nd.tx = nd_tx;
    w->nd.poll = nd_poll;
    w->nd.link = nd_link;
    w->nd.wireless = true;
    w->nd.full = false;
    wifi = w;
    net_register(&w->nd);
}

/* ---- programs ---- */
i64 wifi_call(int op, u64 arg, u64 max) {
    struct wifi *w = wifi;
    if (!w) return -ENODEV;
    if (op == WIFI_GET) {
        u32 state = !w->on ? WIFI_OFF : w->state == WIFI_OFF || w->joins == w->joins_done ? w->state : *w->want.ssid ? WIFI_JOINING : WIFI_IDLE; /* what has been asked for counts already */
        if (state == WIFI_JOINED && !w->open) state = *w->want.ssid ? WIFI_JOINING : WIFI_IDLE; /* just leaving */
        struct wifistate s = {.state = state, .why = w->why, .changes = w->changes, .joins = w->joins, .scanning = w->scanning || w->scan_wanted, .scanned = w->scanned};
        bool may = !self() || !(self()->cred.deny & DENY_SYSTEM); /* the name of the network says where somebody is */
        if (may && s.state >= WIFI_JOINING) { strlcpy(s.ssid, w->want.ssid, sizeof s.ssid); s.security = w->want.security; }
        if (w->open && state == WIFI_JOINED) { if (may) memcpy(s.bssid, w->cur.bssid, 6); s.channel = w->cur.channel; s.signal = w->cur.signal; }
        return copy_to_user((void *)arg, &s, sizeof s);
    }
    if (op == WIFI_LIST) {
        struct wifinet *o = max && max <= 1024 ? kzalloc(MAX_BSS * sizeof *o) : NULL;
        i64 n = 0;
        if (!o) return max && max <= 1024 ? -ENOMEM : -EINVAL;
        for (u32 i = 0; i < w->nlist && n < (i64)max; i++) {
            const struct wifi_bss *b = &w->list[i];
            o[n] = (struct wifinet){.security = b->security, .channel = b->channel, .used = w->open && !memcmp(b->bssid, w->cur.bssid, 6), .signal = b->signal};
            memcpy(o[n].ssid, b->ssid, sizeof b->ssid);
            memcpy(o[n++].bssid, b->bssid, 6);
        }
        i64 e = copy_to_user((void *)arg, o, (size_t)n * sizeof *o);
        kfree(o);
        return e ? e : n;
    }
    if (!is_system()) return -EPERM;
    if (op == WIFI_POWER) { w->on = arg; wifi_wake(w); return 0; }
    if (!w->on || w->state == WIFI_OFF) return -ENETDOWN;
    struct wifijoin j = {0};
    switch (op) {
    case WIFI_SCAN: w->scan_wanted = true; break;
    case WIFI_JOIN:
        if (copy_from_user(&j, (void *)arg, sizeof j)) return -EFAULT;
        j.ssid[32] = 0;
        if (!*j.ssid) return -EINVAL;
        if (j.security > WIFI_WPA2) return -ENOTSUP;
        __attribute__((fallthrough));
    case WIFI_LEAVE: w->want = j; w->joins++; break;
    default: return -EINVAL;
    }
    changed(w);
    wifi_wake(w);
    return w->joins;
}
