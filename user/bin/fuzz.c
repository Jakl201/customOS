/* fuzz: Test program. Random system calls with hostile arguments, and damaged programs. The kernel has to
 * answer every one of them with a result or an error. fuzz [SEED] */
#include <xev.h>

static u64 s;
static u64 r64(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
static u32 rnd(u32 n) { return (u32)(r64() >> 16) % n; }
#define AREA 65536
static u8 *area;                    /* own mapping with unmapped neighbours, so results cannot damage this program */
static u64 mapped, mapped_size;     /* most recent mapping made by the test */
static void short_thread(void *p) { (void)p; SC(thread_exit); }

static u64 arg(void) {
    static const u64 odd[] = {0, 1, 2, ~0ull, ~0ull - 1, 0x7FFFFFFFFFFFull, 0x7FFFFFFFF000ull, 0x800000000000ull, 0xFFFF800000000000ull, 0xFFFFFFFF80000000ull, 0xFFFFFFFF80005000ull, 1ull << 63, 4096, 4095, 4097, 0x80000000ull, 0xFFFFFFFFull, 0x100000000ull};
    switch (rnd(10)) {
    case 0: case 1: return odd[rnd(ARRAY_LEN(odd))];
    case 2: return rnd(12);
    case 3: return (u64)area + rnd(AREA);
    case 4: return (u64)area + AREA - rnd(16);
    case 5: return (u64)"/tmp/fuzz" ;
    case 6: { static const char *const p[] = {"/", "/dev/null", "/tmp", "", "..", "/tmp/fuzz/a", "/dev/console0", "////tmp//./x/../y"}; return (u64)p[rnd(ARRAY_LEN(p))]; }
    case 7: return r64();
    case 8: return mapped + (rnd(2) ? 0 : rnd(16) * 4096);
    default: return rnd(70000);
    }
}
static u64 plausible(u32 n, u64 *b, u64 *c) { /* arguments of the calls that take structures: nearly right, so that they get further than the first check */
    if (n == SYS_map) {
        struct mapping *m = (void *)area;
        *m = (struct mapping){.addr = rnd(3) ? 0 : mapped, .size = rnd(4) ? (rnd(20) + 1) * 4096 : arg(), .offset = rnd(3) ? 0 : rnd(4) * 4096, .prot = rnd(8), .flags = rnd(2) ? MAP_PRIVATE : MAP_SHARED, .fd = (i32)rnd(20)};
        if (rnd(2)) m->flags |= MAP_ANONYMOUS;
        if (m->addr && rnd(2)) m->flags |= MAP_FIXED;
        if (m->flags & MAP_FIXED && m->addr + m->size > mapped + mapped_size) m->size = 4096;
        return (u64)m;
    }
    if (n == SYS_vm) { *b = mapped + rnd(4) * 4096; *c = (rnd(5) + 1) * 4096; return rnd(4); }
    struct localmsg *m = (void *)(area + 512);
    i32 *fds = (void *)(area + 1024);
    for (int i = 0; i < 8; i++) fds[i] = (i32)rnd(24);
    *m = (struct localmsg){area + 4096, rnd(3) ? rnd(3000) : rnd(80000), fds, rnd(9), LOCAL_NOWAIT | rnd(4)}; /* the size may reach behind the area */
    u64 op = rnd(11);
    if (op == LOCAL_ACCEPT || op == LOCAL_CONNECT) op = LOCAL_SEND; /* these can wait for ever; the program tools/xcc/mapping.c tests them */
    *b = op == LOCAL_PAIR || op == LOCAL_NEW ? (u64[]){LOCAL_STREAM, LOCAL_DGRAM, LOCAL_SEQPACKET}[rnd(3)] : rnd(24);
    *c = op == LOCAL_PAIR || op == LOCAL_PEER ? (u64)area + 2048 : op == LOCAL_SHUTDOWN || op == LOCAL_LISTEN ? rnd(5) : op == LOCAL_BIND ? (u64)"/tmp/fuzz" : (u64)m;
    return op;
}
static int child(u64 seed) { /* one batch; a crash of this process is fine, a crash of the kernel is not */
    s = seed;
    area = mmap(AREA);
    if (!area) return 1;
    if (chdir("/tmp/fuzzing")) return 2; /* what it does to "" and ".." must not hit the files of the user */
    char *v[] = {"/bin/sleep", "9", NULL};
    int none[3] = {-1, -1, -1}, victim = spawn(v[0], v, none, 0);
    for (int i = 0; i < 1500; i++) {
        u32 n = rnd(SYS_COUNT + 3);
        for (int k = 0; k < 8; k++) ((u64 *)area)[rnd(AREA / 8)] = arg();
        switch (n) { /* calls that would end the test, block for good, or reach beyond this process */
        case SYS_exit: case SYS_thread_exit: case SYS_power: case SYS_kill: case SYS_spawn: case SYS_waitpid: case SYS_keymap: case SYS_display_mode: case SYS_display_acquire: case SYS_input_attach: case SYS_settime: continue;
        case SYS_thread_create: case SYS_futex_wait: case SYS_read: case SYS_recv: case SYS_accept: case SYS_connect: case SYS_recvfrom: case SYS_poll: case SYS_sleep: if (rnd(4)) continue; break;
        }
        u64 a = arg(), b = arg(), c = arg(), d = arg(), e = arg();
        if (n == SYS_write && a < 3) a = 9;                       /* keep the console readable */
        if (n == SYS_sleep) a &= 0xFFFFF;
        if (n == SYS_debug) { /* only its own victim: whoever stops the program that watches this one waits for ever */
            if (victim <= 0) continue;
            b = (u64)victim;
            if (rnd(2)) a = rnd(11);
            if (a == DBG_WAIT) c &= 3;
        }
        if (n == SYS_poll) c &= 3;
        if (n == SYS_futex_wait || n == SYS_recv) c &= 3;
        if (n == SYS_recvfrom) e &= 3;
        if (n == SYS_munmap) { /* only its own mappings: unmapping this program's code would end the batch */
            if (!mapped || !mapped_size) continue;
            a = mapped + (rnd(3) ? rnd(4) * 4096 : 0);
            b = rnd(3) ? (rnd(5) + 1) * 4096 : mapped_size;
            if (a + b > mapped + mapped_size + 4096) continue;
        }
        if (n == SYS_thread_create && rnd(50)) {
            u64 st = (u64)mmap(16384);
            if (!st) continue;
            a = (u64)short_thread; c = st + 16384 - 8;
        }
        if (n == SYS_threadptr && rnd(20)) continue; /* the library does not get far without it */
        if ((n == SYS_map || n == SYS_vm || n == SYS_local) && rnd(8)) a = plausible(n, &b, &c);
        else if (n == SYS_vm || n == SYS_local) { if (a <= LOCAL_PEER) continue; }
        i64 res = syscall(n, a, b, c, d, e);
        if (n == SYS_map && res > 0 && a == (u64)area) { mapped = (u64)res; mapped_size = MIN(((struct mapping *)area)->size, 80ul * 4096); }
        if (n == SYS_mmap && res > 0) { mapped = (u64)res; mapped_size = a; if (a >= 8) *(volatile u64 *)res = 1; }
    }
    if (victim > 0) kill(victim);
    return 0;
}
int main(int argc, char **argv) {
    char num[32];
    u64 seed = argc > 1 ? (u64)atoi(argv[1]) : 1, own = 0;
    struct sysinfo before, after;
    int crashed = 0, killed = 0, ran = 0, refused = 0;
    if (argc > 2) return child(seed);
    mkdir("/tmp/fuzz"); mkdir("/tmp/fuzzing");
    sysinfo(&before);
    for (int i = 0; i < 40; i++) {
        mkdir("/tmp/fuzzing"); chmod("/tmp/fuzzing", 0755); /* the batch before may have deleted or locked it */
        snprintf(num, sizeof num, "%lu", (unsigned long)(seed * 1000003 + (u64)i * 7919 + 1));
        char *a[] = {argv[0], num, "child", NULL};
        int fds[3] = {-1, -1, -1}, st = 0, pid = spawn("/bin/fuzz", a, fds, 0);
        if (pid < 0) die("fuzz: spawn: %s", strerror(pid));
        u64 end = clock_ms() + 1500;
        int r;
        while (!(r = waitpid(pid, &st, WAIT_NOHANG)) && clock_ms() < end) { sleep_ms(1); own += 3; }
        if (!r) { kill(pid); waitpid(pid, &st, 0); killed++; } else if (st) crashed++;
    }
    sysinfo(&after); /* counted by the kernel, less the ones made while waiting here */
    /* damaged executables */
    size_t n;
    u8 *elf = read_file("/bin/true", &n);
    s = seed | 1;
    for (int i = 0; elf && i < 60; i++) {
        u8 *c = malloc(n);
        memcpy(c, elf, n);
        for (u32 k = 0; k < 1 + rnd(6); k++) { u32 at = rnd(4) ? rnd(MIN((u32)n, 240u)) : rnd((u32)n); if (rnd(2)) c[at] = (u8)r64(); else { u64 v = arg(); memcpy(c + MIN(at, (u32)n - 8), &v, 8); } }
        write_file("/tmp/fuzz/prog", c, rnd(5) ? n : rnd((u32)n));
        free(c);
        char *a[] = {"/tmp/fuzz/prog", NULL};
        int fds[3] = {-1, -1, -1}, st, pid = spawn("/tmp/fuzz/prog", a, fds, 0);
        if (pid < 0) { refused++; continue; }
        ran++;
        u64 end = clock_ms() + 200;
        while (!waitpid(pid, &st, WAIT_NOHANG)) { if (clock_ms() > end) { kill(pid); waitpid(pid, &st, 0); break; } sleep_ms(1); }
    }
    remove_tree("/tmp/fuzz");
    printf("fuzz: %lu calls, %d batches crashed, %d stopped after a timeout; %d damaged programs started, %d refused\n", (unsigned long)(after.syscalls - before.syscalls - own), crashed, killed, ran, refused);
    return 0;
}
