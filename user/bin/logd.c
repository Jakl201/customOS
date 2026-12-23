/* logd: Service. Writes the messages of the system to /var/log/system.log, keeps the last four files, and describes every crash in /var/crash. */
#include <xev.h>

#define LOG "/var/log/system.log"
#define FULL (512 * 1024)
static const char *const why[32] = {[0] = "division by zero", [3] = "breakpoint", [4] = "overflow", [6] = "invalid instruction", [13] = "forbidden instruction or address", [14] = "access to memory that is not there", [16] = "arithmetic error", [17] = "misaligned access", [19] = "arithmetic error"};

static void crash(const struct crashinfo *c) {
    char p[PATH_MAX], t[1600];
    struct date m;
    time_split(c->time + timezone_offset(), &m);
    snprintf(p, sizeof p, "/var/crash/%u", c->uid);
    mkdir(p);
    chown(p, c->uid, GID_USERS);
    chmod(p, 0700);
    snprintf(p, sizeof p, "/var/crash/%u/%s-%04d%02d%02d-%02d%02d%02d.txt", c->uid, c->name, m.year, m.mon, m.day, m.hour, m.min, m.sec);
    int n = snprintf(t, sizeof t, "Program:  %s (process %d, user %u)\nTime:     %04d-%02d-%02d %02d:%02d:%02d\nReason:   %s\nAt:       %016lx\nAddress:  %016lx\nError:    %lx\nStack:    %016lx\n\nCalled from:\n", c->name, c->pid, c->uid, m.year, m.mon, m.day, m.hour, m.min, m.sec,
                     c->vec < 32 && why[c->vec] ? why[c->vec] : "exception", c->rip, c->addr, c->err, c->rsp);
    for (u32 i = 0; i < c->frames; i++) n += snprintf(t + n, sizeof t - (size_t)n, "  %016lx\n", c->trace[i]);
    n += snprintf(t + n, sizeof t - (size_t)n, "\nOn the computer the program was built on: llvm-symbolizer --obj=PROGRAM.elf ADDRESS\n");
    write_file(p, t, (size_t)n);
    chown(p, c->uid, GID_USERS);
    chmod(p, 0600);
}
int main(void) {
    static char b[65536];
    static struct crashinfo c[32];
    u64 at = 0, seen = 0;
    struct stat st;
    int fd = open(LOG, O_WRONLY | O_CREAT | O_APPEND);
    if (fd < 0) die("logd: %s: %s", LOG, strerror(fd));
    chown(LOG, 0, GID_ADMIN);
    chmod(LOG, 0640); /* it says who does what */
    struct date m;
    time_split(time_now() + timezone_offset(), &m);
    fdprintf(fd, "\n---- %04d-%02d-%02d %02d:%02d:%02d ----\n", m.year, m.mon, m.day, m.hour, m.min, m.sec);
    for (;;) {
        i64 n = SC(klog, b, sizeof b, &at);
        if (n > 0) write_all(fd, b, (size_t)n);
        i64 k = SC(crashes, seen, c, 32);
        for (i64 i = 0; i < k; i++) { crash(&c[i]); seen = c[i].seq; }
        if (n > 0 && !fstat(fd, &st) && st.size > FULL) {
            char from[64], to[64];
            close(fd);
            for (int i = 3; i >= 0; i--) { snprintf(to, sizeof to, LOG ".%d", i + 1); if (i) snprintf(from, sizeof from, LOG ".%d", i); else strlcpy(from, LOG, sizeof from); rename(from, to); }
            fd = open(LOG, O_WRONLY | O_CREAT | O_APPEND);
            chown(LOG, 0, GID_ADMIN);
            chmod(LOG, 0640);
        }
        sleep_ms(n > 0 ? 1000 : 2000);
    }
}
