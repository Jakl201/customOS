/* Files in memory, protection, sockets between processes and descriptors that travel: what large programs from elsewhere are built on.
 * Prints one line for each thing that is wrong. mapping FOLDER [PART]: where its files go. The other words are for the processes it starts itself. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#define PAGE 4096
static int checks, failed;
static void check(bool ok, const char *what, int line) { checks++; if (!ok) { failed++; printf("mapping.c:%d: %s (errno %d)\n", line, what, errno); } }
#define CHECK(x) check(x, #x, __LINE__)
#define FAILS(x, e) (errno = 0, (x) && errno == (e))
static char path[256], self[256];
static unsigned char big[70 * PAGE];
static unsigned char pattern(size_t i) { return (unsigned char)(i * 7 + i / PAGE * 13 + 1); }
static int child(const char *what, const char *more, int fd) { /* -> its exit code, 1000 + signal; fd becomes its descriptor 7 */
    char *av[] = {self, (char *)what, (char *)more, NULL};
    posix_spawn_file_actions_t f;
    int pid, st = 0;
    posix_spawn_file_actions_init(&f);
    if (fd >= 0) posix_spawn_file_actions_adddup2(&f, fd, 7);
    int e = posix_spawn(&pid, self, &f, NULL, av, environ);
    if (e) return -e;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1000 + WTERMSIG(st);
}
static bool same(const unsigned char *p, size_t from, size_t n) { for (size_t i = 0; i < n; i++) if (p[i] != pattern(from + i)) return false; return true; }

static void t_file(void) {
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644), ro; struct stat st; char b[64];
    for (size_t i = 0; i < sizeof big; i++) big[i] = pattern(i);
    CHECK(fd >= 0 && write(fd, big, sizeof big - 100) == (ssize_t)sizeof big - 100);
    unsigned char *s = mmap(NULL, sizeof big, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0), *p = mmap(NULL, sizeof big, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0), *q = mmap(NULL, 2 * PAGE, PROT_READ, MAP_SHARED, fd, 3 * PAGE);
    CHECK(s != MAP_FAILED && p != MAP_FAILED && q != MAP_FAILED); if (s == MAP_FAILED || p == MAP_FAILED || q == MAP_FAILED) return;
    CHECK(same(p, 0, sizeof big - 100) && same(s, 0, sizeof big - 100) && same(q, 3 * PAGE, 2 * PAGE) && !s[sizeof big - 1] && !p[sizeof big - 100]);
    strcpy((char *)s + 3 * PAGE + 10, "shared"); CHECK(!strcmp((char *)q + 10, "shared") && !strcmp((char *)p + 3 * PAGE + 10, "shared")); /* p has not written there */
    CHECK(pread(fd, b, 7, 3 * PAGE + 10) == 7 && !strcmp(b, "shared")); CHECK(pwrite(fd, "through", 8, 4 * PAGE - 4) == 8 && !memcmp(s + 4 * PAGE - 4, "through", 8) && !memcmp(q + PAGE - 4, "through", 8));
    strcpy((char *)p + 5 * PAGE, "private"); CHECK(!strcmp((char *)p + 5 * PAGE, "private") && same(s + 5 * PAGE, 5 * PAGE, PAGE) && pread(fd, b, 8, 5 * PAGE) == 8 && same((unsigned char *)b, 5 * PAGE, 8));
    s[5 * PAGE + 100] = 77; CHECK(p[5 * PAGE + 100] == pattern(5 * PAGE + 100)); /* its page is a copy now */
    CHECK(!madvise(p + 5 * PAGE, PAGE, MADV_DONTNEED) && p[5 * PAGE] == pattern(5 * PAGE) && p[5 * PAGE + 100] == 77);
    CHECK(!msync(s, sizeof big, MS_SYNC) && !fstat(fd, &st) && st.st_size == (off_t)sizeof big - 100);
    /* it becomes shorter and longer again: what was cut off is gone, for all of them */
    memset(s + 10 * PAGE, 9, PAGE); CHECK(!ftruncate(fd, 10 * PAGE + 5) && s[10 * PAGE + 4] == 9 && s[10 * PAGE + 5] == 0); s[10 * PAGE + 50] = 1; /* behind the end */
    CHECK(!ftruncate(fd, 20 * PAGE) && s[10 * PAGE + 4] == 9 && s[10 * PAGE + 50] == 0 && s[11 * PAGE] == 0 && s[20 * PAGE - 1] == 0);
    s[12 * PAGE] = 5; CHECK(pread(fd, b, 1, 12 * PAGE) == 1 && b[0] == 5); CHECK(child("behind", path, -1) == 1011);
    /* pieces of a mapping */
    CHECK(!munmap(s + 4 * PAGE, 3 * PAGE) && s[3 * PAGE] == pattern(3 * PAGE) && s[7 * PAGE + 1] == pattern(7 * PAGE + 1)); s[7 * PAGE] = 200; CHECK(p[7 * PAGE] == 200);
    void *at = mmap(s + 4 * PAGE, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0); CHECK(at == s + 4 * PAGE && s[4 * PAGE] == 0);
    CHECK(FAILS(mmap(s, PAGE, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == MAP_FAILED, EEXIST)); at = mmap(s + 5 * PAGE, PAGE, PROT_READ, MAP_SHARED | MAP_FIXED, fd, 7 * PAGE); CHECK(at == s + 5 * PAGE && s[5 * PAGE] == 200);
    close(fd); CHECK(s[1] == pattern(1)); s[2] = 123; /* a mapping does not need the descriptor */
    CHECK(!munmap(s, sizeof big) && !munmap(p, sizeof big) && !munmap(q, 2 * PAGE)); ro = open(path, O_RDONLY); CHECK(pread(ro, b, 3, 0) == 3 && b[2] == 123);
    CHECK(FAILS(mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, ro, 0) == MAP_FAILED, EACCES)); s = mmap(NULL, PAGE, PROT_READ, MAP_SHARED, ro, 0); CHECK(FAILS(mprotect(s, PAGE, PROT_READ | PROT_WRITE) == -1, EACCES)); munmap(s, PAGE);
    CHECK((p = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE, ro, 0)) != MAP_FAILED && (p[0] = 1) && pread(ro, b, 1, 0) == 1 && b[0] == (char)pattern(0)); munmap(p, PAGE);
    int wo = open(path, O_WRONLY), dir = open("/tmp", O_RDONLY); CHECK(FAILS(mmap(NULL, PAGE, PROT_READ, MAP_SHARED, wo, 0) == MAP_FAILED, EACCES) && FAILS(mmap(NULL, PAGE, PROT_READ, MAP_SHARED, dir, 0) == MAP_FAILED, ENODEV) && FAILS(mmap(NULL, PAGE, PROT_READ, MAP_SHARED, 99, 0) == MAP_FAILED, EBADF) && FAILS(mmap(NULL, PAGE, PROT_READ, MAP_SHARED, ro, 5) == MAP_FAILED, EINVAL) && FAILS(mmap(NULL, 0, PROT_READ, MAP_SHARED, ro, 0) == MAP_FAILED, EINVAL) && FAILS(mmap(NULL, PAGE, PROT_READ, 0, ro, 0) == MAP_FAILED, EINVAL)); close(wo); close(dir);
    /* the kernel itself brings the pages in, and copies them, when a call uses the memory */
    p = mmap(NULL, 20 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE, ro, 0); int fd2 = open("/tmp/mapping.copy", O_RDWR | O_CREAT | O_TRUNC, 0600); CHECK(write(fd2, p, 20 * PAGE) == 20 * PAGE && lseek(fd2, 0, SEEK_SET) == 0 && read(fd2, p + 1, 19 * PAGE) == 19 * PAGE && p[1] == pattern(0) && p[2] == pattern(1)); close(fd2); unlink("/tmp/mapping.copy"); munmap(p, 20 * PAGE); close(ro);
    /* deleted, but still there for whoever has it */
    fd = open(path, O_RDWR); s = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); close(fd); CHECK(!unlink(path) && s[1] == pattern(1)); s[0] = 3; CHECK(!munmap(s, PAGE) && access(path, F_OK) == -1);
}
static void t_protect(void) {
    unsigned char *p = mmap(NULL, 8 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); CHECK(p != MAP_FAILED);
    for (int i = 0; i < 8; i++) p[i * PAGE] = (unsigned char)(i + 1);
    CHECK(!mprotect(p + 2 * PAGE, 3 * PAGE, PROT_READ) && p[3 * PAGE] == 4 && !mprotect(p + 3 * PAGE, PAGE, PROT_NONE) && !mprotect(p + 3 * PAGE, PAGE, PROT_READ | PROT_WRITE) && p[3 * PAGE] == 4 && (p[3 * PAGE] = 40) == 40 && p[2 * PAGE] == 3);
    int fd = open("/dev/zero", O_RDONLY); CHECK(FAILS(read(fd, p + 2 * PAGE, 10) == -1, EFAULT) && read(fd, p + 3 * PAGE, 10) == 10 && !p[3 * PAGE]); close(fd);
    CHECK(!mprotect(p, 8 * PAGE, PROT_READ | PROT_WRITE) && FAILS(mprotect(p, 9 * PAGE, PROT_READ) == -1, ENOMEM) && FAILS(mprotect(p + 1, PAGE, PROT_READ) == -1, EINVAL) && FAILS(mprotect(p, PAGE, PROT_WRITE | PROT_EXEC) == -1, EACCES) && FAILS(mmap(NULL, PAGE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED, EACCES) && FAILS(mmap(NULL, PAGE, PROT_READ | PROT_EXEC, MAP_SHARED | MAP_ANONYMOUS, -1, 0) == MAP_FAILED, EACCES));
    static const unsigned char code[] = {0x8D, 0x47, 0x05, 0xC3}; /* return n + 5 */
    memcpy(p, code, sizeof code); CHECK(!mprotect(p, PAGE, PROT_READ | PROT_EXEC) && ((int (*)(int))p)(37) == 42 && !mprotect(p, PAGE, PROT_READ | PROT_WRITE) && (p[2] = 6) && !mprotect(p, PAGE, PROT_READ | PROT_EXEC) && ((int (*)(int))p)(37) == 43);
    CHECK(child("write-code", NULL, -1) == 1011 && child("run-data", NULL, -1) == 1011 && child("touch-none", NULL, -1) == 1011 && child("write-read", NULL, -1) == 1011);
    CHECK(!madvise(p + PAGE, PAGE, MADV_DONTNEED) && p[PAGE] == 0 && p[2 * PAGE] == 3); munmap(p, 8 * PAGE);
    p = mmap(NULL, (size_t)1 << 40, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); CHECK(p != MAP_FAILED); size_t half = (size_t)1 << 39; CHECK(!mprotect(p + half, 2 * PAGE, PROT_READ | PROT_WRITE) && (p[half] = 1) && !munmap(p, (size_t)1 << 40)); /* reserve a lot, use a little */
    /* from a file: the code is a copy, so nobody can change it through the file while it runs */
    fd = memfd_create("code", 0); unsigned char *w = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); CHECK(!ftruncate(fd, PAGE)); memcpy(w, code, sizeof code); p = mmap(NULL, PAGE, PROT_READ | PROT_EXEC, MAP_PRIVATE, fd, 0); CHECK(((int (*)(int))p)(1) == 6); w[2] = 9; CHECK(((int (*)(int))p)(1) == 6); munmap(w, PAGE); munmap(p, PAGE); close(fd);
}
static volatile bool stop; static unsigned char *shaky; static int torn;
static void *reader(void *n) { unsigned sum = 0; while (!stop) { for (int i = 0; i < 16; i++) { unsigned char c = shaky[i * PAGE]; sum += c; if (c != i + 1) torn++; } } return (void *)(long)(sum != 0); }
static void *maker(void *arg) { for (int i = 0; i < 400; i++) { size_t n = (size_t)(i % 7 + 1) * PAGE; unsigned char *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (p == MAP_FAILED) return (void *)1; for (size_t k = 0; k < n; k += PAGE) if (p[k]++) return (void *)2; if (munmap(p, n)) return (void *)3; } return arg; }
static void t_threads(void) { /* protection changes under the feet of others that only read */
    pthread_t r[3], m[3]; void *x; int bad = 0;
    shaky = mmap(NULL, 16 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); for (int i = 0; i < 16; i++) shaky[i * PAGE] = (unsigned char)(i + 1);
    for (int i = 0; i < 3; i++) { CHECK(!pthread_create(&r[i], NULL, reader, NULL)); CHECK(!pthread_create(&m[i], NULL, maker, NULL)); }
    for (int i = 0; i < 1500; i++) { if (mprotect(shaky + i % 9 * PAGE, (size_t)(i % 5 + 1) * PAGE, PROT_READ)) bad++; if (mprotect(shaky + i % 9 * PAGE, (size_t)(i % 5 + 1) * PAGE, PROT_READ | PROT_WRITE)) bad++; shaky[i % 16 * PAGE + 8]++; }
    for (int i = 0; i < 3; i++) { pthread_join(m[i], &x); CHECK(!x); } stop = true; for (int i = 0; i < 3; i++) pthread_join(r[i], &x); CHECK(!bad && !torn);
    CHECK(!munmap(shaky, 16 * PAGE));
}
static void t_shared(void) {
    int fd = memfd_create("numbers", 0); struct stat st; CHECK(fd >= 0 && !ftruncate(fd, 3 * PAGE) && !fstat(fd, &st) && st.st_size == 3 * PAGE); volatile int *n = mmap(NULL, 3 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(n != MAP_FAILED); if (n == MAP_FAILED) return; n[0] = 41; CHECK(child("count", NULL, fd) == 0 && n[0] == 42 && n[2 * PAGE / 4] == 7); munmap((void *)n, 3 * PAGE); int back = 0; CHECK(pread(fd, &back, 4, 0) == 4 && back == 42); close(fd);
    fd = shm_open("/mapping-test", O_RDWR | O_CREAT | O_EXCL, 0600); CHECK(fd >= 0 && !ftruncate(fd, PAGE)); n = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); close(fd); n[0] = 5; CHECK(child("named", NULL, -1) == 0 && n[0] == 6 && !shm_unlink("/mapping-test") && shm_open("/mapping-test", O_RDWR, 0) == -1); munmap((void *)n, PAGE);
    n = mmap(NULL, 2 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0); CHECK(n != MAP_FAILED && !n[0] && (n[PAGE / 4] = 3) == 3 && !munmap((void *)n, 2 * PAGE));
}

static ssize_t give(int s, const char *text, const int *fds, int n) {
    char c[CMSG_SPACE(64 * sizeof(int))]; struct iovec v[2] = {{(void *)text, 2}, {(void *)(text + 2), strlen(text) - 1}}; struct msghdr m = {.msg_iov = v, .msg_iovlen = 2};
    memset(c, 0, sizeof c); if (n) { m.msg_control = c; m.msg_controllen = CMSG_SPACE(n * sizeof(int)); struct cmsghdr *h = CMSG_FIRSTHDR(&m); h->cmsg_level = SOL_SOCKET; h->cmsg_type = SCM_RIGHTS; h->cmsg_len = CMSG_LEN(n * sizeof(int)); memcpy(CMSG_DATA(h), fds, n * sizeof(int)); }
    return sendmsg(s, &m, 0);
}
static ssize_t get(int s, char *text, size_t size, int *fds, int *n, int *flags) {
    char c[CMSG_SPACE(64 * sizeof(int))]; struct iovec v[2] = {{text, 3}, {text + 3, size - 3}}; struct msghdr m = {.msg_iov = v, .msg_iovlen = 2, .msg_control = *n ? c : NULL, .msg_controllen = *n ? CMSG_LEN(*n * sizeof(int)) : 0};
    ssize_t r = recvmsg(s, &m, flags ? *flags : 0); struct cmsghdr *h = r >= 0 ? CMSG_FIRSTHDR(&m) : NULL; *n = 0; if (flags) *flags = m.msg_flags;
    if (h && h->cmsg_level == SOL_SOCKET && h->cmsg_type == SCM_RIGHTS) { *n = (int)((h->cmsg_len - CMSG_LEN(0)) / sizeof(int)); memcpy(fds, CMSG_DATA(h), *n * sizeof(int)); }
    return r;
}
static int open_files(void) { int n = 0; for (int i = 0; i < 256; i++) n += fcntl(i, F_GETFL) >= 0; return n; }
static int one[2]; static size_t moved;
static void *pump(void *arg) { static unsigned char b[5000]; ssize_t r; while ((r = read(one[1], b, sizeof b)) > 0) { for (ssize_t i = 0; i < r; i++) if (b[i] != pattern(moved + (size_t)i)) return (void *)1; moved += (size_t)r; } return arg; }
static void t_local(void) {
    int s[2], t[2], fds[64], n, fl, before = open_files(); char b[256]; pthread_t th; void *x; struct stat st;
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, s) && write(s[0], "hello", 5) == 5 && write(s[0], " you", 4) == 4 && read(s[1], b, 100) == 9 && !memcmp(b, "hello you", 9) && !fstat(s[0], &st) && S_ISSOCK(st.st_mode));
    CHECK(FAILS(recv(s[1], b, 1, MSG_DONTWAIT) == -1, EAGAIN)); struct pollfd p = {s[1], POLLIN | POLLOUT, 0}; CHECK(poll(&p, 1, 0) == 1 && p.revents == POLLOUT); send(s[0], "abc", 3, 0); CHECK(poll(&p, 1, 0) == 1 && p.revents == (POLLIN | POLLOUT) && recv(s[1], b, 2, MSG_PEEK) == 2 && recv(s[1], b, 9, 0) == 3 && !memcmp(b, "abc", 3));
    /* a file, a pipe and shared memory go to the other side, and come out as new descriptors for the same things */
    int m = memfd_create("x", 0), pp[2]; CHECK(!pipe(pp) && write(m, "content", 7) == 7); fds[0] = m; fds[1] = pp[1]; CHECK(send(s[0], "--", 2, 0) == 2 && give(s[0], "take it", fds, 2) == 8 && send(s[0], "rest", 4, 0) == 4); close(m); close(pp[1]);
    n = 2; fl = 0; CHECK(get(s[1], b, 100, fds, &n, &fl) == 2 && !n); n = 2; fl = 0; CHECK(get(s[1], b, 100, fds, &n, &fl) == 8 && n == 2 && !strcmp(b, "take it") && !fl); CHECK(pread(fds[0], b, 7, 0) == 7 && !memcmp(b, "content", 7) && write(fds[1], "z", 1) == 1 && read(pp[0], b, 1) == 1 && *b == 'z'); close(fds[1]); CHECK(read(pp[0], b, 1) == 0); close(fds[0]); close(pp[0]); CHECK(read(s[1], b, 9) == 4);
    /* too little room for descriptors: the rest is closed, and the program hears about it */
    CHECK(!pipe(pp)); fds[0] = fds[1] = fds[2] = pp[1]; give(s[0], "three", fds, 3); close(pp[1]); n = 1; fl = 0; CHECK(get(s[1], b, 100, fds, &n, &fl) == 6 && n == 1 && fl == MSG_CTRUNC); close(fds[0]); CHECK(read(pp[0], b, 1) == 0); fds[0] = 200; CHECK(FAILS(give(s[0], "bad", fds, 1) == -1, EBADF)); close(pp[0]);
    CHECK(!shutdown(s[0], SHUT_WR) && read(s[1], b, 1) == 0 && write(s[1], "x", 1) == 1 && read(s[0], b, 1) == 1 && FAILS(write(s[0], "x", 1) == -1, EPIPE)); close(s[0]); p.fd = s[1]; CHECK(poll(&p, 1, 0) == 1 && p.revents & POLLHUP && FAILS(write(s[1], "x", 1) == -1, EPIPE)); close(s[1]);
    /* messages keep their borders */
    CHECK(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, s) && send(s[0], "one", 3, 0) == 3 && send(s[0], "three", 5, 0) == 5); n = 0; fl = 0; CHECK(recv(s[1], b, 100, 0) == 3 && get(s[1], b, 4, fds, &n, &fl) == 4 && fl == MSG_TRUNC && FAILS(recv(s[1], b, 9, 0) == -1, EAGAIN) && FAILS(send(s[0], big, sizeof big, 0) == -1, EMSGSIZE)); n = 0; while (send(s[0], "", 0, 0) == 0 && n < 100000) n++; CHECK(errno == EAGAIN && n > 100 && n < 100000); close(s[0]); close(s[1]);
    /* a lot through a small opening */
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, one) && !pthread_create(&th, NULL, pump, NULL)); for (size_t i = 0; i < sizeof big; i++) big[i] = pattern(i); for (int i = 0; i < 1; i++) CHECK(send(one[0], big, sizeof big, 0) == (ssize_t)sizeof big); close(one[0]); pthread_join(th, &x); CHECK(!x && moved == sizeof big); close(one[1]);
    /* sockets that are only on their way to themselves: the pipe in there has to be closed, or read() would wait for ever */
    for (int i = 0; i < 50; i++) { if (pipe(pp) || socketpair(AF_UNIX, SOCK_STREAM, 0, s) || socketpair(AF_UNIX, SOCK_STREAM, 0, t)) { CHECK(false); break; } fds[0] = s[0]; fds[1] = s[1]; fds[2] = t[0]; fds[3] = pp[1]; give(s[0], "loop", fds, 4); give(t[0], "loop", fds, 2); fds[0] = t[1]; give(s[1], "loop", fds, 1); close(s[0]); close(s[1]); close(t[0]); close(t[1]); close(pp[1]); fl = read(pp[0], b, 1) != 0; close(pp[0]); if (fl) { CHECK(!fl); break; } }
    /* one inside the other, deep: letting go of the first must not be a recursion */
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, s)); for (int i = 0; i < 3000; i++) { if (socketpair(AF_UNIX, SOCK_STREAM, 0, t)) { CHECK(false); break; } give(t[0], "deep", s, 2); close(s[0]); close(s[1]); s[0] = t[0]; s[1] = t[1]; } close(s[0]); close(s[1]);
    CHECK(open_files() == before);
}
static void t_names(void) {
    int l = socket(AF_UNIX, SOCK_STREAM, 0), c, a, n, fds[4]; struct sockaddr_un u = {AF_UNIX, "/tmp/mapping.socket"}; socklen_t un = sizeof u; struct ucred who; char b[64];
    CHECK(l >= 0 && !bind(l, (struct sockaddr *)&u, sizeof u) && !listen(l, 2)); c = socket(AF_UNIX, SOCK_STREAM, 0); CHECK(FAILS(bind(c, (struct sockaddr *)&u, sizeof u) == -1, EADDRINUSE) && FAILS(write(c, "x", 1) == -1, ENOTCONN) && !connect(c, (struct sockaddr *)&u, sizeof u) && write(c, "early", 5) == 5);
    a = accept(l, (struct sockaddr *)&u, &un); CHECK(a >= 0 && u.sun_family == AF_UNIX && read(a, b, 9) == 5); un = sizeof who; CHECK(!getsockopt(a, SOL_SOCKET, SO_PEERCRED, &who, &un) && who.pid == getpid() && who.uid == getuid()); close(a); CHECK(read(c, b, 1) == 0); close(c);
    char *av[] = {self, (char *)"connect", NULL}; int pid; CHECK(!posix_spawn(&pid, self, NULL, NULL, av, environ)); a = accept(l, NULL, NULL); n = 1; CHECK(a >= 0 && get(a, b, sizeof b, fds, &n, NULL) == 9 && n == 1 && !strcmp(b, "from him")); un = sizeof who; CHECK(!getsockopt(a, SOL_SOCKET, SO_PEERCRED, &who, &un) && who.pid == pid);
    volatile int *v = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fds[0], 0); CHECK(v != MAP_FAILED && v[0] == 1234); v[1] = 99; CHECK(write(a, "k", 1) == 1); int st; waitpid(pid, &st, 0); CHECK(WIFEXITED(st) && !WEXITSTATUS(st)); munmap((void *)v, PAGE); close(a); close(fds[0]); close(l);
    c = socket(AF_UNIX, SOCK_STREAM, 0); strcpy(u.sun_path, "/tmp/mapping.socket"); u.sun_family = AF_UNIX; CHECK(FAILS(connect(c, (struct sockaddr *)&u, sizeof u) == -1, ECONNREFUSED)); close(c);
}
static void t_spawn(void) { /* more descriptors than three for a new process */
    int s[2]; char b[8]; posix_spawn_file_actions_t f; int pid, st; char *av[] = {self, (char *)"seven", NULL};
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, s)); posix_spawn_file_actions_init(&f); CHECK(!posix_spawn_file_actions_adddup2(&f, s[1], 7) && !posix_spawn_file_actions_adddup2(&f, s[1], 40) && !posix_spawn_file_actions_addclose(&f, 40)); CHECK(!posix_spawn(&pid, self, &f, NULL, av, environ)); close(s[1]);
    CHECK(read(s[0], b, 8) == 2 && !memcmp(b, "ok", 2)); waitpid(pid, &st, 0); CHECK(!st); close(s[0]); CHECK(sysconf(_SC_NPROCESSORS_ONLN) >= 1 && sysconf(_SC_PHYS_PAGES) > 1000);
    int many[240], n = 0, p[2]; fd_set r; struct timeval now = {0, 0}; CHECK(!pipe(p)); while (n < 240 && (many[n] = dup(p[0])) >= 0) n++; CHECK(n > 200 && many[n - 1] > 200); /* a lot of descriptors at once */
    FD_ZERO(&r); FD_SET(many[n - 1], &r); CHECK(select(many[n - 1] + 1, &r, NULL, NULL, &now) == 0 && !FD_ISSET(many[n - 1], &r)); FD_SET(many[n - 1], &r); CHECK(write(p[1], "x", 1) == 1 && select(many[n - 1] + 1, &r, NULL, NULL, &now) == 1 && FD_ISSET(many[n - 1], &r)); while (n) close(many[--n]); close(p[0]); close(p[1]);
    for (size_t al = 8; al <= 65536; al *= 2) { void *p = NULL; if (posix_memalign(&p, al, 100) || (size_t)p % al) { CHECK(false); break; } memset(p, 1, 100); p = realloc(p, 5000); if (((char *)p)[99] != 1) CHECK(false); free(p); } CHECK(posix_memalign((void **)&av[0], 24, 1) == EINVAL);
}

int main(int argc, char **argv) {
    strcpy(self, argv[0]);
    const char *a = argc > 1 ? argv[1] : "/tmp";
    unsigned char *p = *a == '/' ? NULL : mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (!strcmp(a, "write-code")) { p[0] = 0xC3; mprotect(p, PAGE, PROT_READ | PROT_EXEC); ((void (*)(void))p)(); p[0] = 1; return 0; }
    if (!strcmp(a, "run-data")) { p[0] = 0xC3; ((void (*)(void))p)(); return 0; }
    if (!strcmp(a, "touch-none")) { p[0] = 1; mprotect(p, PAGE, PROT_NONE); return p[0]; }
    if (!strcmp(a, "write-read")) { p[0] = 1; mprotect(p, PAGE, PROT_READ); p[0] = 2; return 0; }
    if (!strcmp(a, "behind")) { int fd = open(argv[2], O_RDONLY); p = mmap(NULL, 40 * PAGE, PROT_READ, MAP_SHARED, fd, 0); return p == MAP_FAILED ? 1 : p[30 * PAGE] + 2; }
    if (!strcmp(a, "count")) { volatile int *n = mmap(NULL, 3 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, 7, 0); if (n == MAP_FAILED) return 1; n[0]++; n[2 * PAGE / 4] = 7; return 0; }
    if (!strcmp(a, "named")) { int fd = shm_open("mapping-test", O_RDWR, 0); volatile int *n = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); if (n == MAP_FAILED) return 1; n[0]++; return 0; }
    if (!strcmp(a, "seven")) return fcntl(40, F_GETFL) != -1 || fcntl(6, F_GETFL) != -1 || write(7, "ok", 2) != 2;
    if (!strcmp(a, "connect")) { int s = socket(AF_UNIX, SOCK_STREAM, 0), m = memfd_create("his", 0); struct sockaddr_un u = {AF_UNIX, "/tmp/mapping.socket"}; char c; ftruncate(m, PAGE); int *v = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, m, 0); v[0] = 1234; if (connect(s, (struct sockaddr *)&u, sizeof u) || give(s, "from him", &m, 1) != 9) return 1; return read(s, &c, 1) != 1 || c != 'k' || v[1] != 99; }
    if (!strcmp(a, "code")) { p[0] = 0xC3; return mprotect(p, PAGE, PROT_READ | PROT_EXEC) ? printf("no code: %s\n", strerror(errno)) : printf("code is allowed\n"), 0; }
    if (!strcmp(a, "leave")) { /* a change that nobody writes back: the system has to do it by itself. leave FILE [wait] */
        int fd = open(argv[2], O_RDWR | O_CREAT, 0644); ftruncate(fd, 3 * PAGE); p = mmap(NULL, 3 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); if (p == MAP_FAILED) return 1; for (size_t i = 0; i < 3 * PAGE; i++) p[i] = pattern(i);
        printf("written\n"); fflush(stdout); if (argc > 3) sleep(1000); return 0;
    }
    if (*a != '/') return 1;
    snprintf(path, sizeof path, "%s/mapping.data", a);
    static const struct { const char *name; void (*f)(void); } t[] = {{"file", t_file}, {"protect", t_protect}, {"threads", t_threads}, {"shared", t_shared}, {"local", t_local}, {"names", t_names}, {"spawn", t_spawn}};
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) { if (argc > 2 && strcmp(argv[2], t[i].name)) continue; int before = failed; t[i].f(); if (failed != before) printf("mapping: %s FAILED\n", t[i].name); fflush(stdout); }
    printf("mapping: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
