/* wifi: Shows the Wi-Fi networks and connects to them. */
#include <xev.h>

static int done(int e, const struct wifiresult *r) {
    if (e) die("wifi: %s", e == -ENODEV ? "the service wifid is not running" : e == -EINVAL ? "a password has 8 to 63 characters" : e == -ETIMEDOUT ? "there is no answer" : strerror(e));
    if (!r->error) return 0;
    die("wifi: %s", r->why ? wifi_error(r->why) : r->error == -ENETDOWN ? "Wi-Fi is off" : r->error == -ECANCELED ? "something else was asked for meanwhile" : r->error == -ENOENT ? "this network is not remembered" : strerror(r->error));
}
static int ask(int what, const char *name, int security, const char *password) {
    struct port p;
    struct wifiresult r = {0};
    int e = wifi_ask(what, name, security, password, &p);
    if (!e) e = wifi_answer(&p, 40000, &r);
    return done(e, &r);
}
static int look(struct wifinet *l, int max) { /* all channels, which takes a few seconds */
    struct wifistate s;
    if (wifi_state(&s)) return 0;
    u64 before = s.scanned;
    ask(WIFID_SCAN, NULL, 0, NULL);
    for (int i = 0; i < 250 && !wifi_state(&s) && s.state != WIFI_OFF && (s.scanning || s.scanned == before); i++) sleep_ms(100);
    return wifi_list(l, max);
}
static void line(const struct wifinet *w, bool known) {
    char name[64];
    wifi_name(name, w->ssid);
    printf("%c %-32s %4d dBm  channel %-3u %s%s\n", w->used ? '*' : ' ', name, w->signal, w->channel, wifi_protection(w->security), known ? ", remembered" : w->security > WIFI_WPA2 ? ", not supported" : "");
}
int main(int argc, char **argv) {
    static struct wifinet l[64];
    static char known[64][33];
    struct wifistate s;
    const char *op = argc > 1 ? argv[1] : "status", *name = argc > 2 ? argv[2] : NULL;
    char shown[64], pw[80] = "";
    int e = wifi_state(&s), nknown = 0;
    if (e) die("wifi: %s", e == -ENODEV ? "there is no Wi-Fi adapter" : strerror(e));
    if (!strcmp(op, "status")) {
        static const char *const t[] = {"off", "not connected", "connecting to", "connected to"};
        wifi_name(shown, s.ssid);
        printf("%s%s%s\n", t[s.state], s.state >= WIFI_JOINING ? " " : "", s.state >= WIFI_JOINING ? shown : "");
        if (s.state == WIFI_JOINED) printf("  %d dBm, channel %u, %s\n", s.signal, s.channel, wifi_protection(s.security));
        else if (s.why) printf("  %s\n", wifi_error((int)s.why));
        return 0;
    }
    if (!strcmp(op, "list") || !strcmp(op, "known")) {
        struct port p;
        struct wifiresult r;
        for (e = wifi_ask(WIFID_KNOWN, NULL, 0, NULL, &p); !e && !(e = wifi_answer(&p, 3000, &r)) && !r.error && nknown < 64;) strlcpy(known[nknown++], r.ssid, 33);
        if (!e && r.error != -ENOENT) done(0, &r);
        if (op[0] == 'k') { for (int i = 0; i < nknown; i++) { wifi_name(shown, known[i]); printf("%s\n", shown); } return done(e, &(struct wifiresult){0}); }
        if (s.state == WIFI_OFF) die("wifi: %s", s.why ? wifi_error((int)s.why) : "Wi-Fi is off");
        int k = look(l, 64);
        for (int i = 0; i < k; i++) { bool have = false; for (int j = 0; j < nknown; j++) have |= !strcmp(known[j], l[i].ssid); line(&l[i], have); }
        if (k <= 0) printf("No network was found.\n");
        return 0;
    }
    if (!strcmp(op, "on") || !strcmp(op, "off")) return ask(op[1] == 'n' ? WIFID_ON : WIFID_OFF, NULL, 0, NULL);
    if (!strcmp(op, "leave")) return ask(WIFID_LEAVE, NULL, 0, NULL);
    if (name && !strcmp(op, "forget")) return ask(WIFID_FORGET, name, 0, NULL);
    if (name && (!strcmp(op, "join") || !strcmp(op, "password"))) { /* password: ask for it, although it is remembered or the network says that it needs none */
        struct port p;
        struct wifiresult r = {0};
        if (strlen(name) > 32) die("wifi: a name has at most 32 characters");
        int security = -1;
        if (s.state == WIFI_OFF) die("wifi: %s", s.why ? wifi_error((int)s.why) : "Wi-Fi is off");
        for (int tries = 0; tries < 2 && security < 0; tries++) {
            int k = tries ? look(l, 64) : wifi_list(l, 64);
            for (int i = k - 1; i >= 0; i--) if (!strcmp(l[i].ssid, name)) security = l[i].security;
        }
        e = op[0] == 'p' ? 0 : wifi_ask(WIFID_JOIN, name, MAX(security, 0), NULL, &p);
        if (op[0] == 'j' && !e) { e = wifi_answer(&p, 40000, &r); close(p.fd); }
        if (op[0] == 'p' || (!e && (r.error == -EACCES || (security < 0 && r.why == WIFI_UNSUPPORTED)))) { /* it does not say its name, but it wants a password */
            if (!read_password("Password: ", pw, sizeof pw)) return 1;
            memset(&r, 0, sizeof r);
            e = wifi_ask(WIFID_JOIN, name, WIFI_WPA2, *pw ? pw : "-", &p);
            memset(pw, 0, sizeof pw);
            if (!e) e = wifi_answer(&p, 40000, &r);
        }
        done(e, &r);
        wifi_name(shown, name);
        printf("connected to %s\n", shown);
        return 0;
    }
    die("usage: wifi [status | list | join NAME | password NAME | leave | known | forget NAME | on | off]");
}
