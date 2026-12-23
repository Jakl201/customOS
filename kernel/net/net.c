/* Network stack: Ethernet, ARP, IPv4, ICMP, UDP, DHCP, TCP and the socket layer.
 *
 * All protocol state is touched only from thread context. The kernel is not preemptible, so no
 * locks are needed: interrupt handlers merely wake the "net" thread, which drains the adapter
 * and drives the timers. */
#include <net.h>
#include <irq.h>
#include <klog.h>

static struct netdev *devs, *dev; /* all, and the one that is used */
static struct waitq net_q;
static volatile bool net_pending;
static u32 my_ip, my_mask, my_gw, my_dns;
static u16 ip_id;

static u16 bs16(u16 v) { return __builtin_bswap16(v); }
static u32 bs32(u32 v) { return __builtin_bswap32(v); }

struct eth { u8 dst[6], src[6]; u16 type; } PACKED;
struct arp { u16 htype, ptype; u8 hlen, plen; u16 op; u8 sha[6]; u32 spa; u8 tha[6]; u32 tpa; } PACKED;
struct ip { u8 vihl, tos; u16 len, id, frag; u8 ttl, proto; u16 csum; u32 src, dst; } PACKED;
struct icmp { u8 type, code; u16 csum, id, seq; } PACKED;
struct udp { u16 sport, dport, len, csum; } PACKED;
struct tcp { u16 sport, dport; u32 seq, ack; u8 off, flags; u16 wnd, csum, urg; } PACKED;
#define HDRS 54             /* room for Ethernet + IP + TCP headers in front of every payload */
#define MTU 1500

struct pkt { struct pkt *next; u32 len; u32 ip; u16 port; u8 data[]; };
static struct pkt *loop_head, **loop_tail = &loop_head;

static u32 sum(const void *p, size_t n, u32 s) {
    const u8 *b = p;
    for (; n > 1; n -= 2, b += 2) s += (u32)(b[0] << 8 | b[1]);
    if (n) s += (u32)b[0] << 8;
    return s;
}
static u16 fold(u32 s) { while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return (u16)~s; }
static u16 l4_csum(u32 src, u32 dst, u8 proto, const void *p, size_t n) {
    u32 s = (src >> 16) + (src & 0xFFFF) + (dst >> 16) + (dst & 0xFFFF) + proto + (u32)n;
    return fold(sum(p, n, s));
}

/* ---- Ethernet and ARP ---- */
static struct { u32 ip; u8 mac[6]; bool valid; u64 when; struct pkt *wait; } arp[32];
static const u8 bcast[6] = {255, 255, 255, 255, 255, 255};

static bool eth_tx(const u8 *dst, u16 type, u8 *frame, size_t len) {
    struct eth *e = (void *)frame;
    memcpy(e->dst, dst, 6);
    memcpy(e->src, dev->mac, 6);
    e->type = bs16(type);
    if (!dev->tx(dev, frame, len)) return false;
    dev->tx_packets++;
    dev->tx_bytes += len;
    return true;
}
static void arp_send(u16 op, const u8 *tha, u32 tpa) {
    u8 f[sizeof(struct eth) + sizeof(struct arp)];
    struct arp *a = (void *)(f + sizeof(struct eth));
    *a = (struct arp){bs16(1), bs16(0x800), 6, 4, bs16(op), {0}, bs32(my_ip), {0}, bs32(tpa)};
    memcpy(a->sha, dev->mac, 6);
    if (op == 2) memcpy(a->tha, tha, 6);
    eth_tx(op == 2 ? tha : bcast, 0x806, f, sizeof f);
}
static int arp_slot(u32 ip) {
    int old = 0;
    for (int i = 0; i < 32; i++) {
        if (arp[i].ip == ip) return i;
        if (arp[i].when < arp[old].when) old = i;
    }
    while (arp[old].wait) { struct pkt *p = arp[old].wait; arp[old].wait = p->next; kfree(p); }
    arp[old].ip = ip;
    arp[old].valid = false;
    arp[old].when = 0;
    return old;
}
static void arp_rx(const u8 *p, size_t n) {
    const struct arp *a = (const void *)p;
    if (n < sizeof *a || a->ptype != bs16(0x800)) return;
    u32 spa = bs32(a->spa);
    bool for_me = my_ip && bs32(a->tpa) == my_ip, known = false;
    for (int i = 0; i < 32; i++) known |= arp[i].ip == spa && spa;
    if (spa && (known || for_me)) {
        int s = arp_slot(spa);
        memcpy(arp[s].mac, a->sha, 6);
        arp[s].valid = true;
        arp[s].when = now_ns();
        while (arp[s].wait) {
            struct pkt *w = arp[s].wait;
            arp[s].wait = w->next;
            eth_tx(arp[s].mac, 0x800, w->data, w->len);
            kfree(w);
        }
    }
    if (for_me && a->op == bs16(1)) arp_send(2, a->sha, spa);
}

/* ---- IPv4 output ---- */
static struct pkt *pkt_new(size_t n) { struct pkt *p = kmalloc(sizeof *p + n); if (p) { p->next = NULL; p->len = (u32)n; } return p; }

/* `frame` has room for Ethernet and IP headers in front of the payload at offset 34. */
static int ip_tx(u32 src, u32 dst, u8 proto, u8 *frame, size_t payload) {
    struct ip *h = (void *)(frame + sizeof(struct eth));
    size_t len = sizeof(struct eth) + sizeof *h + payload;
    *h = (struct ip){0x45, 0, bs16((u16)(sizeof *h + payload)), bs16(ip_id++), 0, 64, proto, 0, bs32(src), bs32(dst)}; /* a router on the way may divide it */
    h->csum = bs16(fold(sum(h, sizeof *h, 0)));
    if (dst >> 24 == 127 || (dst == my_ip && my_ip)) { /* loopback */
        struct pkt *p = pkt_new(len);
        if (!p) return -ENOMEM;
        memcpy(p->data, frame, len);
        *loop_tail = p;
        loop_tail = &p->next;
        net_wake();
        return 0;
    }
    if (!dev || !dev->link(dev)) return -ENETDOWN;
    if (dst == 0xFFFFFFFF) return eth_tx(bcast, 0x800, frame, len) ? 0 : -EAGAIN;
    if (!my_ip) return -ENETUNREACH;
    u32 hop = (dst & my_mask) == (my_ip & my_mask) ? dst : my_gw;
    if (!hop) return -ENETUNREACH;
    int s = arp_slot(hop);
    u64 t = now_ns();
    if (arp[s].valid) {
        if (t - arp[s].when > 60000000000ull) { arp_send(1, NULL, hop); arp[s].when = t; }
        return eth_tx(arp[s].mac, 0x800, frame, len) ? 0 : -EAGAIN;
    }
    int queued = 0;
    for (struct pkt *q = arp[s].wait; q; q = q->next) queued++;
    if (queued < 8) {
        struct pkt *p = pkt_new(len), **t2 = &arp[s].wait;
        if (p) { memcpy(p->data, frame, len); while (*t2) t2 = &(*t2)->next; *t2 = p; }
    }
    if (t - arp[s].when > 500000000 || !arp[s].when) { arp_send(1, NULL, hop); arp[s].when = t; }
    return 0;
}

/* ---- sockets ---- */
enum tcp_state { CLOSED, LISTEN, SYN_SENT, SYN_RCVD, ESTABLISHED, FIN_WAIT1, FIN_WAIT2, CLOSING, TIME_WAIT, CLOSE_WAIT, LAST_ACK };
#define BUF 65536           /* send and receive buffer size (power of two) */
#define MAX_OOO 32

struct sock {
    struct sock *next;
    int type, err;
    bool open;              /* still referenced by a file */
    u32 lip, rip;
    u16 lport, rport;
    struct waitq q;
    struct pkt *rx, **rxt;  /* datagram queue */
    u32 rxn;
    /* TCP */
    enum tcp_state st;
    u32 una, nxt, wnd, iss, rcv, max_sent;
    u8 *sbuf, *rbuf;
    u32 sstart, slen;       /* ring: bytes from `una` on, sent or not */
    u32 rstart, rlen;
    u32 mss, cwnd, ssthresh, dupacks, adv;
    u64 srtt, rttvar, rto, timer, rtt_start, probe;
    u32 rtt_seq;
    int retries;
    bool fin_queued, peer_fin;
    struct pkt *ooo;        /* sorted; pkt.ip holds the sequence number */
    u32 nooo;
    struct sock *parent, *accept_next;
    int backlog, naccept;
    struct sock *accept_q;
};
static struct sock *socks;
static bool seq_lt(u32 a, u32 b) { return (i32)(a - b) < 0; }
static bool seq_le(u32 a, u32 b) { return (i32)(a - b) <= 0; }

static void sock_wake(struct sock *s) { wq_wake_all(&s->q); poll_notify(); }

static bool port_used(int type, u16 port) {
    for (struct sock *s = socks; s; s = s->next) if (s->type == type && s->lport == port && !s->parent && s->st != TIME_WAIT) return true;
    return false;
}
static u16 ephemeral(int type) {
    for (;;) { u16 p = (u16)(49152 + random_u64() % 16384); if (!port_used(type, p)) return p; }
}
static struct sock *sock_new(int type) {
    struct sock *s = kzalloc(sizeof *s);
    if (!s) return NULL;
    s->type = type;
    s->rxt = &s->rx;
    s->next = socks;
    socks = s;
    return s;
}
static void sock_free(struct sock *s) {
    for (struct sock **pp = &socks; *pp; pp = &(*pp)->next) if (*pp == s) { *pp = s->next; break; }
    while (s->rx) { struct pkt *p = s->rx; s->rx = p->next; kfree(p); }
    while (s->ooo) { struct pkt *p = s->ooo; s->ooo = p->next; kfree(p); }
    kfree(s->sbuf);
    kfree(s->rbuf);
    kfree(s);
}
static void dgram_deliver(struct sock *s, u32 ip, u16 port, const void *d, size_t n) {
    if (s->rxn >= 128) return;
    struct pkt *p = pkt_new(n);
    if (!p) return;
    memcpy(p->data, d, n);
    p->ip = ip;
    p->port = port;
    *s->rxt = p;
    s->rxt = &p->next;
    s->rxn++;
    sock_wake(s);
}

/* ---- UDP and DHCP ---- */
static int udp_tx(u32 src, u32 dst, u16 sport, u16 dport, const void *d, size_t n) {
    if (n > MTU - 28) return -EMSGSIZE;
    u8 *f = kmalloc(42 + n);
    if (!f) return -ENOMEM;
    struct udp *u = (void *)(f + 34);
    *u = (struct udp){bs16(sport), bs16(dport), bs16((u16)(8 + n)), 0};
    memcpy(u + 1, d, n);
    u16 c = l4_csum(src, dst, 17, u, 8 + n);
    u->csum = bs16(c ? c : 0xFFFF);
    int e = ip_tx(src, dst, 17, f, 8 + n);
    kfree(f);
    return e;
}

struct dhcp { u8 op, htype, hlen, hops; u32 xid; u16 secs, flags; u32 ci, yi, si, gi; u8 chaddr[16], pad[192]; u32 magic; u8 opt[60]; } PACKED;
static struct { int state; u32 xid, offer, server; u64 next, renew, until; int tries; } dh; /* 0 idle 1 discover 2 request 3 bound */

static void dhcp_tx(u8 type) {
    static struct dhcp d;
    memset(&d, 0, sizeof d);
    d.op = 1; d.htype = 1; d.hlen = 6;
    d.xid = dh.xid;
    d.flags = bs16(0x8000);
    memcpy(d.chaddr, dev->mac, 6);
    d.magic = bs32(0x63825363);
    u8 *o = d.opt;
    *o++ = 53; *o++ = 1; *o++ = type;
    if (type == 3) {
        u32 ip = bs32(dh.offer), sv = bs32(dh.server);
        *o++ = 50; *o++ = 4; memcpy(o, &ip, 4); o += 4;
        *o++ = 54; *o++ = 4; memcpy(o, &sv, 4); o += 4;
    }
    static const u8 tail[] = {12, 6, 'n', 'o', 'v', 'a', 'o', 's', 55, 3, 1, 3, 6, 255};
    memcpy(o, tail, sizeof tail);
    udp_tx(0, 0xFFFFFFFF, 68, 67, &d, sizeof d);
}
static void dhcp_lost(void) {
    if (my_ip) klog("net: the address is not valid any more\n");
    my_ip = my_mask = my_gw = my_dns = 0;
    poll_notify();
}
static void dhcp_rx(const u8 *p, size_t n) {
    const struct dhcp *d = (const void *)p;
    if (n < 240 || d->op != 2 || d->xid != dh.xid || memcmp(d->chaddr, dev->mac, 6)) return;
    u8 type = 0;
    u32 mask = 0, gw = 0, dns = 0, server = 0, lease = 86400;
    for (size_t i = 240; i + 1 < n && p[i] != 255;) {
        if (!p[i]) { i++; continue; }
        u8 l = p[i + 1];
        if (i + 2 + l > n) break;
        u32 v = 0;
        if (l >= 4) { memcpy(&v, p + i + 2, 4); v = bs32(v); }
        switch (p[i]) { case 53: type = p[i + 2]; break; case 1: mask = v; break; case 3: gw = v; break; case 6: dns = v; break; case 51: lease = v; break; case 54: server = v; break; }
        i += 2u + l;
    }
    u64 t = now_ns();
    if (type == 2 && dh.state == 1) {
        dh.offer = bs32(d->yi); dh.server = server; dh.state = 2; dh.tries = 0; dh.next = t + 2000000000;
        dhcp_tx(3);
    } else if (type == 5 && dh.state == 2) {
        bool changed = my_ip != dh.offer;
        my_ip = dh.offer; my_mask = mask ? mask : 0xFFFFFF00; my_gw = gw; my_dns = dns ? dns : gw;
        dh.state = 3;
        dh.renew = t + (u64)MAX(lease / 2, 30u) * 1000000000;
        dh.until = t + (u64)MAX(lease, 60u) * 1000000000;
        if (changed) klog("net: address %u.%u.%u.%u gateway %u.%u.%u.%u dns %u.%u.%u.%u\n", my_ip >> 24, my_ip >> 16 & 255, my_ip >> 8 & 255, my_ip & 255,
             my_gw >> 24, my_gw >> 16 & 255, my_gw >> 8 & 255, my_gw & 255, my_dns >> 24, my_dns >> 16 & 255, my_dns >> 8 & 255, my_dns & 255);
        poll_notify();
    } else if (type == 6 && dh.state == 2) { dhcp_lost(); dh.state = 0; dh.next = t + 1000000000; }
}
/* A cable is better than no cable; one without a link is no use, though. */
static void choose(void) {
    struct netdev *best = NULL;
    int most = -1;
    for (struct netdev *d = devs; d; d = d->next) {
        int points = d->sink ? -1 : (d->link(d) ? 2 : 0) + !d->wireless;
        if (points > most) { most = points; best = d; }
    }
    dev = best;
}
static void dhcp_timer(u64 t) {
    static bool was_up;
    static struct netdev *was;
    bool up = dev && dev->link(dev);
    if (up != was_up || (up && dev != was)) {
        was_up = up;
        if (up && was != dev) { if (was) { klog("net: %s is used now\n", dev->name); dhcp_lost(); } was = dev; } /* another way out has another address */
        poll_notify();
        if (up) { /* It may be another network now, so an address is asked for again. The one from before is used meanwhile: connections survive if only the cable was loose. */
            for (int i = 0; i < 32; i++) { arp[i].valid = false; arp[i].when = 0; }
            dh.state = 0; dh.tries = 0; dh.next = 0;
            dh.until = MIN(dh.until, t + 20000000000ull);
        }
    }
    if (!up) return;
    if (my_ip && t >= dh.until) dhcp_lost();
    if (dh.state == 3) { if (t < dh.renew) return; dh.state = 0; dh.tries = 0; dh.next = 0; }
    if (t < dh.next) return;
    if (dh.state != 1 && (dh.state != 2 || dh.tries >= 4)) { dh.state = 1; dh.tries = 0; dh.xid = (u32)random_u64(); }
    dh.next = t + (u64)MIN(1 << MIN(dh.tries, 4), 16) * 1000000000;
    dh.tries++;
    dhcp_tx(dh.state == 2 ? 3 : 1);
}

static void udp_rx(u32 src, u32 dst, const u8 *p, size_t n) {
    const struct udp *u = (const void *)p;
    if (n < 8 || bs16(u->len) < 8 || bs16(u->len) > n) return;
    n = bs16(u->len);
    if (u->csum && l4_csum(src, dst, 17, p, n)) return;
    if (bs16(u->dport) == 68) { dhcp_rx(p + 8, n - 8); return; }
    for (struct sock *s = socks; s; s = s->next)
        if (s->type == SOCK_DGRAM && s->lport == bs16(u->dport) && (!s->rip || (s->rip == src && s->rport == bs16(u->sport)))) {
            dgram_deliver(s, src, bs16(u->sport), p + 8, n - 8);
            return;
        }
}

/* ---- ICMP ---- */
static void icmp_rx(u32 src, u32 dst, const u8 *p, size_t n) {
    const struct icmp *c = (const void *)p;
    if (n < 8 || n > MTU - 20 || fold(sum(p, n, 0))) return;
    if (c->type == 8) {
        u8 *f = kmalloc(34 + n);
        if (!f) return;
        memcpy(f + 34, p, n);
        struct icmp *r = (void *)(f + 34);
        r->type = 0;
        r->csum = 0;
        r->csum = bs16(fold(sum(r, n, 0)));
        ip_tx(dst, src, 1, f, n);
        kfree(f);
    } else if (c->type == 0) {
        for (struct sock *s = socks; s; s = s->next) if (s->type == SOCK_ICMP && s->lport == bs16(c->id)) dgram_deliver(s, src, bs16(c->seq), p + 8, n - 8);
    } else if (c->type == 3 && n >= 36) { /* unreachable: tell the socket that sent the quoted packet */
        const struct ip *h = (const void *)(p + 8);
        const struct udp *u = (const void *)(p + 28);
        for (struct sock *s = socks; s; s = s->next) {
            bool hit = (h->proto == 17 && s->type == SOCK_DGRAM && s->lport == bs16(u->sport)) || (h->proto == 6 && s->type == SOCK_STREAM && s->st == SYN_SENT && s->lport == bs16(u->sport));
            if (hit) { s->err = c->code == 3 ? -ECONNREFUSED : -EHOSTUNREACH; if (s->type == SOCK_STREAM) s->st = CLOSED; sock_wake(s); }
        }
    }
}

/* ---- TCP ---- */
#define F_FIN 1
#define F_SYN 2
#define F_RST 4
#define F_PSH 8
#define F_ACK 16

static void tcp_raw(u32 src, u32 dst, u16 sport, u16 dport, u32 seq, u32 ack, u8 flags, u32 wnd, struct sock *s, u32 off, u32 n) {
    static u8 f[14 + MTU];  /* safe: never sleeps, no preemption */
    struct tcp *t = (void *)(f + 34);
    u32 hl = sizeof *t;
    *t = (struct tcp){bs16(sport), bs16(dport), bs32(seq), bs32(ack), 0, flags, bs16((u16)MIN(wnd, 65535)), 0, 0};
    if (flags & F_SYN) { u8 *o = (u8 *)(t + 1); o[0] = 2; o[1] = 4; o[2] = 1460 >> 8; o[3] = 1460 & 255; hl += 4; }
    t->off = (u8)(hl / 4 << 4);
    for (u32 i = 0; i < n;) { /* copy out of the ring */
        u32 pos = (s->sstart + off + i) & (BUF - 1), c = MIN(n - i, BUF - pos);
        memcpy((u8 *)t + hl + i, s->sbuf + pos, c);
        i += c;
    }
    t->csum = bs16(l4_csum(src, dst, 6, t, hl + n));
    ip_tx(src, dst, 6, f, hl + n);
}
static void tcp_ctl(struct sock *s, u32 seq, u8 flags) {
    s->adv = BUF - s->rlen;
    tcp_raw(s->lip, s->rip, s->lport, s->rport, seq, flags & F_ACK ? s->rcv : 0, flags, s->adv, s, 0, 0);
}
static bool fin_sent(struct sock *s) { return s->st == FIN_WAIT1 || s->st == FIN_WAIT2 || s->st == CLOSING || s->st == TIME_WAIT || s->st == LAST_ACK; }

/* Send whatever the peer's window and congestion window allow. */
static void tcp_output(struct sock *s) {
    if (s->st < ESTABLISHED || s->st == TIME_WAIT || s->st == FIN_WAIT2) return;
    u32 win = MIN(s->wnd, s->cwnd);
    for (;;) {
        u32 off = s->nxt - s->una;
        if (off >= s->slen) break;
        if (off >= win) break;
        u32 n = MIN(MIN(s->slen - off, s->mss), win - off);
        if (n < s->mss && off + n < s->slen && off) break;   /* avoid silly small segments */
        s->adv = BUF - s->rlen;
        tcp_raw(s->lip, s->rip, s->lport, s->rport, s->nxt, s->rcv, F_ACK | (off + n == s->slen ? F_PSH : 0), s->adv, s, off, n);
        if (!s->rtt_start && !seq_lt(s->nxt, s->max_sent)) { s->rtt_start = now_ns(); s->rtt_seq = s->nxt + n; }
        s->nxt += n;
        if (seq_lt(s->max_sent, s->nxt)) s->max_sent = s->nxt;
        if (!s->timer) s->timer = now_ns() + s->rto;
    }
    if (s->fin_queued && s->nxt - s->una == s->slen) {
        if (s->st == ESTABLISHED) s->st = FIN_WAIT1;
        else if (s->st == CLOSE_WAIT) s->st = LAST_ACK;
        else if (!fin_sent(s)) return;
        tcp_ctl(s, s->nxt, F_FIN | F_ACK);
        s->nxt++;
        if (seq_lt(s->max_sent, s->nxt)) s->max_sent = s->nxt;
        if (!s->timer) s->timer = now_ns() + s->rto;
    } else if (s->slen && !s->wnd && !s->timer) s->timer = now_ns() + s->rto; /* zero window probe */
}
static void tcp_closed(struct sock *s, int err) {
    s->st = CLOSED;
    s->timer = 0;
    if (err) s->err = err;
    sock_wake(s);
}
static bool tcp_buffers(struct sock *s) {
    s->sbuf = kmalloc(BUF);
    s->rbuf = kmalloc(BUF);
    s->mss = 536;
    s->cwnd = 10 * 1460;
    s->ssthresh = BUF;
    s->rto = 1000000000;
    s->iss = s->una = s->nxt = s->max_sent = (u32)random_u64();
    return s->sbuf && s->rbuf;
}
static void rtt_sample(struct sock *s, u64 r) { /* RFC 6298 */
    if (!s->srtt) { s->srtt = r; s->rttvar = r / 2; }
    else {
        u64 d = r > s->srtt ? r - s->srtt : s->srtt - r;
        s->rttvar = (3 * s->rttvar + d) / 4;
        s->srtt = (7 * s->srtt + r) / 8;
    }
    s->rto = CLAMP(s->srtt + 4 * s->rttvar, 200000000ull, 30000000000ull);
}
static void rcv_append(struct sock *s, const u8 *d, u32 n) {
    n = MIN(n, BUF - s->rlen);
    for (u32 i = 0; i < n;) {
        u32 pos = (s->rstart + s->rlen + i) & (BUF - 1), c = MIN(n - i, BUF - pos);
        memcpy(s->rbuf + pos, d + i, c);
        i += c;
    }
    s->rlen += n;
    s->rcv += n;
}

static void tcp_data(struct sock *s, u32 seq, const u8 *d, u32 n, bool fin) {
    if (seq_lt(seq, s->rcv)) { /* old bytes in front */
        u32 skip = s->rcv - seq;
        if (skip > n) skip = n;
        d += skip; n -= skip; seq += skip;
        if (seq_lt(seq, s->rcv)) { return; }
    }
    if (seq != s->rcv) { /* out of order: keep it sorted for later */
        if (s->nooo < MAX_OOO && seq - s->rcv < BUF && (n || fin)) {
            struct pkt **pp = &s->ooo, *p;
            while (*pp && seq_lt((*pp)->ip, seq)) pp = &(*pp)->next;
            if (!(*pp && (*pp)->ip == seq && (*pp)->len >= n) && (p = pkt_new(n))) { memcpy(p->data, d, n); p->ip = seq; p->port = fin; p->next = *pp; *pp = p; s->nooo++; }
        }
        return;
    }
    u32 room = BUF - s->rlen;
    rcv_append(s, d, n);
    if (fin && n <= room) { s->rcv++; s->peer_fin = true; }
    while (s->ooo && seq_le(s->ooo->ip, s->rcv) && !s->peer_fin) {
        struct pkt *p = s->ooo;
        u32 skip = s->rcv - p->ip;
        room = BUF - s->rlen;
        if (skip < p->len) rcv_append(s, p->data + skip, p->len - skip);
        if (p->port && s->rcv == p->ip + p->len) { s->rcv++; s->peer_fin = true; }
        s->ooo = p->next;
        s->nooo--;
        kfree(p);
    }
}

static void tcp_rx(u32 src, u32 dst, const u8 *p, size_t n) {
    const struct tcp *t = (const void *)p;
    if (n < sizeof *t || l4_csum(src, dst, 6, p, n)) return;
    u32 hl = (u32)(t->off >> 4) * 4;
    if (hl < 20 || hl > n) return;
    u32 seq = bs32(t->seq), ack = bs32(t->ack), dn = (u32)(n - hl);
    const u8 *d = p + hl;
    u8 fl = t->flags;
    u16 sp = bs16(t->sport), dp = bs16(t->dport);
    struct sock *s = NULL, *l = NULL;
    for (struct sock *k = socks; k; k = k->next) {
        if (k->type != SOCK_STREAM || k->lport != dp || k->st == CLOSED) continue;
        if (k->st == LISTEN) l = k;
        else if (k->rip == src && k->rport == sp) { s = k; break; }
    }
    u32 peer_mss = 536;
    if (fl & F_SYN) for (u32 i = 20; i + 1 < hl && p[i];) {
        if (p[i] == 1) { i++; continue; }
        if (p[i] == 2 && i + 3 < hl) peer_mss = (u32)(p[i + 2] << 8 | p[i + 3]);
        if (p[i + 1] < 2) break;
        i += p[i + 1];
    }
    if (!s) {
        if (l && (fl & (F_SYN | F_ACK | F_RST)) == F_SYN) { /* new connection */
            if (l->naccept >= l->backlog || !(s = sock_new(SOCK_STREAM))) return;
            if (!tcp_buffers(s)) { sock_free(s); return; }
            s->lip = dst; s->rip = src; s->lport = dp; s->rport = sp;
            s->parent = l;
            l->naccept++;
            s->rcv = seq + 1;
            s->wnd = bs16(t->wnd);
            s->mss = CLAMP(peer_mss, 64u, 1460u);
            s->st = SYN_RCVD;
            tcp_ctl(s, s->nxt++, F_SYN | F_ACK);
            s->max_sent = s->nxt;
            s->timer = now_ns() + s->rto;
        } else if (!(fl & F_RST)) {
            if (fl & F_ACK) tcp_raw(dst, src, dp, sp, ack, 0, F_RST, 0, NULL, 0, 0);
            else tcp_raw(dst, src, dp, sp, 0, seq + dn + !!(fl & F_SYN) + !!(fl & F_FIN), F_RST | F_ACK, 0, NULL, 0, 0);
        }
        return;
    }
    if (s->st == SYN_SENT) {
        if ((fl & F_ACK) && ack != s->nxt) { if (!(fl & F_RST)) tcp_raw(dst, src, dp, sp, ack, 0, F_RST, 0, NULL, 0, 0); return; }
        if (fl & F_RST) { if (fl & F_ACK) tcp_closed(s, -ECONNREFUSED); return; }
        if (!(fl & F_SYN) || !(fl & F_ACK)) return;
        s->rcv = seq + 1;
        s->una = ack;
        s->wnd = bs16(t->wnd);
        s->mss = CLAMP(peer_mss, 64u, 1460u);
        s->st = ESTABLISHED;
        s->timer = 0;
        s->retries = 0;
        if (s->rtt_start) { rtt_sample(s, now_ns() - s->rtt_start); s->rtt_start = 0; }
        tcp_ctl(s, s->nxt, F_ACK);
        sock_wake(s);
        return;
    }
    /* sequence check: anything overlapping the window, plus keep-alive style probes */
    u32 seglen = dn + !!(fl & F_SYN) + !!(fl & F_FIN), wnd = BUF - s->rlen;
    if (!(seq_lt(seq, s->rcv + MAX(wnd, 1u)) && seq_le(s->rcv, seq + seglen))) { if (!(fl & F_RST)) tcp_ctl(s, s->nxt, F_ACK); return; }
    if (fl & F_RST) { if (seq == s->rcv) tcp_closed(s, s->st == TIME_WAIT || s->st == LAST_ACK ? 0 : -ECONNRESET); return; }
    if (fl & F_SYN) { tcp_ctl(s, s->nxt, F_ACK); return; }
    if (!(fl & F_ACK)) return;

    if (s->st == SYN_RCVD) {
        if (ack != s->nxt) { tcp_raw(dst, src, dp, sp, ack, 0, F_RST, 0, NULL, 0, 0); return; }
        s->st = ESTABLISHED;
        s->una = ack;
        s->timer = 0;
        s->retries = 0;
        if (s->parent) {
            struct sock **pp = &s->parent->accept_q;
            while (*pp) pp = &(*pp)->accept_next;
            *pp = s;
            sock_wake(s->parent);
        }
    }
    if (seq_lt(s->una, ack) && seq_le(ack, s->max_sent)) {
        u32 acked = ack - s->una, data = MIN(acked, s->slen);
        bool fin_acked = fin_sent(s) && acked > data;
        s->sstart = (s->sstart + data) & (BUF - 1);
        s->slen -= data;
        s->una = ack;
        if (seq_lt(s->nxt, ack)) s->nxt = ack;
        s->retries = 0;
        s->dupacks = 0;
        s->cwnd += s->cwnd < s->ssthresh ? data : MAX(s->mss * s->mss / s->cwnd, 1u);
        s->cwnd = MIN(s->cwnd, BUF);
        if (s->rtt_start && seq_le(s->rtt_seq, ack)) { rtt_sample(s, now_ns() - s->rtt_start); s->rtt_start = 0; }
        s->timer = s->una != s->nxt ? now_ns() + s->rto : 0;
        if (fin_acked) {
            if (s->st == FIN_WAIT1) { s->st = FIN_WAIT2; if (!s->open) s->timer = now_ns() + 30000000000ull; }
            else if (s->st == CLOSING) { s->st = TIME_WAIT; s->timer = now_ns() + 5000000000ull; }
            else if (s->st == LAST_ACK) { tcp_closed(s, 0); return; }
        }
        sock_wake(s);
    } else if (ack == s->una && !dn && s->una != s->nxt && s->wnd == bs16(t->wnd) && ++s->dupacks == 3) { /* fast retransmit */
        s->ssthresh = MAX((s->nxt - s->una) / 2, 2 * s->mss);
        s->cwnd = s->ssthresh + 3 * s->mss;
        s->rtt_start = 0;
        u32 r = MIN(s->slen, s->mss);
        if (r) tcp_raw(s->lip, s->rip, s->lport, s->rport, s->una, s->rcv, F_ACK, BUF - s->rlen, s, 0, r);
    }
    s->wnd = bs16(t->wnd);

    if ((dn || (fl & F_FIN)) && s->st != TIME_WAIT) {
        if (dn && !s->open && !s->parent) { /* nobody will ever read this */
            tcp_ctl(s, s->nxt, F_RST | F_ACK);
            tcp_closed(s, -ECONNRESET);
            return;
        }
        bool had = s->peer_fin;
        if (!had) tcp_data(s, seq, d, dn, fl & F_FIN);
        if (s->peer_fin && !had) {
            if (s->st == ESTABLISHED) s->st = CLOSE_WAIT;
            else if (s->st == FIN_WAIT1) s->st = CLOSING;
            else if (s->st == FIN_WAIT2) { s->st = TIME_WAIT; s->timer = now_ns() + 5000000000ull; }
        }
        tcp_ctl(s, s->nxt, F_ACK);
        sock_wake(s);
    }
    tcp_output(s);
}

static u64 tcp_timers(u64 t) {
    u64 next = FOREVER;
    for (struct sock *s = socks, *n; s; s = n) {
        n = s->next;
        if (s->type != SOCK_STREAM) continue;
        if (s->timer && t >= s->timer) {
            s->timer = 0;
            if (s->st == TIME_WAIT || s->st == FIN_WAIT2) tcp_closed(s, 0);
            else if (++s->retries > (s->st == SYN_SENT ? 3 : 10)) tcp_closed(s, -ETIMEDOUT);
            else {
                s->rtt_start = 0;       /* Karn: never time retransmitted data */
                s->rto = MIN(s->rto * 2, 30000000000ull);
                if (s->st == SYN_SENT) tcp_ctl(s, s->una, F_SYN);
                else if (s->st == SYN_RCVD) tcp_ctl(s, s->una, F_SYN | F_ACK);
                else {
                    if (s->wnd) { s->ssthresh = MAX((s->nxt - s->una) / 2, 2 * s->mss); s->cwnd = s->mss; }
                    s->nxt = s->una;
                    if (!s->wnd && s->slen) { /* probe a closed window with one byte */
                        tcp_raw(s->lip, s->rip, s->lport, s->rport, s->una, s->rcv, F_ACK, BUF - s->rlen, s, 0, 1);
                        s->nxt = s->una + 1;
                        if (seq_lt(s->max_sent, s->nxt)) s->max_sent = s->nxt;
                        s->retries = MIN(s->retries, 5);
                    } else tcp_output(s);
                }
                s->timer = t + s->rto;
            }
        }
        if (s->st == CLOSED && !s->open) {
            if (s->parent) { /* never accepted */
                struct sock **pp = &s->parent->accept_q;
                while (*pp && *pp != s) pp = &(*pp)->accept_next;
                if (*pp) *pp = s->accept_next;
                s->parent->naccept--;
            }
            sock_free(s);
            continue;
        }
        if (s->timer) next = MIN(next, s->timer);
    }
    return next;
}

/* ---- input path and worker thread ---- */
static void ip_rx(const u8 *p, size_t n) {
    const struct ip *h = (const void *)p;
    if (n < sizeof *h || h->vihl >> 4 != 4) return;
    u32 hl = (u32)(h->vihl & 15) * 4, len = bs16(h->len);
    if (hl < 20 || len < hl || len > n || fold(sum(p, hl, 0))) return;
    if (bs16(h->frag) & 0x3FFF) return; /* fragments are not reassembled */
    u32 src = bs32(h->src), dst = bs32(h->dst);
    bool bc = dst == 0xFFFFFFFF || (my_ip && dst == (my_ip | ~my_mask));
    bool offer = (dh.state == 1 || dh.state == 2) && h->proto == 17 && len >= hl + 8 && p[hl + 2] == 0 && p[hl + 3] == 68; /* may be sent to the address it is about */
    if (my_ip && dst != my_ip && !bc && !offer && dst >> 24 != 127) return;
    if (h->proto == 1 && !bc) icmp_rx(src, dst, p + hl, len - hl);
    if (h->proto == 17) udp_rx(src, dst, p + hl, len - hl);
    if (h->proto == 6 && !bc) tcp_rx(src, dst, p + hl, len - hl);
}
void net_rx_frame(struct netdev *d, const void *f, size_t n) {
    const struct eth *e = f;
    d->rx_packets++;
    d->rx_bytes += n;
    if (d->sink) { d->sink(d, f, n); return; }
    if (n < sizeof *e || d != dev) return;
    if (e->type == bs16(0x806)) arp_rx((const u8 *)f + 14, n - 14);
    else if (e->type == bs16(0x800)) ip_rx((const u8 *)f + 14, n - 14);
}
void net_wake(void) { net_pending = true; wq_wake_all(&net_q); }

static void net_thread(void *arg) {
    (void)arg;
    for (;;) {
        net_pending = false;
        choose();
        for (struct netdev *d = devs; d; d = d->next) d->poll(d);
        while (loop_head) {
            struct pkt *p = loop_head;
            loop_head = p->next;
            if (!loop_head) loop_tail = &loop_head;
            ip_rx(p->data + 14, p->len - 14);
            kfree(p);
        }
        u64 t = now_ns();
        dhcp_timer(t);
        u64 next = MIN(tcp_timers(t), t + 500000000);
        u64 f = irq_save();
        if (!net_pending) wq_wait(&net_q, next);
        irq_restore(f);
        if (need_resched) yield(); else kernel_breathe();
    }
}
void net_init(void) { kthread_create("net", net_thread, NULL); }
struct netdev *net_find(const char *name) {
    struct netdev *d = devs;
    while (d && strcmp(d->name, name)) d = d->next;
    return d;
}
void net_register(struct netdev *d) {
    struct netdev **t = &devs;
    while (*t) t = &(*t)->next;
    *t = d;
    choose();
    klog("net: %s (%s) %02x:%02x:%02x:%02x:%02x:%02x\n", d->name, d->driver, d->mac[0], d->mac[1], d->mac[2], d->mac[3], d->mac[4], d->mac[5]);
    net_wake();
}
int net_info(struct netinfo *o) {
    if (!dev) return -ENODEV;
    memset(o, 0, sizeof *o);
    strlcpy(o->name, dev->name, sizeof o->name);
    strlcpy(o->driver, dev->driver, sizeof o->driver);
    memcpy(o->mac, dev->mac, 6);
    o->up = dev->link(dev);
    o->configured = o->up && my_ip;
    o->ip = my_ip; o->mask = my_mask; o->gateway = my_gw; o->dns = my_dns;
    o->rx_packets = dev->rx_packets; o->tx_packets = dev->tx_packets;
    o->rx_bytes = dev->rx_bytes; o->tx_bytes = dev->tx_bytes; o->rx_dropped = dev->rx_dropped;
    o->wireless = dev->wireless;
    if (o->up) { o->speed = dev->speed; o->full_duplex = dev->full; }
    return 0;
}

/* ---- socket API ---- */
static ssize_t so_read(struct file *f, void *buf, size_t n) {
    struct sock *s = f->priv;
    if (s->type != SOCK_STREAM) return sock_recvfrom(f, buf, n, NULL, FOREVER);
    int e;
    while (!s->rlen) {
        if (s->err) { e = s->err; return e; }
        if (s->peer_fin || s->st == CLOSED || s->st == LISTEN) return s->st == LISTEN ? -EINVAL : 0;
        if (f->flags & O_NONBLOCK) return -EAGAIN;
        if ((e = wq_wait(&s->q, FOREVER))) return e;
    }
    n = MIN(n, s->rlen);
    for (size_t i = 0; i < n;) {
        size_t c = MIN(n - i, BUF - s->rstart);
        memcpy((u8 *)buf + i, s->rbuf + s->rstart, c);
        s->rstart = (s->rstart + (u32)c) & (BUF - 1);
        i += c;
    }
    s->rlen -= (u32)n;
    if (s->adv < BUF / 2 && BUF - s->rlen >= BUF / 2 && s->st >= ESTABLISHED && s->st <= FIN_WAIT2) tcp_ctl(s, s->nxt, F_ACK); /* window reopened */
    return (ssize_t)n;
}
static ssize_t so_write(struct file *f, const void *buf, size_t n) {
    struct sock *s = f->priv;
    if (s->type != SOCK_STREAM) {
        struct sockaddr a = {s->rip, s->rport, 0};
        return s->rip ? sock_sendto(f, buf, n, &a) : -ENOTCONN;
    }
    size_t done = 0;
    while (done < n) {
        if (s->err) return s->err;
        if ((s->st != ESTABLISHED && s->st != CLOSE_WAIT) || s->fin_queued) return -EPIPE;
        u32 c = (u32)MIN(n - done, BUF - s->slen);
        if (!c) {
            if (f->flags & O_NONBLOCK) break;
            int e = wq_wait(&s->q, FOREVER);
            if (e) return done ? (ssize_t)done : e;
            continue;
        }
        for (u32 i = 0; i < c;) {
            u32 pos = (s->sstart + s->slen + i) & (BUF - 1), k = MIN(c - i, BUF - pos);
            memcpy(s->sbuf + pos, (const u8 *)buf + done + i, k);
            i += k;
        }
        s->slen += c;
        done += c;
        tcp_output(s);
        net_wake();
    }
    return done ? (ssize_t)done : -EAGAIN;
}
static int so_poll(struct file *f) {
    struct sock *s = f->priv;
    if (s->type != SOCK_STREAM) return (s->rx || s->err ? POLLIN : 0) | POLLOUT;
    if (s->st == LISTEN) return s->accept_q ? POLLIN : 0;
    int r = (s->rlen || s->peer_fin || s->err || s->st == CLOSED ? POLLIN : 0);
    if ((s->st == ESTABLISHED || s->st == CLOSE_WAIT) && s->slen < BUF) r |= POLLOUT;
    if (s->err) r |= POLLERR;
    if (s->st == CLOSED) r |= POLLHUP;
    return r;
}
static void so_release(struct file *f) {
    struct sock *s = f->priv;
    s->open = false;
    if (s->type != SOCK_STREAM) { sock_free(s); return; }
    if (s->st == LISTEN) {
        for (struct sock *c = socks; c; c = c->next)
            if (c->parent == s) { c->parent = NULL; if (c->st != CLOSED) { tcp_ctl(c, c->nxt, F_RST | F_ACK); c->st = CLOSED; } }
        s->st = CLOSED;
    } else if (s->st == ESTABLISHED || s->st == CLOSE_WAIT) {
        if (s->rlen) { tcp_ctl(s, s->nxt, F_RST | F_ACK); s->st = CLOSED; }
        else { s->fin_queued = true; tcp_output(s); }
    } else if (s->st == FIN_WAIT2) s->timer = now_ns() + 30000000000ull;
    else if (s->st == SYN_SENT || s->st == SYN_RCVD) s->st = CLOSED;
    net_wake(); /* the worker frees closed sockets */
}
static const struct file_ops sock_ops = {so_read, so_write, so_poll, so_release};

int sock_create(int type, struct file **out) {
    if (type < SOCK_STREAM || type > SOCK_ICMP) return -EINVAL;
    struct sock *s = sock_new(type);
    if (!s) return -ENOMEM;
    s->open = true;
    if (type == SOCK_ICMP) s->lport = ephemeral(type);
    if (!(*out = file_new(FT_SOCK, O_RDWR, &sock_ops, s))) { sock_free(s); return -ENOMEM; }
    return 0;
}
int sock_bind(struct file *f, const struct sockaddr *a) {
    struct sock *s = f->priv;
    if (s->type == SOCK_ICMP || s->lport) return -EINVAL;
    if (a->port && port_used(s->type, a->port)) return -EADDRINUSE;
    s->lport = a->port ? a->port : ephemeral(s->type);
    return 0;
}
int sock_connect(struct file *f, const struct sockaddr *a) {
    struct sock *s = f->priv;
    if (!a->ip || (!a->port && s->type != SOCK_ICMP)) return -EINVAL;
    if (s->type != SOCK_STREAM) { if (!s->lport) s->lport = ephemeral(s->type); s->rip = a->ip; s->rport = a->port; return 0; }
    if (s->st != CLOSED || s->sbuf) return -EISCONN;
    bool lo = a->ip >> 24 == 127;
    if (!lo && !my_ip) return -ENETUNREACH;
    if (!tcp_buffers(s)) return -ENOMEM;
    if (!s->lport) s->lport = ephemeral(s->type);
    s->lip = lo ? a->ip : my_ip;
    s->rip = a->ip;
    s->rport = a->port;
    s->st = SYN_SENT;
    s->rtt_start = now_ns();
    tcp_ctl(s, s->nxt++, F_SYN);
    s->max_sent = s->nxt;
    s->timer = now_ns() + s->rto;
    net_wake();
    while (s->st == SYN_SENT) { int e = wq_wait(&s->q, FOREVER); if (e) return e; }
    return s->err ? s->err : s->st == CLOSED ? -ECONNREFUSED : 0;
}
int sock_listen(struct file *f, int backlog) {
    struct sock *s = f->priv;
    if (s->type != SOCK_STREAM || !s->lport || s->st != CLOSED) return -EINVAL;
    s->backlog = CLAMP(backlog, 1, 64);
    s->st = LISTEN;
    return 0;
}
int sock_accept(struct file *f, struct file **out, struct sockaddr *peer) {
    struct sock *s = f->priv;
    if (s->type != SOCK_STREAM || s->st != LISTEN) return -EINVAL;
    while (!s->accept_q) {
        if (f->flags & O_NONBLOCK) return -EAGAIN;
        int e = wq_wait(&s->q, FOREVER);
        if (e) return e;
    }
    struct sock *c = s->accept_q;
    if (!(*out = file_new(FT_SOCK, O_RDWR, &sock_ops, c))) return -ENOMEM;
    s->accept_q = c->accept_next;
    s->naccept--;
    c->parent = NULL;
    c->open = true;
    *peer = (struct sockaddr){c->rip, c->rport, 0};
    return 0;
}
int sock_shutdown(struct file *f) {
    struct sock *s = f->priv;
    if (s->type != SOCK_STREAM || (s->st != ESTABLISHED && s->st != CLOSE_WAIT)) return -ENOTCONN;
    s->fin_queued = true;
    tcp_output(s);
    return 0;
}
ssize_t sock_sendto(struct file *f, const void *b, size_t n, const struct sockaddr *a) {
    struct sock *s = f->priv;
    if (s->type == SOCK_STREAM) return so_write(f, b, n);
    u32 src = a->ip >> 24 == 127 ? a->ip : my_ip;
    if (!src && a->ip != 0xFFFFFFFF) return -ENETUNREACH;
    int e;
    if (s->type == SOCK_DGRAM) {
        if (!s->lport) s->lport = ephemeral(SOCK_DGRAM);
        e = udp_tx(src, a->ip, s->lport, a->port, b, n);
    } else { /* ICMP echo; the address port carries the sequence number */
        if (n > MTU - 28) return -EMSGSIZE;
        u8 *k = kmalloc(42 + n);
        if (!k) return -ENOMEM;
        struct icmp *c = (void *)(k + 34);
        *c = (struct icmp){8, 0, 0, bs16(s->lport), bs16(a->port)};
        memcpy(c + 1, b, n);
        c->csum = bs16(fold(sum(c, 8 + n, 0)));
        e = ip_tx(src, a->ip, 1, k, 8 + n);
        kfree(k);
    }
    return e ? e : (ssize_t)n;
}
ssize_t sock_recvfrom(struct file *f, void *b, size_t n, struct sockaddr *a, u64 timeout) {
    struct sock *s = f->priv;
    if (s->type == SOCK_STREAM) { if (a) *a = (struct sockaddr){s->rip, s->rport, 0}; return so_read(f, b, n); }
    u64 deadline = timeout == FOREVER ? FOREVER : now_ns() + timeout;
    int e;
    while (!s->rx) {
        if (s->err) { e = s->err; s->err = 0; return e; }
        if ((e = wq_wait(&s->q, deadline))) return e;
    }
    struct pkt *p = s->rx;
    s->rx = p->next;
    if (!s->rx) s->rxt = &s->rx;
    s->rxn--;
    n = MIN(n, p->len);
    memcpy(b, p->data, n);
    if (a) *a = (struct sockaddr){p->ip, p->port, 0};
    kfree(p);
    return (ssize_t)n;
}
