/* wifid: Service. Remembers the Wi-Fi networks of this computer and connects to them; everybody who wants something from the
 * adapter asks here (user/lib/wifi.c). The networks with their keys are in a file that only the system can read. */
#include <xev.h>

#define FILE_NETS "/etc/wifi.networks"
#define MOST 64
struct net { char ssid[33]; u8 security, key[32]; bool hidden; u64 not_before; int fails; }; /* the one used last comes first */
static struct net nets[MOST], now_, back;       /* now_: what is being tried */
static int n;
static bool on = true, away;                    /* away: the user has disconnected, so nothing happens by itself */
static bool by_user, trying;
static int answer;                              /* the port of the one who waits for the result */
static u32 number;                              /* of what is being tried */
static u64 scan_at;
static struct { i32 pid; u8 key[32]; bool have; } given;

static void load(void) {
    char *t = (char *)read_file(FILE_NETS, NULL), *next;
    for (char *l = t; l && *l && n < MOST; l = next) { /* name in hex, security, key in hex, h: hidden */
        struct net e = {0};
        if ((next = strchr(l, '\n'))) *next++ = 0;
        char *a = strchr(l, ' '), *b = a ? strchr(a + 1, ' ') : NULL, *c = b ? strchr(b + 1, ' ') : NULL;
        size_t len = a ? (size_t)(a - l) / 2 : 0;
        if (*l == '#' || !c || !len || len > 32 || !unhex(l, (u8 *)e.ssid, len) || strlen(e.ssid) != len) continue;
        e.security = (u8)atoi(a + 1);
        if (e.security > WIFI_WPA2 || (e.security && !unhex(b + 1, e.key, 32))) continue;
        e.hidden = c[1] == 'h';
        nets[n++] = e;
    }
    free(t);
}
static void save(void) {
    static char t[64 + MOST * 150];
    size_t at = (size_t)snprintf(t, sizeof t, "# Written by wifid: name, protection, key\n");
    for (int i = 0; i < n; i++) {
        char name[66], key[66] = "-";
        hex(name, (const u8 *)nets[i].ssid, strlen(nets[i].ssid));
        if (nets[i].security) hex(key, nets[i].key, 32);
        at += (size_t)snprintf(t + at, sizeof t - at, "%s %d %s %c\n", name, nets[i].security, key, nets[i].hidden ? 'h' : '-');
    }
    struct stat st;
    if (stat(FILE_NETS, &st)) { /* nobody else may read it at any moment */
        int fd = open(FILE_NETS, O_WRONLY | O_CREAT);
        if (fd >= 0) close(fd);
        if (fd < 0 || chmod(FILE_NETS, 0600)) { sys_log("the networks cannot be saved"); return; }
    }
    int e = write_file(FILE_NETS, t, at);
    if (e) sys_log("the networks cannot be saved: %s", strerror(e));
    memset(t, 0, sizeof t);
}
static int known(const char *ssid) { for (int i = 0; i < n; i++) if (!strcmp(nets[i].ssid, ssid)) return i; return -1; }
static void forget(int i) { if (i < 0) return; memmove(nets + i, nets + i + 1, sizeof *nets * (size_t)(n - i - 1)); n--; }
static void remember(const struct net *w) {
    int i = known(w->ssid);
    if (!i && !memcmp(nets[0].key, w->key, 32) && nets[0].security == w->security && nets[0].hidden == w->hidden) { nets[0].fails = 0; nets[0].not_before = 0; return; }
    forget(i);
    if (n == MOST) n--;
    memmove(nets + 1, nets, sizeof *nets * (size_t)n);
    nets[0] = *w;
    nets[0].fails = 0;
    nets[0].not_before = 0;
    n++;
    save();
}
static void tell(int port, int error, int why, const struct net *w) {
    if (!port) return;
    struct msg m = {.type = MSG_USER};
    struct wifiresult *r = (struct wifiresult *)m.s;
    r->error = error;
    r->why = why;
    if (w) { strlcpy(r->ssid, w->ssid, sizeof r->ssid); r->security = w->security; }
    port_send(port, &m);
}
static void finish(int error, int why) { tell(answer, error, why, NULL); answer = 0; trying = by_user = false; }
static bool go(const struct net *w) {
    struct wifijoin j = {.security = w->security};
    strlcpy(j.ssid, w->ssid, sizeof j.ssid);
    memcpy(j.pmk, w->key, 32);
    i64 r = SC(wifi, WIFI_JOIN, &j, 0);
    memset(&j, 0, sizeof j);
    if (r < 0) return false;
    number = (u32)r;
    now_ = *w;
    trying = true;
    return true;
}
static bool listed(const char *ssid, i32 *signal) {
    static struct wifinet l[64];
    int k = wifi_list(l, 64);
    for (int i = 0; i < k; i++) if (!strcmp(l[i].ssid, ssid)) { if (signal) *signal = l[i].signal; return true; }
    return false;
}
static void ask(const struct msg *m) {
    const struct wifiask *a = (const struct wifiask *)m->s;
    struct wifistate s;
    int what = (int)(m->type & 0xFFFFFF) - MSG_USER, port = a->port, i;
    char name[33];
    if (what == WIFID_KEY) { given.pid = m->pid; memcpy(given.key, m->s, 32); given.have = true; return; }
    strlcpy(name, a->ssid, sizeof name);
    if (m->type >> 24 & DENY_SYSTEM) { tell(port, -EPERM, 0, NULL); return; }
    switch (what) {
    case WIFID_KNOWN:
        for (i = 0; i < n; i++) tell(port, 0, 0, &nets[i]);
        tell(port, -ENOENT, 0, NULL); /* that was all */
        return;
    case WIFID_FORGET:
        i = known(name);
        if (i >= 0) { memset(nets[i].key, 0, 32); forget(i); save(); }
        if (!wifi_state(&s) && s.state >= WIFI_JOINING && !strcmp(s.ssid, name)) { SC(wifi, WIFI_LEAVE, 0, 0); if (trying) finish(-ECANCELED, 0); }
        tell(port, i < 0 ? -ENOENT : 0, 0, NULL);
        return;
    case WIFID_SCAN: tell(port, (int)MIN(SC(wifi, WIFI_SCAN, 0, 0), 0), 0, NULL); return;
    case WIFID_LEAVE:
        if (trying) finish(-ECANCELED, 0);
        away = true;
        tell(port, (int)MIN(SC(wifi, WIFI_LEAVE, 0, 0), 0), 0, NULL);
        return;
    case WIFID_ON: case WIFID_OFF:
        if (trying) finish(-ECANCELED, 0);
        on = what == WIFID_ON;
        away = false;
        scan_at = 0;
        for (i = 0; i < n; i++) { nets[i].not_before = 0; nets[i].fails = 0; }
        conf_set(CONFIG_SYSTEM, "wifi", on ? NULL : "off");
        tell(port, (int)SC(wifi, WIFI_POWER, on, 0), 0, NULL);
        return;
    case WIFID_JOIN: {
        struct net w = {.security = a->security};
        strlcpy(w.ssid, name, sizeof w.ssid);
        i = known(name);
        if (a->key) {
            if (!given.have || given.pid != m->pid) { tell(port, -EAGAIN, 0, NULL); return; }
            memcpy(w.key, given.key, 32);
            w.security = WIFI_WPA2;
        } else if (i >= 0) w = nets[i];
        else if (w.security) { tell(port, w.security > WIFI_WPA2 ? -ENOTSUP : -EACCES, w.security > WIFI_WPA2 ? WIFI_UNSUPPORTED : WIFI_PASSWORD, NULL); return; }
        memset(&given, 0, sizeof given);
        if (trying) finish(-ECANCELED, 0);
        w.hidden = !listed(name, NULL);
        if (!go(&w)) { tell(port, -ENETDOWN, 0, NULL); return; }
        answer = port;
        by_user = true;
        away = false;
        return;
    }
    }
}
/* What to do when there is no connection: the network that was used last and is there. */
static void look_for_one(const struct wifistate *s) {
    static u64 seen;
    static int empty, hidden;
    u64 t = clock_ms();
    if (!n || s->scanning) return;
    if (s->scanned && s->scanned != seen) {
        seen = s->scanned;
        for (int i = 0; i < n; i++) if (nets[i].not_before <= t && listed(nets[i].ssid, NULL) && go(&nets[i])) { empty = 0; scan_at = 0; return; }
        for (int i = 0; i < n; i++) { /* one that does not say its name has to be asked for */
            struct net *w = &nets[(hidden + i) % n];
            if (w->hidden && w->not_before <= t && go(w)) { hidden = (hidden + i + 1) % n; scan_at = 0; return; }
        }
        scan_at = t + (empty < 3 ? 5000 : empty < 10 ? 20000 : 60000);
        empty++;
    }
    if (t >= scan_at && SC(wifi, WIFI_SCAN, 0, 0) >= 0) scan_at = t + 30000;
}
int main(void) {
    struct port p;
    struct msg m;
    char v[8];
    if (port_open(&p, "wifid", PORT_RIGHTS) < 0) die("wifid: it is running already");
    load();
    on = !conf_get(CONFIG_SYSTEM, "wifi", v, sizeof v) || strcmp(v, "off");
    bool told = false;
    for (;;) {
        struct wifistate s;
        int e = wifi_state(&s);
        if (!e && !told) { told = true; if (!on) SC(wifi, WIFI_POWER, 0, 0); continue; }
        if (!e && trying) {
            if (s.joins != number) finish(-ECANCELED, 0);
            else if (s.state == WIFI_JOINED) { remember(&now_); back = now_; finish(0, 0); }
            else if (s.state != WIFI_JOINING) {
                int i = known(now_.ssid);
                if (i >= 0 && !by_user) { /* not again and again: after half a minute, then more and more seldom */
                    u64 wait = s.why == WIFI_PASSWORD ? 300000 : MIN(5000ull << MIN(nets[i].fails, 6), 300000ull);
                    nets[i].fails++;
                    nets[i].not_before = clock_ms() + wait;
                }
                finish(-EIO, (int)s.why);
            }
        } else if (!e && on && !away && s.state == WIFI_IDLE) {
            if (*back.ssid && s.why == WIFI_LOST && known(back.ssid) >= 0) { struct net w = back; memset(&back, 0, sizeof back); go(&w); } /* maybe it was only for a moment */
            else look_for_one(&s);
        }
        e = port_recv(p.fd, &m, e ? 2000 : trying ? 100 : s.state == WIFI_JOINED || !on ? 1000 : 300);
        if (!e) ask(&m);
    }
}
