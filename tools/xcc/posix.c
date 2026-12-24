/* What a program from elsewhere uses: standard C and POSIX, without anything of Xevyron OS. Prints one line for each thing that is wrong. */
#include <arpa/inet.h>
#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <inttypes.h>
#include <libgen.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
typedef unsigned char u8; /* names that programs like to use for themselves */
typedef unsigned u32;
static int checks, failed;
static void check(bool ok, const char *what, int line) { checks++; if (!ok) { failed++; printf("posix.c:%d: %s (errno %d)\n", line, what, errno); } }
#define CHECK(x) check(x, #x, __LINE__)
static char b[4096];
#define IS(s) check(!strcmp(b, s), b, __LINE__)
static const char *form(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap); return b; }
static int by_int(const void *a, const void *c) { int x = *(const int *)a, y = *(const int *)c; return (x > y) - (x < y); }

static void t_print(void) {
    form("%5d|%-5d|%05d|%+d|% d|%.3d|%5.3d|%x|%#x|%X|%o|%#o|%u", 42, 42, 42, 42, 42, 7, 7, 255, 255, 255, 8, 8, 4000000000u); IS("   42|42   |00042|+42| 42|007|  007|ff|0xff|FF|10|010|4000000000");
    form("%hhd|%hd|%ld|%lld|%zu|%jd|%td|%" PRIx64, 300, 70000, LONG_MIN, LLONG_MAX, sizeof b, (intmax_t)-1, (ptrdiff_t)5, UINT64_MAX); IS("44|4464|-9223372036854775808|9223372036854775807|4096|-1|5|ffffffffffffffff");
    form("%s|%10s|%-10s|%.2s|%c|%%|%5c|%.0d|%*d|%-*d|", "abc", "abc", "abc", "abc", 'x', 'y', 0, 4, 1, 4, 1); IS("abc|       abc|abc       |ab|x|%|    y||   1|1   |");
    form("%f|%.2f|%10.3f|%-10.1f|%+.1f|%.0f|%#.0f|%010.2f", 3.14159265, 2.675, -1.5, 1.25, 1.0, 2.5, 3.0, -3.5); IS("3.141593|2.67|    -1.500|1.2       |+1.0|2|3.|-000003.50");
    form("%e|%.3e|%E|%g|%g|%g|%g|%G|%#g|%.3g|%.10g", 12345.678, 0.00012345, 1e300, 100000.0, 1e6, 1e-5, 0.0001, 1e-10, 1.0, 1234.5, 0.1); IS("1.234568e+04|1.234e-04|1.000000E+300|100000|1e+06|1e-05|0.0001|1E-10|1.00000|1.23e+03|0.1");
    form("%.17g|%.17g|%.20f|%g|%g|%G|%f", 0.1, 1.0 / 3, 0.1, INFINITY, -INFINITY, INFINITY, DBL_MIN); IS("0.10000000000000001|0.33333333333333331|0.10000000000000000555|inf|-inf|INF|0.000000");
    form("%a|%.1a|%a", 1.0, 1.999, -0.15625); IS("0x1p+0|0x2.0p+0|-0x1.4p-3");
    CHECK(snprintf(b, 4, "%s", "abcdef") == 6); IS("abc");
    int n = 0; form("abc%n", &n); CHECK(n == 3);
    char *s; CHECK(asprintf(&s, "%0500d", 1) == 500 && strlen(s) == 500); free(s);
    CHECK(strtod("0x1.8p3", NULL) == 12 && strtod("-inf", NULL) == -INFINITY && isnan(strtod("nan", NULL)) && strtof("0.1", NULL) == 0.1f && atof("2.5e3") == 2500);
}
static void t_scan(void) {
    int a, c, n; long l; unsigned x; double d; float f; char w[32], k[4]; short h;
    CHECK(sscanf("12 -7 0x1F 077", "%d %d %x %i", &a, &c, &x, &n) == 4 && a == 12 && c == -7 && x == 31 && n == 63);
    CHECK(sscanf("  hello world", "%s %3c%n", w, k, &n) == 2 && !strcmp(w, "hello") && !memcmp(k, "wor", 3) && n == 11);
    CHECK(sscanf("3.5e2,2.25", "%lf,%f", &d, &f) == 2 && d == 350 && f == 2.25f);
    CHECK(sscanf("key = some value\n", "%31[^= ] = %31[^\n]", w, b) == 2 && !strcmp(w, "key") && !strcmp(b, "some value"));
    CHECK(sscanf("123456", "%3d%ld", &a, &l) == 2 && a == 123 && l == 456 && sscanf("99999", "%hd", &h) == 1 && h == (short)99999);
    CHECK(sscanf("x", "%d", &a) == 0 && sscanf("", "%d", &a) == EOF && sscanf("5 x", "%*d %c", w) == 1 && *w == 'x');
}
static void t_files(void) {
    char line[64], *p = NULL; size_t cap = 0; struct stat st; long at;
    FILE *f = fopen("/tmp/posix.txt", "w+");
    CHECK(f != NULL); if (!f) return;
    for (int i = 0; i < 1000; i++) fprintf(f, "line %d\n", i);
    CHECK(ftell(f) == 8890); rewind(f);
    CHECK(fgets(line, sizeof line, f) && !strcmp(line, "line 0\n") && fgetc(f) == 'l' && ungetc('L', f) == 'L' && fgetc(f) == 'L' && ftell(f) == 8);
    CHECK(!fseek(f, -9, SEEK_END) && getline(&p, &cap, f) == 9 && !strcmp(p, "line 999\n") && fgetc(f) == EOF && feof(f)); free(p);
    CHECK(!fseek(f, 5, SEEK_SET) && fputc('X', f) == 'X' && !fflush(f) && !fseek(f, 0, SEEK_SET) && fgets(line, sizeof line, f) && !strcmp(line, "line X\n"));
    at = ftell(f); int num = -1; CHECK(at == 7 && fscanf(f, "line %d", &num) == 1 && num == 1);
    CHECK(!fseek(f, 0, SEEK_SET) && fread(b, 1, sizeof b, f) == 4096 && ftell(f) == 4096); CHECK(!fclose(f));
    CHECK((f = fopen("/tmp/posix.txt", "a")) && fputs("end", f) >= 0 && !fclose(f) && !stat("/tmp/posix.txt", &st) && st.st_size == 8893 && S_ISREG(st.st_mode) && (st.st_mode & 0777) == 0644);
    CHECK(!truncate("/tmp/posix.txt", 4) && !stat("/tmp/posix.txt", &st) && st.st_size == 4 && !rename("/tmp/posix.txt", "/tmp/posix2.txt") && access("/tmp/posix.txt", F_OK) == -1 && errno == ENOENT && !access("/tmp/posix2.txt", R_OK | W_OK) && access("/tmp/posix2.txt", X_OK));
    int fd = open("/tmp/posix2.txt", O_RDWR), fd2 = dup(fd);
    CHECK(fd > 2 && fd2 > fd && lseek(fd, 1, SEEK_SET) == 1 && read(fd2, b, 2) == 2 && !memcmp(b, "in", 2) && pread(fd, b, 4, 0) == 4 && lseek(fd, 0, SEEK_CUR) == 3 && !ftruncate(fd, 100) && !fstat(fd, &st) && st.st_size == 100);
    close(fd); close(fd2); CHECK(!remove("/tmp/posix2.txt") && open("/tmp/posix2.txt", O_RDONLY) == -1 && errno == ENOENT);
    CHECK((fd = open("/tmp/secret", O_WRONLY | O_CREAT, 0600)) >= 0 && !close(fd) && !stat("/tmp/secret", &st) && (st.st_mode & 0777) == 0600 && !unlink("/tmp/secret"));
    CHECK(!mkdir("/tmp/pdir", 0700) && !stat("/tmp/pdir", &st) && S_ISDIR(st.st_mode) && (st.st_mode & 0777) == 0700); for (int i = 0; i < 3; i++) { form("/tmp/pdir/%c", 'c' - i); fclose(fopen(b, "w")); }
    struct dirent **l; int n = scandir("/tmp/pdir", &l, NULL, alphasort), names = 0; for (int i = 0; i < n; i++) if (l[i]->d_name[0] != '.') names = names * 10 + l[i]->d_name[0] - 'a' + 1; CHECK(names == 123);
    DIR *d = opendir("/tmp/pdir"); struct dirent *e; n = 0; while ((e = readdir(d))) if (e->d_type == DT_REG) n++; rewinddir(d); CHECK(n == 3 && readdir(d)); closedir(d); remove("/tmp/pdir/a"); remove("/tmp/pdir/b"); remove("/tmp/pdir/c"); CHECK(!remove("/tmp/pdir"));
    CHECK((f = tmpfile()) && fputs("abc", f) >= 0 && (rewind(f), fgetc(f) == 'a') && !fclose(f)); strcpy(b, "/tmp/xXXXXXX"); fd = mkstemp(b); CHECK(fd >= 0 && !close(fd) && !unlink(b));
    CHECK(realpath("/tmp/../bin/./sh", b) && !strcmp(b, "/bin/sh")); strcpy(b, "/a/b/c.txt"); CHECK(!strcmp(basename(b), "c.txt") && !strcmp(dirname(b), "/a/b"));
    errno = 0; CHECK(!fopen("/nowhere/x", "r") && errno == ENOENT && !strcmp(strerror(ENOENT), "no such file or directory"));
}
static void t_text(void) {
    char s[64], *at; int v[] = {5, 3, 9, 1, 7, 2, 8}, key = 7;
    strcpy(s, "a,b;;c"); CHECK(!strcmp(strtok(s, ",;"), "a") && !strcmp(strtok(NULL, ",;"), "b") && !strcmp(strtok(NULL, ",;"), "c") && !strtok(NULL, ",;"));
    strcpy(s, "x"); strcat(s, "yz"); strncat(s, "12345", 2); CHECK(!strcmp(s, "xyz12") && strspn(s, "xyz") == 3 && strcasestr("Hello", "ELL") && memmem("abcdef", 6, "de", 2) && !strcmp(stpcpy(s, "ab"), ""));
    qsort(v, 7, sizeof *v, by_int); CHECK(v[0] == 1 && v[3] == 5 && v[6] == 9 && bsearch(&key, v, 7, sizeof *v, by_int) == &v[4]); key = 4; CHECK(!bsearch(&key, v, 7, sizeof *v, by_int));
    errno = 0; CHECK(strtol("99999999999999999999", &at, 10) == LONG_MAX && errno == ERANGE && !*at && strtoul("0777", NULL, 0) == 511 && strtoll("-0x10", NULL, 16) == -16 && strtol("12abc", &at, 10) == 12 && *at == 'a' && strtoull("18446744073709551615", NULL, 10) == ULLONG_MAX);
    CHECK(isxdigit('F') && !isxdigit('g') && ispunct('!') && isupper('A') && iscntrl('\n') && toupper('a') == 'A' && div(-7, 2).rem == -1 && labs(-5l) == 5);
    wchar_t w[8]; CHECK(mbstowcs(w, "aä€", 8) == 3 && w[1] == 0xE4 && w[2] == 0x20AC && wcstombs(b, w, sizeof b) == 6 && !strcmp(b, "aä€")); CHECK(setlocale(LC_ALL, "") && *localeconv()->decimal_point == '.');
    srand(5); int r = rand(); srand(5); CHECK(r == rand() && r >= 0 && r != rand());
}
static void t_time(void) {
    time_t t = 951782400 + 3661; struct tm m, *g = gmtime(&t); struct timespec a, c; struct timeval u, u2;
    CHECK(g->tm_year == 100 && g->tm_mon == 1 && g->tm_mday == 29 && g->tm_wday == 2 && g->tm_yday == 59 && g->tm_hour == 1 && g->tm_min == 1 && g->tm_sec == 1);
    strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S %a %B %j %I%p %V %U %y %%", g); IS("2000-02-29 01:01:01 Tue February 060 01AM 09 09 00 %");
    m = (struct tm){.tm_year = 124, .tm_mon = 13, .tm_mday = 31, .tm_isdst = -1}; t = timegm(&m); CHECK(m.tm_year == 125 && m.tm_mon == 2 && m.tm_mday == 3 && t == 1740960000);
    for (time_t x = 1700000000; x < 1735000000; x += 1234567) { struct tm k = *localtime(&x); CHECK(mktime(&k) == x); }
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &a) && !usleep(20000) && !clock_gettime(CLOCK_MONOTONIC, &c)); long ms = (c.tv_sec - a.tv_sec) * 1000 + (c.tv_nsec - a.tv_nsec) / 1000000; CHECK(ms >= 19 && ms < 500);
    gettimeofday(&u, NULL); usleep(5000); gettimeofday(&u2, NULL); long us = (u2.tv_sec - u.tv_sec) * 1000000 + u2.tv_usec - u.tv_usec; CHECK(us >= 4000 && us < 1500000 && labs(u.tv_sec - time(NULL)) <= 1 && clock() >= 0);
}
static jmp_buf env;
static void deep(int n) { if (n) deep(n - 1); else longjmp(env, 7); }
static volatile sig_atomic_t got;
static void on_signal(int s) { got = s; }
static void t_control(void) {
    volatile int before = 5; int r = setjmp(env); if (!r) { before = 6; deep(20); } CHECK(r == 7 && before == 6);
    CHECK(signal(SIGUSR1, on_signal) == SIG_DFL && !raise(SIGUSR1) && got == SIGUSR1 && signal(SIGPIPE, SIG_IGN) == SIG_DFL && !raise(SIGPIPE));
    int fd[2], st, pid; char *av[] = {(char *)"sh", (char *)"-c", (char *)"cat; exit 3", NULL}; posix_spawn_file_actions_t fa; int back[2];
    CHECK(!pipe(fd) && !pipe(back)); posix_spawn_file_actions_init(&fa); posix_spawn_file_actions_adddup2(&fa, fd[0], 0); posix_spawn_file_actions_adddup2(&fa, back[1], 1);
    CHECK(!posix_spawnp(&pid, "sh", &fa, NULL, av, environ)); close(fd[0]); close(back[1]); CHECK(write(fd[1], "this\n", 5) == 5 && !close(fd[1])); ssize_t n = read(back[0], b, 100); b[n > 0 ? n : 0] = 0; IS("this\n"); CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 3); close(back[0]);
    CHECK(WEXITSTATUS(system("exit 4")) == 4 && fork() == -1 && errno == ENOSYS && getpid() > 0 && getppid() > 0 && getuid() == geteuid());
    FILE *p = popen("echo one; echo two", "r"); CHECK(p && fgets(b, 100, p) && !strcmp(b, "one\n") && fgets(b, 100, p) && !strcmp(b, "two\n") && !fgets(b, 100, p) && pclose(p) == 0);
    CHECK((p = popen("cat > /tmp/popen.txt", "w")) && fputs("through a pipe", p) >= 0 && !pclose(p) && (p = fopen("/tmp/popen.txt", "r")) && fgets(b, 100, p)); IS("through a pipe"); fclose(p); remove("/tmp/popen.txt");
    CHECK(!pipe(fd) && !fcntl(fd[0], F_SETFL, fcntl(fd[0], F_GETFL) | O_NONBLOCK) && read(fd[0], b, 1) == -1 && errno == EAGAIN); struct pollfd q = {fd[0], POLLIN, 0}; CHECK(!poll(&q, 1, 10) && write(fd[1], "x", 1) == 1 && poll(&q, 1, 1000) == 1 && q.revents == POLLIN);
    fd_set s; FD_ZERO(&s); FD_SET(fd[0], &s); struct timeval w = {1, 0}; CHECK(select(fd[0] + 1, &s, NULL, NULL, &w) == 1 && FD_ISSET(fd[0], &s)); close(fd[0]); CHECK(write(fd[1], "x", 1) == -1 && errno == EPIPE); close(fd[1]);
    char *o[] = {(char *)"prog", (char *)"-ab", (char *)"-c5", (char *)"-d", (char *)"six", (char *)"rest", NULL}; int c, sum = 0; while ((c = getopt(6, o, "abc:d:")) != -1) sum += c == 'c' ? atoi(optarg) : c == 'd' ? !strcmp(optarg, "six") * 1000 : c; CHECK(sum == 'a' + 'b' + 5 + 1000 && optind == 5);
    struct termios tio; if (!tcgetattr(0, &tio)) { struct termios raw = tio; cfmakeraw(&raw); CHECK(!tcsetattr(0, TCSANOW, &raw) && !tcgetattr(0, &raw) && !(raw.c_lflag & ICANON) && !tcsetattr(0, TCSANOW, &tio)); } else CHECK(errno == ENOTTY);
}
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cond = PTHREAD_COND_INITIALIZER; static int total, turn_; static pthread_key_t key; static int ended;
static void key_end(void *v) { ended += *(int *)v; }
static void *work(void *arg) { static int one = 1; pthread_setspecific(key, &one); errno = (int)(long)arg; for (int i = 0; i < 2000; i++) { pthread_mutex_lock(&lock); total++; pthread_mutex_unlock(&lock); if (i % 100 == 0) sched_yield(); } return (void *)(long)(errno * 2); }
static void *other(void *arg) { for (int i = 0; i < 50; i++) { pthread_mutex_lock(&lock); while (turn_ != 1) pthread_cond_wait(&cond, &lock); turn_ = 0; pthread_cond_signal(&cond); pthread_mutex_unlock(&lock); } pthread_exit(arg); }
static int onces; static void once(void) { onces++; }
static void t_threads(void) {
    pthread_t t[8]; void *r; long sum = 0; errno = 99; pthread_once_t o = PTHREAD_ONCE_INIT; pthread_mutexattr_t a; pthread_mutex_t rec;
    CHECK(!pthread_key_create(&key, key_end)); for (long i = 0; i < 8; i++) CHECK(!pthread_create(&t[i], NULL, work, (void *)(i + 1))); for (int i = 0; i < 8; i++) { CHECK(!pthread_join(t[i], &r)); sum += (long)r; } CHECK(total == 16000 && sum == 72 && errno == 99 && ended == 8);
    CHECK(!pthread_create(t, NULL, other, (void *)5l)); for (int i = 0; i < 50; i++) { pthread_mutex_lock(&lock); while (turn_ != 0) pthread_cond_wait(&cond, &lock); turn_ = 1; pthread_cond_signal(&cond); pthread_mutex_unlock(&lock); } CHECK(!pthread_join(t[0], &r) && (long)r == 5);
    pthread_once(&o, once); pthread_once(&o, once); CHECK(onces == 1); pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); pthread_mutex_init(&rec, &a); CHECK(!pthread_mutex_lock(&rec) && !pthread_mutex_lock(&rec) && !pthread_mutex_unlock(&rec) && !pthread_mutex_unlock(&rec) && !rec.v);
    struct timespec w = {time(NULL) + 1, 0}; pthread_mutex_lock(&lock); CHECK(pthread_cond_timedwait(&cond, &lock, &w) == ETIMEDOUT); pthread_mutex_unlock(&lock);
}
static void *answer(void *arg) { struct sockaddr_in from; socklen_t n = sizeof from; int c = accept(*(int *)arg, (struct sockaddr *)&from, &n); char x[64]; ssize_t k; if (c < 0) return NULL; while ((k = recv(c, x, sizeof x, 0)) > 0) { for (ssize_t i = 0; i < k; i++) x[i] = (char)toupper(x[i]); send(c, x, (size_t)k, 0); } close(c); return (void *)(long)(from.sin_addr.s_addr == htonl(INADDR_LOOPBACK)); }
static void t_net(void) {
    int s = socket(AF_INET, SOCK_STREAM, 0), c, one = 1; struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(4567), .sin_addr = {htonl(INADDR_ANY)}}; pthread_t t; struct addrinfo want = {.ai_socktype = SOCK_STREAM}, *r; void *ok;
    CHECK(s >= 0 && !setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) && !bind(s, (struct sockaddr *)&a, sizeof a) && !listen(s, 4)); CHECK(!pthread_create(&t, NULL, answer, &s));
    CHECK(!getaddrinfo("127.0.0.1", "4567", &want, &r) && (c = socket(r->ai_family, r->ai_socktype, r->ai_protocol)) >= 0 && !connect(c, r->ai_addr, r->ai_addrlen)); freeaddrinfo(r);
    CHECK(send(c, "hello", 5, 0) == 5); size_t n = 0; while (n < 5) { ssize_t k = recv(c, b + n, 5 - n, 0); if (k <= 0) break; n += (size_t)k; } b[n] = 0; IS("HELLO"); struct timeval w = {0, 50000}; CHECK(!setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &w, sizeof w) && recv(c, b, 1, 0) == -1 && errno == EAGAIN); shutdown(c, SHUT_WR); CHECK(!pthread_join(t, &ok) && ok); close(c); close(s);
    struct in_addr i; CHECK(inet_pton(AF_INET, "10.0.2.15", &i) == 1 && i.s_addr == htonl(0x0A00020F) && !strcmp(inet_ntoa(i), "10.0.2.15") && inet_addr("x") == INADDR_NONE);
    static const char *const six[][2] = {{"1:2:3:4:5:6:7:8", "1:2:3:4:5:6:7:8"}, {"::", "::"}, {"::1", "::1"}, {"1::", "1::"}, {"FE80:0:0:0:0:0:0:00ab", "fe80::ab"}, {"1:0:0:2:0:0:0:3", "1:0:0:2::3"}, {"1:0:2:3:4:5:6:7", "1:0:2:3:4:5:6:7"}, {"::ffff:1.2.3.4", "::ffff:1.2.3.4"}};
    static const char *const no[] = {"", ":", ":::", "1:2:3:4:5:6:7", "1:2:3:4:5:6:7:8:9", "1::2::3", "12345::", ":1::2", "1:2:3:4:5:6:7:", "::g", "::1.2.3", "1.2.3.4", "::1.2.3.4:5"}, *const no4[] = {"", "1.2.3", "1.2.3.4.5", "01.2.3.4", "1.2.3.256", "1.2.3.4 ", "1..2.3", "1.2.3.-4"};
    unsigned char a6[16]; char t6[INET6_ADDRSTRLEN];
    for (int k = 0; k < 8; k++) CHECK(inet_pton(AF_INET6, six[k][0], a6) == 1 && inet_ntop(AF_INET6, a6, t6, sizeof t6) && !strcmp(t6, six[k][1]));
    for (int k = 0; k < 13; k++) CHECK(inet_pton(AF_INET6, no[k], a6) == 0);
    for (int k = 0; k < 8; k++) CHECK(inet_pton(AF_INET, no4[k], &i) == 0);
    CHECK(!inet_ntop(AF_INET6, a6, t6, 1) && errno == ENOSPC && !inet_ntop(77, a6, t6, sizeof t6) && errno == EAFNOSUPPORT);
}
static void at_end(void) { printf("%d checks, %d failed\n", checks, failed); }
static void t_float(void) { /* the header has to declare them, and the library to have them */
#define ONE(n) CHECK(n##f(0.7f) == (float)n((double)0.7f));
#define TWO(n) CHECK(n##f(2.7f, 0.6f) == (float)n((double)2.7f, (double)0.6f));
    ONE(sqrt) ONE(cbrt) ONE(fabs) ONE(floor) ONE(ceil) ONE(trunc) ONE(round) ONE(rint) ONE(nearbyint) ONE(sin) ONE(cos) ONE(tan) ONE(asin) ONE(atan) ONE(sinh) ONE(cosh) ONE(tanh) ONE(asinh) ONE(atanh) ONE(exp) ONE(exp2) ONE(expm1) ONE(log) ONE(log2) ONE(log10) ONE(log1p) ONE(logb) ONE(tgamma) ONE(lgamma) ONE(erf) ONE(erfc)
    TWO(pow) TWO(fmod) TWO(remainder) TWO(atan2) TWO(hypot) TWO(copysign) TWO(fmin) TWO(fmax) TWO(fdim)
    CHECK(acosf(0.3f) == (float)acos((double)0.3f) && acoshf(3) == (float)acosh(3)); CHECK(sinf(0) == 0 && sqrtf(9) == 3 && fmaxf(1, 2) == 2 && exp2f(3) == 8 && log2f(8) == 3);
}
static void *many(void *f) { for (int i = 0; i < 300; i++) { flockfile(f); for (int k = 0; k < 9; k++) putc_unlocked('a' + k, f); fputs("\n", f); funlockfile(f); } return NULL; }
static void t_lock(void) { /* what is written while a file is locked stays together */
    FILE *f = tmpfile(); pthread_t t[3]; char line[32]; int good = 0;
    CHECK(f != NULL); if (!f) return;
    for (int i = 0; i < 3; i++) CHECK(!pthread_create(&t[i], NULL, many, f));
    for (int i = 0; i < 3; i++) pthread_join(t[i], NULL);
    rewind(f); while (fgets(line, sizeof line, f)) good += !strcmp(line, "abcdefghi\n"); CHECK(good == 900);
    rewind(f); CHECK(getc_unlocked(f) == 'a' && !ftrylockfile(f)); funlockfile(f); fclose(f);
}
int main(int argc, char **argv) {
    if (argc > 1) { char *av[] = {(char *)"echo", (char *)"exec works", NULL}; execvp("echo", av); return 1; }
    atexit(at_end); t_print(); t_scan(); t_files(); t_text(); t_time(); t_control(); t_threads(); t_net(); t_float(); t_lock();
    form("%s x", argv[0]); CHECK(!system(b)); assert(checks > 100);
    exit(failed ? EXIT_FAILURE : EXIT_SUCCESS);
}
