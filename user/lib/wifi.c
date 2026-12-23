/* Wi-Fi for programs: what is there comes from the kernel, wishes go to the service wifid, which remembers the networks. */
#include <xev.h>

int wifi_state(struct wifistate *s) { return (int)SC(wifi, WIFI_GET, s, 0); }
static bool better(const struct wifinet *a, const struct wifinet *b) { return a->used != b->used ? a->used : a->signal > b->signal; }
int wifi_list(struct wifinet *out, int max) { /* every name once, although a network often has several senders; the strongest first */
    static struct wifinet all[64];
    int n = (int)SC(wifi, WIFI_LIST, all, ARRAY_LEN(all)), k = 0;
    if (n < 0) return n;
    for (int i = 0; i < n; i++) {
        int j = 0;
        if (!*all[i].ssid) continue;
        while (j < k && (strcmp(out[j].ssid, all[i].ssid) || out[j].security != all[i].security)) j++;
        if (j < k && !better(&all[i], &out[j])) continue;
        if (j == k && k == max) { if (!better(&all[i], &out[k - 1])) continue; j = k - 1; }
        else if (j == k) k++;
        for (; j && better(&all[i], &out[j - 1]); j--) out[j] = out[j - 1];
        out[j] = all[i];
    }
    return k;
}
void wifi_name(char out[64], const char *ssid) { /* somebody else has chosen it: nothing in it may control a terminal */
    size_t n = 0;
    for (const char *s = ssid; *s && n < 60;) {
        u32 c = utf8_next(&s);
        if (!c) break;
        n += (size_t)utf8_put(out + n, c < 32 || (c >= 127 && c < 160) ? '?' : c);
    }
    out[n] = 0;
}
const char *wifi_error(int why) {
    static const char *const t[] = {
        [WIFI_FINE] = "There is no connection.", [WIFI_NOT_FOUND] = "The network was not found.", [WIFI_NO_ANSWER] = "The network does not answer.", [WIFI_REFUSED] = "The network refused the connection.",
        [WIFI_PASSWORD] = "The password is wrong.", [WIFI_LOST] = "The connection was lost.", [WIFI_UNSUPPORTED] = "This kind of protection is not supported.",
        [WIFI_SWITCH] = "A switch or key of the computer has turned Wi-Fi off.", [WIFI_BROKEN] = "The Wi-Fi adapter does not work."};
    return why >= 0 && why < (int)ARRAY_LEN(t) ? t[why] : "Error";
}
const char *wifi_protection(int s) {
    static const char *const t[] = {"open", "WPA2", "WPA3", "WPA", "WEP", "WPA2 Enterprise", "Wi-Fi 4 only"};
    return s >= 0 && s < (int)ARRAY_LEN(t) ? t[s] : "?";
}
bool wifi_password_fits(const char *p) { /* 8 to 63 characters, or the key itself */
    u8 key[32];
    size_t n = strlen(p);
    return n == 64 ? unhex(p, key, 32) : n >= 8 && n < 64;
}
int wifi_ask(int what, const char *ssid, int security, const char *password, struct port *answer) {
    int to = port_find("wifid");
    if (to < 0) return -ENODEV;
    struct wifiask *a;
    struct msg m = {.type = MSG_USER + what};
    if (password && *password) {
        struct msg k = {.type = MSG_USER + WIFID_KEY};
        if (!wifi_password_fits(password)) return -EINVAL;
        if (strlen(password) < 64) pbkdf2_sha1(password, (const u8 *)ssid, strlen(ssid), 4096, (u8 *)k.s);
        else unhex(password, (u8 *)k.s, 32);
        int e = port_send(to, &k);
        memset(&k, 0, sizeof k);
        if (e) return e;
    }
    a = (struct wifiask *)m.s;
    if (ssid) strlcpy(a->ssid, ssid, sizeof a->ssid);
    a->security = (u8)security;
    a->key = password && *password;
    if (answer) {
        int e = port_open(answer, NULL, PORT_SYSTEM);
        if (e < 0) return e;
        a->port = answer->id;
    }
    int e = port_send(to, &m);
    if (e && answer) close(answer->fd);
    return e;
}
int wifi_answer(struct port *p, u64 ms, struct wifiresult *r) { /* 0, or -ETIMEDOUT as long as there is none */
    struct msg m;
    int e = port_recv(p->fd, &m, ms);
    if (e) return e == -EAGAIN ? -ETIMEDOUT : e;
    memcpy(r, m.s, sizeof *r);
    return 0;
}

/* ---- for windows ---- */
bool wifi_known(const struct wifiview *v, const char *ssid) { for (int i = 0; i < v->nknown; i++) if (!strcmp(v->known[i], ssid)) return true; return false; }
const char *wifi_symbol(int signal) { return signal > -67 ? "wifi" : signal > -78 ? "wifi.2" : "wifi.1"; }
bool wifi_look(struct wifiview *v, bool again) {
    struct wifistate was = v->s;
    struct wifiresult r;
    bool had = v->there, news = false;
    int e;
    v->there = !wifi_state(&v->s);
    if (!v->there) { v->n = 0; return had; }
    if (again) {
        if (v->asking) close(v->p.fd);
        v->got = 0;
        v->asking = !wifi_ask(WIFID_KNOWN, NULL, 0, NULL, &v->p);
        if (v->s.state != WIFI_OFF && !v->s.scanning) wifi_ask(WIFID_SCAN, NULL, 0, NULL, NULL);
    }
    while (v->asking) {
        if ((e = wifi_answer(&v->p, 0, &r)) == -ETIMEDOUT) break;
        if (!e && !r.error) { if (v->got < (int)ARRAY_LEN(v->known)) strlcpy(v->known[v->got++], r.ssid, 33); news = true; continue; }
        if (!e) { news |= v->nknown != v->got; v->nknown = v->got; }
        close(v->p.fd);
        v->asking = false;
    }
    if (again || !had || was.changes != v->s.changes || was.scanned != v->s.scanned || v->s.state != was.state) {
        int n = v->s.state == WIFI_OFF ? 0 : wifi_list(v->net, ARRAY_LEN(v->net));
        v->n = MAX(n, 0);
        news = true;
    }
    return news || was.signal != v->s.signal;
}
