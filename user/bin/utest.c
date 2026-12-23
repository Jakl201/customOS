/* utest: user-mode test suite for system calls, isolation, IPC and the C library. */
#include <xev.h>

int main(int argc, char **argv);
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("  FAILED line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static int run(char *arg) {
    char *av[] = {"utest", arg, NULL};
    int st = -1, pid = spawn("/bin/utest", av, NULL, 0);
    if (pid < 0) return pid;
    waitpid(pid, &st, 0);
    return st;
}

static bool root(void) { struct cred c; return !cred_get(&c) && !c.uid; }
static void t_isolation(void) {
    CHECK(run("null") == 139);      /* null pointer write */
    CHECK(run("kernel") == 139);    /* kernel memory read */
    CHECK(run("text") == 139);      /* write to own code */
    CHECK(run("nx") == 139);        /* execute data */
    CHECK(run("priv") == 141);      /* privileged instruction: vector 13 */
    CHECK(run("div") == 128);       /* divide error: vector 0 */
    CHECK(run("stack") == 139);     /* runaway recursion hits the guard page */
    CHECK(run("exit7") == 7);
}
static void t_syscalls(void) {
    CHECK(SC(write, 1, 0xFFFF800000000000ull, 8) == -EFAULT);
    CHECK(SC(write, 1, 0xFFFFFFFF80000000ull, 8) == -EFAULT);
    CHECK(SC(write, 1, 16, 8) == -EFAULT);
    CHECK(SC(read, 0, (void *)main, 8) == -EFAULT);     /* code is not writable */
    CHECK(SC(open, 0x1234, 0) == -EFAULT);
    CHECK(SC(stat, "/", ~0ull - 7) == -EFAULT);
    CHECK(syscall(9999, 0, 0, 0, 0, 0) == -ENOSYS);
    CHECK(syscall(~0ull, 0, 0, 0, 0, 0) == -ENOSYS);
    CHECK(close(63) == -EBADF && close(-1) == -EBADF);
    CHECK(kill(99999) == -ENOENT);
    CHECK(SC(mmap, ~0ull) == -ENOMEM && SC(mmap, 0) == -ENOMEM);
    CHECK(munmap((void *)0xFFFF800000000000ull, 4096) == -EINVAL);
    CHECK(spawn("/etc/xevyron.conf", (char *[]){"x", NULL}, NULL, 0) == -EACCES); /* it is no program */
    CHECK(!write_file("/tmp/utest.x", "text", 4) && !chmod("/tmp/utest.x", 0755) && spawn("/tmp/utest.x", (char *[]){"x", NULL}, NULL, 0) == -ENOEXEC && !unlink("/tmp/utest.x"));
    struct msg m = {.type = MSG_PROC_EXIT};
    CHECK(port_send(1, &m) == -EPERM);
}
static void t_limits(void) {
    CHECK(SC(close, 0x100000000ull + 63) == -EBADF);
    int fd = open("/dev/zero", O_RDONLY);
    CHECK(fd >= 0 && SC(close, 0x7FFFFFFF00000000ull + (u64)fd) == 0 && close(fd) == -EBADF); /* descriptors are 32-bit */
    u64 t = clock_ms();
    char *p = mmap(64ull << 40);                        /* 64 TB of address space, two pages of it used */
    CHECK(p);
    p[0] = p[(64ull << 40) - 1] = 1;
    CHECK(!munmap(p, 64ull << 40) && clock_ms() - t < 1000);
    CHECK(run("oom") == 0);                             /* memory runs out inside a system call */
}
static void t_memory(void) {
    struct sysinfo a, b;
    sysinfo(&a);
    char *p = mmap(64 << 20);
    CHECK(p);
    sysinfo(&b);
    CHECK(a.mem_free - b.mem_free < 1 << 20);           /* lazily allocated */
    for (int i = 0; i < 64; i++) p[i << 20] = (char)i;
    for (int i = 0; i < 64; i++) CHECK(p[i << 20] == i && !p[(i << 20) + 1]);
    CHECK(!munmap(p, 64 << 20));
    sysinfo(&b);
    CHECK(a.mem_free - b.mem_free < 1 << 20);
    void *v[200];
    for (int r = 0; r < 5; r++) {
        for (int i = 0; i < 200; i++) { size_t n = (size_t)(i * i * 7 % 70000 + 1); v[i] = malloc(n); CHECK(v[i] && !((u64)v[i] & 15)); memset(v[i], i, n); }
        for (int i = 0; i < 200; i++) { CHECK(*(u8 *)v[i] == i); free(v[i]); }
    }
}
static void t_files(void) {
    char b[64];
    int fd = open("/home/utest.tmp", O_RDWR | O_CREAT | O_TRUNC);
    CHECK(fd >= 0);
    static u8 big[300000];
    for (size_t i = 0; i < sizeof big; i++) big[i] = (u8)(i * 31 >> 3);
    CHECK(write(fd, big, sizeof big) == sizeof big);     /* reaches into indirect blocks */
    CHECK(seek(fd, 0, SEEK_SET) == 0);
    static u8 back[300000];
    size_t got = 0;
    ssize_t r;
    while (got < sizeof back && (r = read(fd, back + got, sizeof back - got)) > 0) got += (size_t)r;
    CHECK(got == sizeof big && !memcmp(big, back, sizeof big));
    CHECK(seek(fd, 1 << 20, SEEK_SET) == 1 << 20 && write(fd, "end", 3) == 3);   /* sparse */
    CHECK(seek(fd, 500000, SEEK_SET) > 0 && read(fd, b, 4) == 4 && !b[0] && !b[3]);
    struct stat st;
    CHECK(!fstat(fd, &st) && st.size == (1 << 20) + 3);
    CHECK(!unlink("/home/utest.tmp") && stat("/home/utest.tmp", &st) == -ENOENT);
    CHECK(seek(fd, 0, SEEK_SET) == 0 && read(fd, b, 1) == 1);                       /* still readable while open */
    close(fd);
    CHECK(open("/nope/x", O_CREAT | O_WRONLY) == -ENOENT && open("/bin", O_WRONLY) == -EISDIR);
    CHECK(rmdir("/bin") == (root() ? -ENOTEMPTY : -EACCES) && unlink("/tmp") == -EBUSY);
    CHECK(rename("/home", "/home/x") == -EINVAL);
}
static void t_disks(void) { /* nothing is claimed here: this test may run on a real computer */
    static struct diskinfo d[32];
    static u8 b[8192];
    static const u8 esp[16] = {0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B};
    char id[37];
    struct diskclaim none = {0};
    struct diskstart start = {.key = DISK_KEY};
    guid_text(id, esp);
    CHECK(!strcmp(id, "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"));
    CHECK(crc32_sum(0, "123456789", 9) == 0xCBF43926 && crc32_sum(crc32_sum(0, "1234", 4), "56789", 5) == 0xCBF43926 && crc32_sum(0, "", 0) == 0);
    int n = (int)SC(disk, DISK_FIND, d, 32);
    CHECK(n >= 0 && SC(disk, DISK_FIND, d, 0) == 0 && (!n || SC(disk, DISK_FIND, (void *)main, 32) == -EFAULT));
    CHECK(SC(disk, 99, 0, 0) == (root() ? -EINVAL : -EPERM) && SC(disk, DISK_OPEN, "sata99") == (root() ? -ENODEV : -EPERM) && SC(disk, DISK_OPEN, 0x10) == (root() ? -EFAULT : -EPERM) && SC(disk, DISK_FLUSH, 63) == -EBADF && SC(disk, DISK_FLUSH, 1) == -EINVAL);
    CHECK(!root() || (SC(disk, DISK_CLAIM, &none) == -ENODEV && SC(disk, DISK_CLAIM, 8) == -EFAULT && SC(disk, DISK_STARTUP, &start) == -ENODEV && SC(disk, DISK_STARTUP, 8) == -EFAULT));
    for (int i = 0; i < n && !root(); i++) CHECK(SC(disk, DISK_OPEN, d[i].name) == -EPERM); /* not even reading */
    for (int i = 0; i < n && root(); i++) {
        i64 size = (i64)d[i].sectors * 512, unit = d[i].block;
        int fd = (int)SC(disk, DISK_OPEN, d[i].name);
        CHECK(fd >= 0 && size > 0 && (unit == 512 || unit == 4096));
        CHECK(read(fd, b, (size_t)unit) == unit && read(fd, b, 100) == -EINVAL && read(fd, (void *)main, (size_t)unit) == -EFAULT);
        CHECK(seek(fd, 1, SEEK_SET) == 1 && read(fd, b, (size_t)unit) == -EINVAL);
        CHECK(seek(fd, 0, SEEK_END) == size && read(fd, b, (size_t)unit) == 0 && seek(fd, size - unit, SEEK_SET) == size - unit && read(fd, b, sizeof b) == unit);
        CHECK(seek(fd, 0, SEEK_SET) == 0 && write(fd, b, (size_t)unit) < 0); /* whoever has only opened it cannot write to it */
        struct diskclaim c = {.key = DISK_KEY, .sectors = d[i].sectors}, x;
        memcpy(c.name, d[i].name, sizeof c.name); memcpy(c.model, d[i].model, sizeof c.model); memcpy(c.serial, d[i].serial, sizeof c.serial);
        i64 r = SC(disk, DISK_CLAIM, &c);
        CHECK(r == -EBUSY || r == -EPERM); /* it is open just now */
        x = c; x.key++; CHECK(SC(disk, DISK_CLAIM, &x) == -ENODEV);
        x = c; x.sectors--; CHECK(SC(disk, DISK_CLAIM, &x) == -ENODEV);
        x = c; x.model[0] ^= 1; CHECK(SC(disk, DISK_CLAIM, &x) == -ENODEV);
        x = c; x.serial[0] ^= 1; CHECK(SC(disk, DISK_CLAIM, &x) == -ENODEV);
        CHECK(!close(fd));
    }
}
static int next_msg(int fd, struct msg *m, u64 ms) { /* but not that some other program has ended meanwhile, which a port with PORT_EXITS is told as well */
    int e;
    while (!(e = port_recv(fd, m, ms)) && m->type == MSG_PROC_EXIT);
    return e;
}
static void t_ipc(void) {
    int p[2];
    char b[16];
    CHECK(!pipe(p));
    CHECK(write(p[1], "hello", 5) == 5 && read(p[0], b, 16) == 5 && !memcmp(b, "hello", 5));
    struct pollfd pf = {p[0], POLLIN, 0};
    u64 t = clock_ms();
    CHECK(poll(&pf, 1, 30) == 0 && clock_ms() - t >= 29);
    close(p[1]);
    CHECK(read(p[0], b, 1) == 0);
    close(p[0]);
    CHECK(!pipe(p));
    close(p[0]);
    CHECK(write(p[1], "x", 1) == -EPIPE);
    close(p[1]);

    struct port po;
    struct msg m = {.type = MSG_USER + 1}, r;
    m.q[0] = 77;
    CHECK(!port_open(&po, "utest", PORT_EXITS) && port_find("utest") == po.id);
    struct port dupe;
    CHECK(port_open(&dupe, "utest", 0) == -EEXIST);
    CHECK(next_msg(po.fd, &r, 0) == -EAGAIN && next_msg(po.fd, &r, 10) == -ETIMEDOUT);
    CHECK(!port_send(po.id, &m) && !next_msg(po.fd, &r, 100) && r.q[0] == 77 && r.pid == getpid());
    int id = (int)SC(shm_create, 100000);
    CHECK(id > 0);
    i64 a1 = SC(shm_map, id), a2 = SC(shm_map, id);
    CHECK(a1 > 0 && a2 > 0 && a1 != a2);
    *(u32 *)(a1 + 50000) = 0xCAFE;
    CHECK(*(u32 *)(a2 + 50000) == 0xCAFE);
    char arg[32];
    snprintf(arg, sizeof arg, "shm%d", id);
    CHECK(run(arg) == 13);                                /* another process may not map it uninvited */
    CHECK(!port_recv(po.fd, &r, 500) && r.type == MSG_PROC_EXIT);
    CHECK(!munmap((void *)a1, 100000) && !munmap((void *)a2, 100000) && !SC(shm_close, id));
    CHECK(SC(shm_map, id) == -ENOENT);
    close(po.fd);
}
static struct mutex mu;
static volatile int shared, crooked;
static void adder(void *a) {
    _Alignas(16) char v[16];
    char *volatile p = v;
    if ((u64)p & 15) crooked = 1; /* compilers take it for granted that the stack is aligned */
    for (int i = 0; i < 20000; i++) { mutex_lock(&mu); shared++; mutex_unlock(&mu); } *(double *)a = sqrt(*(double *)a);
}
static void t_threads(void) {
    struct thread t[4];
    double d[4] = {1, 4, 9, 16};
    for (int i = 0; i < 4; i++) CHECK(thread_start(&t[i], adder, &d[i]) > 0);
    double x = 1;
    for (int i = 0; i < 2000000; i++) x = x * 1.0000001 + 1e-9; /* FPU state must survive preemption */
    for (int i = 0; i < 4; i++) { thread_join(&t[i]); CHECK(d[i] == i + 1); }
    CHECK(shared == 80000 && !crooked);
    CHECK(x > 1.2 && x < 1.3);
}
static void t_sched(void) {
    /* A CPU hog must not starve a sleeping thread. */
    char *av[] = {"utest", "spin", NULL};
    int pid[3], st;
    for (int i = 0; i < 3; i++) pid[i] = spawn("/bin/utest", av, NULL, 0);
    u64 worst = 0, busy = clock_ns() + 400000000;
    while (clock_ns() < busy) {}                        /* be a heavy user first, then an interactive one */
    for (int i = 0; i < 20; i++) { u64 a = clock_ns(); sleep_ms(10); worst = MAX(worst, clock_ns() - a - 10000000); }
    printf("  worst wake-up delay with 3 spinning processes: %lu us\n", worst / 1000);
    CHECK(worst < 40000000);                            /* three slices of 8 ms, plus room for a busy host */
    for (int i = 0; i < 3; i++) { CHECK(!kill(pid[i])); CHECK(waitpid(pid[i], &st, 0) == pid[i] && st == 137); }
    CHECK(waitpid(-1, &st, 0) == -ECHILD);
}
/* Several cores: threads of one program run at the same time, see the same memory, and never a page that has been taken away. */
static volatile u32 rounds;
static volatile u64 *volatile page;
static u64 burn(u64 n) { volatile u64 x = 1; for (u64 i = 0; i < n; i++) x = x * 3 + i; return x; }
static void burner(void *a) { burn(*(u64 *)a); }
#define TOUCH 1000
static volatile u32 arrived;
static struct mutex counting;
static void wait_for(volatile u32 *v, u32 want) { for (int i = 0; *v != want; i++) if (i > 3000) { SC(yield); i = 0; } } /* together to the nanosecond, if there are enough cores */
static void toucher(void *a) { /* all want the same new page at the same moment: it must exist once only */
    u64 me = (u64)a;
    for (u32 r = 1; r <= TOUCH; r++) {
        wait_for(&rounds, r);
        page[me] = r;
        mutex_lock(&counting);
        arrived++;
        mutex_unlock(&counting);
    }
}
/* A page is taken away while another core writes to it all the time. That core has to notice at once, or it goes on writing to memory that belongs to somebody else by then. */
static void writer(void *a) { for (volatile u64 *p = a;; (*p)++) rounds = 1; }
static int stale(void) {
    struct thread t;
    void *p = mmap(PAGE_SIZE);
    thread_start(&t, writer, p);
    wait_for(&rounds, 1);
    munmap(p, PAGE_SIZE);
    for (u64 end = clock_ns() + 300000000; clock_ns() < end;) {}
    return 0; /* nobody has stopped it */
}
static void t_cores(void) {
    u64 idle[64];
    int n = (int)SC(cpuload, idle, ARRAY_LEN(idle)), use = MIN(n, 4);
    struct thread t[4];
    CHECK(n >= 1 && n <= 64 && SC(cpuload, idle, 0) == n && SC(cpuload, 8, 1) == -EFAULT);
    u64 work = 1 << 20, a, one, all;
    for (;; work *= 2) { a = clock_ns(); burn(work); if ((one = clock_ns() - a) > 60000000) break; }
    a = clock_ns();
    for (int i = 0; i < use; i++) CHECK(thread_start(&t[i], burner, &work) > 0);
    for (int i = 0; i < use; i++) thread_join(&t[i]);
    all = clock_ns() - a;
    printf("  %d cores; the work of one thread takes %lu ms, that of %d threads %lu ms\n", n, one / 1000000, use, all / 1000000);
    for (int i = 0; i < 4; i++) CHECK(thread_start(&t[i], toucher, (void *)(u64)i) > 0);
    int wrong = 0;
    for (u32 r = 1; r <= TOUCH; r++) {
        page = mmap(PAGE_SIZE);
        arrived = 0;
        rounds = r;
        wait_for(&arrived, 4);
        for (int i = 0; i < 4; i++) wrong += page[i] != r;
        munmap((void *)page, PAGE_SIZE);
    }
    CHECK(!wrong);
    for (int i = 0; i < 4; i++) thread_join(&t[i]);
    for (int i = 0; i < 5; i++) CHECK(run("stale") == 139);
}
static void t_math(void) {
    char b[64];
    CHECK(fabs(sin(1) - 0.8414709848078965) < 1e-14 && fabs(cos(100) - 0.8623188722876839) < 1e-12);
    CHECK(fabs(exp(1) - 2.718281828459045) < 1e-14 && fabs(log(10) - 2.302585092994046) < 1e-14 && fabs(atan(1) * 4 - PI) < 1e-14);
    CHECK(pow(2, 10) == 1024 && fabs(pow(2, 0.5) - 1.4142135623730951) < 1e-14 && fmod(7.5, 2) == 1.5);
    snprintf(b, sizeof b, "%.3f|%g|%8.2f|%.0f", 3.14159, 0.5, -2.345, 2.6);
    CHECK(!strcmp(b, "3.142|0.5|   -2.35|3") || !strcmp(b, "3.142|0.5|   -2.34|3"));
    CHECK(strtod("-12.5e2x", NULL) == -1250);
    static const struct { const char *s; u64 bits; } decimals[] = {{"0.1", 0x3fb999999999999a}, {"1e23", 0x44b52d02c7e14af6}, {"9007199254740993", 0x4340000000000000}, {"9007199254740992.99999999999999999999999999999999999", 0x4340000000000000}, {"5e-324", 0x1}, {"2.4703282292062327e-324", 0x0}, {"2.4703282292062328e-324", 0x1}, {"2.2250738585072011e-308", 0xfffffffffffff}, {"2.2250738585072014e-308", 0x10000000000000}, {"1.7976931348623157e308", 0x7fefffffffffffff}, {"1.7976931348623159e308", 0x7ff0000000000000}, {"8.98846567431158e307", 0x7fe0000000000000}, {"18446744073709549568", 0x43efffffffffffff}, {"3.14159265358979323846264338327950288", 0x400921fb54442d18}, {"123456789012345678901234567890e-10", 0x43e56a95319d63e1}, {"1448997445238699", 0x4314976c0803feac}, {"6929495644600919.5", 0x43389e56ee5e7a58}, {"1090544144181609348835077142190", 0x462b8779f2474dfb}, {"0.0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000049", 0x3e0}, {"7.2057594037927933e16", 0x4370000000000000}, {"9.796487718e67", 0x4e0d11db65e86f09}, {"8.7e-45", 0x36c8d588392c4410}, {"0.118705e80", 0x5059a1003a05566c}, {"7.51104462e256", 0x75440267e8ae0d60}, {"1.241914107032511321e-79", 0x2f8d73765271208d}, {"6.195502252e98", 0x547220da9431ff8a}, {"2.142e155", 0x602ff39794bc3b00}, {"2.232e-295", 0x2c23f1b9b09e772}, {"3.2782609e-130", 0x250d1625938d1260}, {"4.29899320306e252", 0x7462c38737e7d9c7}, {"3.986684e-99", 0x2b817093c7908143}, {"6.4387610652e124", 0x59d859ac6b323db2}, {"2.34578e-234", 0xf6dd58bdcaefd10}, {"5.2517457551e46", 0x49a265edb15a8f4a}, {"1.5609503270e23", 0x44c086f6deeedc6a}, {"2.1026837242590388e-38", 0x381c9ec88f07bebb}, {"0.446010367290e-282", 0x55094a3c5389f15}, {"8.52967109444617e292", 0x7cc1184b2a45912d}, {"0.796862662987511e-115", 0x28091e4ecfbd3b80}, {"9.1996833e-49", 0x35f583375d0be68d}};
    for (int i = 0; i < (int)ARRAY_LEN(decimals); i++) { double got = strtod(decimals[i].s, NULL); u64 bits; memcpy(&bits, &got, 8); if (bits != decimals[i].bits) printf("        %s: %lx, not %lx\n", decimals[i].s, bits, decimals[i].bits); CHECK(bits == decimals[i].bits); }
    struct date t;
    time_split(951782400, &t);
    CHECK(t.year == 2000 && t.mon == 2 && t.day == 29 && t.wday == 2);
}

/* In the live system: is the image on the medium still what the loader has read, and can nobody change it? */
static int original(void) {
    static u8 b[65536];
    char *line = (char *)read_file("/dev/cmdline", NULL), *sum = line ? strstr(line, "sum=") : NULL;
    int fd = open("/dev/original", O_RDONLY), w = open("/dev/original", O_RDWR);
    i64 n, size = 0, end = seek(fd, 0, SEEK_END);
    u32 crc = 0;
    if (fd < 0 || !sum) die("utest: this is not the live system");
    if (w >= 0) CHECK(write(w, b, 512) < 0);
    CHECK(write(fd, b, 512) < 0 && end > 1 << 20 && seek(fd, 0, SEEK_SET) == 0);
    while ((n = read(fd, b, sizeof b)) > 0) { crc = crc32_sum(crc, b, (size_t)n); size += n; }
    CHECK(size == end && seek(fd, end - 100, SEEK_SET) == end - 100 && read(fd, b, 4096) == 100 && read(fd, b, 4096) == 0);
    CHECK(seek(fd, 1024, SEEK_SET) == 1024 && read(fd, b, 8) == 8);
    CHECK(SC(mmap, 0) == -ENOMEM && crc == (u32)strtol(sum + 4, NULL, 16));
    printf("utest: original %s (%ld bytes, %08x)\n", fails ? "FAILED" : "unchanged", size, crc);
    return fails != 0;
}

/* Puts a file system through random work and compares it with what should be there. The same numbers always lead to the same work, so
 * that a second run with "check", perhaps on another day, only looks whether everything is still the same. */
#define VFILES 24
#define VMAX 400000
static u64 vseed;
static u32 vrand(u32 n) { vseed = vseed * 6364136223846793005ull + 1442695040888963407ull; return (u32)(vseed >> 33) % n; }
static int volume_test(const char *dir, u64 seed, int steps, bool check) {
    static struct { u8 *data; u32 size, name, sub; } f[VFILES];
    static const char *const kind[] = {"%s/%sf%u.dat", "%s/%sA rather long name with \303\234ml\303\244uts and a number %u.text", "%s/%sFILE%u", "%s/%s.hidden %u"};
    char p[PATH_MAX], q[PATH_MAX];
    u8 *b = malloc(VMAX);
    vseed = seed;
#define VNAME(o, i) snprintf(o, sizeof o, kind[f[i].name % 4], dir, (const char *[]){"", "sub/", "sub/Another Folder/"}[f[i].sub], f[i].name)
    if (!check) { snprintf(p, sizeof p, "%s/sub", dir); CHECK(!mkdir(p)); snprintf(p, sizeof p, "%s/sub/Another Folder", dir); CHECK(!mkdir(p)); }
    u32 names = 0;
    for (int s = 0; s < steps && fails < 5; s++) {
        int i = (int)vrand(VFILES), op = (int)vrand(10);
        if (!f[i].data) {                                       /* a new one */
            f[i].data = malloc(VMAX); f[i].size = 0; f[i].name = names++; f[i].sub = vrand(3);
            VNAME(p, i);
            if (!check) { int fd = open(p, O_RDWR | O_CREAT | O_EXCL); CHECK(fd >= 0); close(fd); }
        } else if (op == 0) {                                   /* away with it, sometimes while it is still open */
            VNAME(p, i);
            bool held = vrand(2);
            if (!check) {
                int fd = held ? open(p, O_RDWR) : -1;
                CHECK(!unlink(p) && open(p, O_RDONLY) == -ENOENT);
                if (held) { u32 n = MIN(f[i].size, 5000u); CHECK(read(fd, b, n) == n && !memcmp(b, f[i].data, n) && write(fd, "x", 1) == 1); close(fd); }
            }
            free(f[i].data); f[i].data = NULL;
        } else if (op == 1) {                                   /* another name, perhaps in another folder, perhaps in the place of another file */
            int k = (int)vrand(VFILES);
            VNAME(p, i);
            if (k != i && f[k].data && vrand(2)) {
                VNAME(q, k);
                if (!check) CHECK(!rename(p, q));
                free(f[k].data); f[k].data = NULL;
                f[i].name = f[k].name; f[i].sub = f[k].sub;
            } else {
                f[i].name = names++; f[i].sub = vrand(3);
                VNAME(q, i);
                if (!check) CHECK(!rename(p, q));
            }
        } else if (op == 2) {                                   /* shorter or longer */
            u32 n = vrand(VMAX);
            VNAME(p, i);
            if (n > f[i].size) memset(f[i].data + f[i].size, 0, n - f[i].size);
            f[i].size = n;
            if (!check) CHECK(!SC(truncate, p, n));
        } else if (op < 8) {                                    /* write somewhere, also beyond the end */
            u32 at = vrand(3) ? vrand(f[i].size + 1) : vrand(VMAX - 1), n = 1 + vrand(vrand(4) ? 3000 : 100000), from = vrand(1000);
            n = MIN(n, VMAX - at);
            VNAME(p, i);
            if (at > f[i].size) memset(f[i].data + f[i].size, 0, at - f[i].size);
            for (u32 k = 0; k < n; k++) f[i].data[at + k] = (u8)((k + from) * 2654435761u >> 13);
            f[i].size = MAX(f[i].size, at + n);
            if (!check) { int fd = open(p, O_RDWR); CHECK(fd >= 0 && seek(fd, at, SEEK_SET) == at && write(fd, f[i].data + at, n) == n); close(fd); }
        } else if (!check) {                                    /* read a piece */
            u32 at = vrand(f[i].size + 1), n = MIN(f[i].size - at, 50000u);
            VNAME(p, i);
            int fd = open(p, O_RDONLY);
            CHECK(fd >= 0 && seek(fd, at, SEEK_SET) == at && read(fd, b, n) == n && !memcmp(b, f[i].data + at, n));
            close(fd);
        } else vrand(f[i].size + 1);
    }
    int count = 0, there = 0;
    for (int i = 0; i < VFILES; i++) if (f[i].data) {
        struct stat st;
        VNAME(p, i);
        count++;
        int fd = open(p, O_RDONLY);
        CHECK(fd >= 0 && !stat(p, &st) && st.size == f[i].size && read(fd, b, VMAX) == f[i].size && !memcmp(b, f[i].data, f[i].size));
        close(fd);
    }
    for (int i = 0; i < 3; i++) {
        struct dirent d;
        snprintf(p, sizeof p, "%s%s", dir, (const char *[]){"", "/sub", "/sub/Another Folder"}[i]);
        int fd = open(p, O_RDONLY | O_DIRECTORY);
        while (readdir(fd, &d) == 1) there += d.type == FT_FILE;
        close(fd);
    }
    CHECK(there == count);
    printf("utest: volume %s, %d files\n", fails ? "FAILED" : "ok", count);
    return fails != 0;
}

static int recurse(volatile int n) { volatile char pad[512]; pad[0] = (char)n; return recurse(n + 1) + pad[0]; }

int main(int argc, char **argv) {
    if (argc > 1) {
        char *a = argv[1];
        if (!strcmp(a, "volume") && argc > 4) return volume_test(argv[2], (u64)strtol(argv[3], NULL, 10), atoi(argv[4]), argc > 5);
        if (!strcmp(a, "null")) *(volatile int *)8 = 1;
        if (!strcmp(a, "kernel")) return *(volatile int *)0xFFFFFFFF80000000ull;
        if (!strcmp(a, "text")) *(volatile u8 *)(u64)main = 0;
        if (!strcmp(a, "nx")) { static u8 code[] = {0xC3}; ((void (*)(void))(u64)code)(); }
#ifdef __XCC__ /* has no assembly in C */
        if (!strcmp(a, "div")) { volatile int z = 0; return 1 / z; }
#else
        if (!strcmp(a, "priv")) __asm__ volatile("cli");
        if (!strcmp(a, "div")) { volatile int z = 0; __asm__ volatile("idivl %0" :: "m"(z), "a"(1), "d"(0)); }
#endif
        if (!strcmp(a, "stack")) return recurse(0);
        if (!strcmp(a, "exit7")) return 7;
        if (!strcmp(a, "oom")) { /* the kernel, not this program, touches the pages first */
            char *p = mmap(1ull << 40);
            int fd = open("/dev/zero", O_RDONLY);
            i64 n, sum = 0;
            while ((n = SC(read, fd, p + sum, 65536)) > 0) sum += n;
            return n == -EFAULT && sum > 32 << 20 ? 0 : 1;
        }
        if (!strcmp(a, "spin")) for (;;) {}
        if (!strcmp(a, "stale")) return stale();
        if (!strcmp(a, "original")) return original();
        if (!strncmp(a, "shm", 3)) return (int)-SC(shm_map, atoi(a + 3));
        return 1;
    }
    static const struct { const char *n; void (*f)(void); } t[] = {
        {"isolation", t_isolation}, {"syscalls", t_syscalls}, {"limits", t_limits}, {"memory", t_memory}, {"files", t_files}, {"disks", t_disks},
        {"ipc", t_ipc}, {"threads", t_threads}, {"scheduler", t_sched}, {"cores", t_cores}, {"math", t_math},
    };
    for (u32 i = 0; i < ARRAY_LEN(t); i++) { int f = fails; t[i].f(); printf("utest: %-10s %s\n", t[i].n, f == fails ? "ok" : "FAILED"); }
    printf("utest: %s (%d checks, %d failed)\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
