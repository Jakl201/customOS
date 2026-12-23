/* timesyncd: Service. Asks a time server (NTP, RFC 5905) and sets the clock, after the start and then every few hours. once: just once, and say what came out. */
#include <xev.h>

static int ask(const char *server, i64 *time) {
    char host[128];
    strlcpy(host, server, sizeof host);
    char *port = strchr(host, ':');
    if (port) *port++ = 0;
    struct sockaddr a = {.port = port ? (u16)atoi(port) : 123}, from;
    int e = net_resolve(host, &a.ip);
    if (e) return e;
    int s = (int)SC(socket, SOCK_DGRAM);
    if (s < 0) return s;
    u8 q[48] = {0x23}, r[128]; /* version 4, client */
    random_get(q + 40, 8);     /* comes back in the answer: nobody who has not seen the question can answer */
    ssize_t n = sendto(s, q, sizeof q, &a);
    for (int i = 0; n >= 0 && i < 4; i++) {
        n = recvfrom(s, r, sizeof r, &from, 2000);
        if (n < 0) break;
        if (n < 48 || from.ip != a.ip || memcmp(r + 24, q + 40, 8)) { n = -EINVAL; continue; }
        if ((r[0] & 7) != 4 || !r[1] || r[1] > 15 || r[0] >> 6 == 3) { n = -EAGAIN; break; } /* it does not know the time itself */
        u64 sec = (u64)r[40] << 24 | (u64)r[41] << 16 | (u64)r[42] << 8 | r[43];
        if (sec < 0x80000000) sec += 1ull << 32; /* since 2036 */
        *time = (i64)(sec - 2208988800ull) + (r[44] >> 7);
        n = 0;
        break;
    }
    close(s);
    return (int)n;
}
int main(int argc, char **argv) {
    char v[128];
    bool once = argc > 1;
    for (int tries = 0;; tries++) {
        i64 t = 0;
        bool on = !conf_get(CONFIG_SYSTEM, "timesync", v, sizeof v) || strcmp(v, "off");
        if (!conf_get(CONFIG_SYSTEM, "timeserver", v, sizeof v)) strlcpy(v, "pool.ntp.org", sizeof v);
        int e = once || on ? ask(v, &t) : 0;
        if (!e && t) {
            i64 off = t - time_now();
            if (off > 1 || off < -1) { e = (int)SC(settime, t); if (!e) sys_log("the clock was %ld s %s, set by %s", off < 0 ? -off : off, off < 0 ? "fast" : "slow", v); }
        }
        if (once) { if (e) die("timesyncd: %s: %s", v, strerror(e)); printf("%s: %ld\n", v, t); return 0; }
        if (!e) tries = 0;
        for (u64 end = clock_ms() + (!on ? 60000ull : !e ? 4 * 3600000ull : MIN(5000ull << MIN(tries, 8), 900000ull)); clock_ms() < end;) sleep_ms(1000);
    }
}
