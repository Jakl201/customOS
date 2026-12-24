/* What came into the C library with version 0.11: wide characters, files in memory, locks of files, exact waiting, names at a folder, times of files, <fenv.h>. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fenv.h>
#include <float.h>
#include <inttypes.h>
#include <langinfo.h>
#include <locale.h>
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <uchar.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>
static int checks, failed;
static void check(bool ok, const char *what, int line) { checks++; if (!ok) { failed++; printf("wide.c:%d: %s (errno %d)\n", line, what, errno); } }
#define CHECK(x) check(x, #x, __LINE__)

static int by_wide(const void *a, const void *b) { return wcscoll(*(wchar_t *const *)a, *(wchar_t *const *)b); }
static int count_args(wchar_t *b, size_t n, const wchar_t *f, ...) { va_list ap; va_start(ap, f); int r = vswprintf(b, n, f, ap); va_end(ap); return r; }
static void characters(void) {
    wchar_t w[64], c;
    char b[128];
    mbstate_t st = {0};
    CHECK(MB_CUR_MAX == 4 && mbstowcs(w, "a\xC3\xA4\xE2\x82\xAC\xF0\x9F\x98\x80", 64) == 4 && w[1] == 0xE4 && w[2] == 0x20AC && w[3] == 0x1F600 && !w[4]);
    CHECK(wcstombs(b, w, sizeof b) == 10 && !strcmp(b, "a\xC3\xA4\xE2\x82\xAC\xF0\x9F\x98\x80"));
    CHECK(wcstombs(NULL, w, 0) == 10 && mbstowcs(NULL, b, 0) == 4);
    CHECK(mbrtowc(&c, "\xE2", 1, &st) == (size_t)-2 && !mbsinit(&st) && mbrtowc(&c, "\x82", 1, &st) == (size_t)-2 && mbrtowc(&c, "\xAC", 1, &st) == 1 && c == 0x20AC && mbsinit(&st)); /* in pieces */
    static const char *const wrong[] = {"\x80", "\xC0\x80", "\xE0\x80\x80", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xFF", "\xC3("};
    for (int i = 0; i < 7; i++) { memset(&st, 0, sizeof st); errno = 0; check(mbrtowc(&c, wrong[i], 4, &st) == (size_t)-1 && errno == EILSEQ, wrong[i], __LINE__); }
    memset(&st, 0, sizeof st);
    errno = 0;
    CHECK(wcrtomb(b, 0xD800, &st) == (size_t)-1 && errno == EILSEQ && wcrtomb(b, 0x10FFFF, &st) == 4);
    const char *from = "x\xC3\xA4y";
    CHECK(mbsrtowcs(w, &from, 2, &st) == 2 && !strcmp(from, "y"));
    const wchar_t *wf = L"\u20ac\u20ac";
    CHECK(wcsrtombs(b, &wf, 4, &st) == 3 && *wf == 0x20AC && !wf[1]); /* no half characters */
    char16_t h[2]; char32_t u;
    memset(&st, 0, sizeof st);
    CHECK(mbrtoc16(h, "\xF0\x9F\x98\x80", 4, &st) == 4 && mbrtoc16(h + 1, "", 1, &st) == (size_t)-3 && h[0] == 0xD83D && h[1] == 0xDE00);
    memset(&st, 0, sizeof st);
    CHECK(c16rtomb(b, 0xD83D, &st) == 0 && c16rtomb(b, 0xDE00, &st) == 4 && !memcmp(b, "\xF0\x9F\x98\x80", 4) && mbrtoc32(&u, b, 4, &st) == 4 && u == 0x1F600);
    CHECK(btowc('A') == 'A' && btowc(0xE4) == WEOF && wctob(0xE4) == EOF && wctob('z') == 'z');
    CHECK(iswalpha(0xE4) && iswalpha(0x4E16) && !iswalpha('1') && iswupper(0xC4) && iswlower(0x3B1) && iswspace(0x2003) && !iswspace(0xA0) && iswpunct(0x20AC) && iswdigit('7') && !iswdigit('.') && !iswcntrl(WEOF) && !iswalpha(WEOF) && towupper(WEOF) == WEOF && !iswdigit(0x661) && iswxdigit('f') && iswcntrl(7) && iswprint(0x4E16) && !iswprint(0x81) && iswblank('\t'));
    CHECK(towupper(0xE4) == 0xC4 && towlower(0x3A9) == 0x3C9 && towupper(0xDF) == 0xDF && towlower('1') == '1' && towupper(0x450) == 0x400);
    CHECK(iswctype('a', wctype("alpha")) && !iswctype('a', wctype("digit")) && !wctype("nothing") && towctrans('a', wctrans("toupper")) == 'A');
    CHECK(wcwidth('a') == 1 && wcwidth(0x4E16) == 2 && wcwidth(0x301) == 0 && wcwidth(7) == -1 && wcswidth(L"a\u4e16", 5) == 3);
}
static wchar_t global[] = L"\u4e16" "x" L"\x263a"; /* one text of three pieces */
static const wchar_t *const names[] = {L"one", L"two\n"};
static struct { int n; wchar_t name[4]; char16_t half[8]; } record = {1, L"abcd", u"a\U0001F600"};
static void literals(void) {
    char32_t u[] = {U"\U0001F600"}; const char *e = u8"\u00e4";
    CHECK(sizeof global == 16 && global[0] == 0x4E16 && global[1] == 'x' && global[2] == 0x263A && !global[3]);
    CHECK(names[1][3] == '\n' && sizeof L"abc" == 16 && sizeof u"abc" == 8 && sizeof u8"abc" == 4 && L"abc"[1] == 'b');
    CHECK(record.name[3] == 'd' && record.half[0] == 'a' && record.half[1] == 0xD83D && record.half[2] == 0xDE00 && !record.half[3]);
    CHECK(u[0] == 0x1F600 && sizeof u == 8 && !strcmp(e, "\xC3\xA4") && L'\u20ac' == 0x20AC && u'x' == 'x' && U'\U0001F600' == 0x1F600);
}
static void strings(void) {
    wchar_t w[64], *rest, *token;
    CHECK(wcslen(L"four") == 4 && !wcscmp(wcscpy(w, L"abc"), L"abc") && !wcscmp(wcscat(w, L"def"), L"abcdef") && wcsncmp(w, L"abcx", 3) == 0 && wcscmp(L"a", L"\u4e16") < 0);
    CHECK(wcschr(w, 'c') == w + 2 && wcsrchr(L"aba", 'a')[1] == 0 && wcsstr(w, L"cde") == w + 2 && wcsspn(w, L"cba") == 3 && wcscspn(w, L"d") == 3 && wcspbrk(w, L"xf") == w + 5);
    wcscpy(w, L"one,two");
    token = wcstok(w, L",", &rest);
    CHECK(!wcscmp(token, L"one") && !wcscmp(wcstok(NULL, L",", &rest), L"two") && !wcstok(NULL, L",", &rest));
    CHECK(wmemcmp(wmemset(w, 'x', 5), L"xxxxx", 5) == 0 && wmemchr(L"abc", 'c', 3) && !wcscasecmp(L"\u00c4B", L"\u00e4b") && wcsnlen(L"abc", 2) == 2);
    CHECK(wcstol(L" -0x1fz", &rest, 0) == -31 && *rest == 'z' && wcstoul(L"77", NULL, 8) == 63 && wcstoll(L"9000000000", NULL, 10) == 9000000000 && wcstod(L"2.5e3x", &rest) == 2500 && *rest == 'x' && wcstof(L"0.5", NULL) == 0.5f && wcstold(L"1", NULL) == 1 && wcstoimax(L"-5", NULL, 10) == -5 && wcstoumax(L"5", NULL, 10) == 5);
    CHECK(swprintf(w, 64, L"%d %ls %s %c %lc %5.2f|%-4d|", 7, L"\u4e16", "\xC3\xA4", 'c', (wint_t)0x20AC, 3.14159, 5) == 21 && !wcscmp(w, L"7 \u4e16 \u00e4 c \u20ac  3.14|5   |"));
    CHECK(swprintf(w, 4, L"%d", 12345) < 0 && count_args(w, 64, L"%0*lx", 6, 255l) == 6 && !wcscmp(w, L"0000ff"));
    int n = 0; float f = 0; wchar_t word[16]; char narrow[16];
    CHECK(swscanf(L"12 \u00e4\u00f6 0.5 end", L"%d %ls %f %s", &n, word, &f, narrow) == 4 && n == 12 && word[1] == 0xF6 && f == 0.5f && !strcmp(narrow, "end"));
    CHECK(sscanf("\xC3\xA4x rest", "%ls %3c", word, narrow) == 2 && word[0] == 0xE4 && word[1] == 'x' && !memcmp(narrow, "res", 3));
    CHECK(sscanf("abc123", "%l[a-z]%n", word, &n) == 1 && !wcscmp(word, L"abc") && n == 3);
    char b[64];
    CHECK(snprintf(b, sizeof b, "%ls|%6ls|%-3lc|%.4ls", L"\u20ac", L"ab", (wint_t)'x', L"\u20ac\u20ac") == 18 && !strcmp(b, "\xE2\x82\xAC|    ab|x  |\xE2\x82\xAC"));
    time_t t = 1000000000; struct tm tm;
    CHECK(wcsftime(w, 64, L"%Y \u00e4 %H", gmtime_r(&t, &tm)) == 9 && !wcscmp(w, L"2001 \u00e4 01"));
    const wchar_t *list[] = {L"b", L"\u00e4", L"a"};
    qsort(list, 3, sizeof *list, by_wide);
    CHECK(!wcscmp(list[0], L"a") && wcsxfrm(w, L"abc", 64) == 3);
    wchar_t *d = wcsdup(L"copy"); CHECK(d && !wcscmp(d, L"copy")); free(d);
}
static void streams(void) {
    char *b = NULL; size_t n = 0; char fixed[16] = "old";
    FILE *f = tmpfile();
    CHECK(fwide(f, 0) == 0 && fputwc(0x20AC, f) == 0x20AC && fputws(L"\u00e4 line\n", f) >= 0 && fwprintf(f, L"%d %ls\n", 42, L"\u4e16") > 0 && fwide(f, 0) > 0);
    rewind(f);
    wchar_t w[32]; int v = 0;
    CHECK(fgetwc(f) == 0x20AC && ungetwc(0x1F600, f) == 0x1F600 && fgetwc(f) == 0x1F600 && fgetws(w, 32, f) && !wcscmp(w, L"\u00e4 line\n") && fwscanf(f, L"%d %ls", &v, w) == 2 && v == 42 && w[0] == 0x4E16 && fgetwc(f) == '\n' && fgetwc(f) == WEOF && feof(f));
    fclose(f);
    f = tmpfile(); fputs("a\xFF", f); rewind(f); errno = 0;
    CHECK(fgetwc(f) == 'a' && fgetwc(f) == WEOF && errno == EILSEQ && ferror(f));
    fclose(f);
    f = open_memstream(&b, &n);
    for (int i = 0; i < 3000; i++) fprintf(f, "%d,", i);
    fflush(f); CHECK(n == 13890 && !strncmp(b, "0,1,2,", 6));
    fseek(f, 0, SEEK_SET); fputc('X', f); fclose(f); CHECK(b[0] == 'X' && b[1] == ',');
    free(b);
    f = fmemopen(fixed, sizeof fixed, "w+"); CHECK(f && fputs("twelve chars", f) >= 0 && ftell(f) == 12); rewind(f); CHECK(fgetc(f) == 't' && fseek(f, 0, SEEK_END) == 0 && ftell(f) == 12); fclose(f); CHECK(!strcmp(fixed, "twelve chars"));
    f = fmemopen(fixed, 4, "w"); CHECK(fputs("too much", f) >= 0 && fflush(f) == EOF && errno == ENOSPC); fclose(f);
    f = fmemopen((void *)"12 34", 5, "r"); int x = 0, y = 0; CHECK(fscanf(f, "%d %d", &x, &y) == 2 && x == 12 && y == 34 && fgetc(f) == EOF); fclose(f);
}
static struct { pthread_mutex_t m; pthread_cond_t c; int waiting, awake, turn; } s = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, 0};
static FILE *shared;
static void *writer(void *arg) { for (int i = 0; i < 400; i++) fprintf(shared, "thread %d writes line %d\n", (int)(long)arg, i); return NULL; }
static void *sleeper(void *arg) { pthread_mutex_lock(&s.m); s.waiting++; pthread_cond_wait(&s.c, &s.m); s.awake++; pthread_mutex_unlock(&s.m); return NULL; }
static void *late(void *arg) { struct timespec t; long wrong = 0; for (int i = 0; i < 60; i++) { clock_gettime(CLOCK_MONOTONIC, &t); t.tv_nsec += 1000000; if (t.tv_nsec > 999999999) { t.tv_sec++; t.tv_nsec -= 1000000000; } pthread_mutex_lock(&s.m); int r = pthread_cond_clockwait(&s.c, &s.m, CLOCK_MONOTONIC, &t); wrong += r != 0 && r != ETIMEDOUT; pthread_mutex_unlock(&s.m); } return (void *)wrong; }
static long keyed; static void key_end(void *v) { pthread_mutex_lock(&s.m); keyed += (long)v; pthread_mutex_unlock(&s.m); }
static pthread_key_t key; static void *with_key(void *v) { pthread_setspecific(key, v); return NULL; }
static void threads(void) {
    pthread_t t[8]; char line[80]; int good = 0, lines = 0, k, i; void *r;
    shared = tmpfile();
    for (long n = 0; n < 8; n++) pthread_create(&t[n], NULL, writer, (void *)n);
    for (int n = 0; n < 8; n++) pthread_join(t[n], NULL);
    rewind(shared);
    for (; fgets(line, sizeof line, shared); lines++) good += sscanf(line, "thread %d writes line %d", &k, &i) == 2 && line[strlen(line) - 1] == '\n';
    CHECK(lines == 3200 && good == 3200);
    fclose(shared);
    for (int n = 0; n < 5; n++) pthread_create(&t[n], NULL, sleeper, NULL);
    for (bool all = false; !all; usleep(1000)) { pthread_mutex_lock(&s.m); all = s.waiting == 5; pthread_mutex_unlock(&s.m); }
    for (int n = 1; n <= 3; n++) { pthread_cond_signal(&s.c); usleep(20000); pthread_mutex_lock(&s.m); check(s.awake == n, "one signal wakes one thread", __LINE__); pthread_mutex_unlock(&s.m); }
    pthread_cond_broadcast(&s.c); for (int n = 0; n < 5; n++) pthread_join(t[n], NULL);
    CHECK(s.awake == 5);
    for (int n = 0; n < 4; n++) pthread_create(&t[n], NULL, late, NULL); /* times that are over while signals come */
    for (int n = 0; n < 2000; n++) { pthread_cond_signal(&s.c); if (n % 50 == 0) usleep(500); }
    for (int n = 0; n < 4; n++) { pthread_join(t[n], &r); CHECK(!r); }
    CHECK(!s.c.first && !s.c.last);
    struct timespec now, soon; clock_gettime(CLOCK_REALTIME, &soon); soon.tv_nsec += 20000000; if (soon.tv_nsec > 999999999) { soon.tv_sec++; soon.tv_nsec -= 1000000000; }
    pthread_mutex_lock(&s.m); CHECK(pthread_cond_timedwait(&s.c, &s.m, &soon) == ETIMEDOUT); pthread_mutex_unlock(&s.m); clock_gettime(CLOCK_REALTIME, &now);
    CHECK(now.tv_sec > soon.tv_sec || (now.tv_sec == soon.tv_sec && now.tv_nsec >= soon.tv_nsec));
    for (int n = 0; n < 200; n++) { pthread_key_t q; if (pthread_key_create(&q, NULL) || pthread_key_delete(q)) { CHECK(!"200 keys, one after the other"); break; } }
    pthread_key_create(&key, key_end); for (long n = 1; n < 5; n++) pthread_create(&t[n], NULL, with_key, (void *)n); for (int n = 1; n < 5; n++) pthread_join(t[n], NULL); CHECK(keyed == 10);
}
static void files(void) {
    char dir[] = "/tmp/wideXXXXXX", home[] = "wideXXXXXX";
    struct timespec t[2] = {{5, 0}, {1000000000, 0}};
    struct stat st; struct statvfs v; struct timeval tv, tv2; struct timespec now;
    char *places[2] = {dir, home};
    for (int i = 0; i < 2; i++) {
        CHECK(mkdtemp(places[i]));
        int d = open(places[i], O_RDONLY | O_DIRECTORY), fd = openat(d, "file", O_CREAT | O_RDWR | O_EXCL, 0640);
        CHECK(d >= 0 && fd >= 0 && write(fd, "abc", 3) == 3);
        CHECK(!fstatat(d, "file", &st, 0) && st.st_size == 3 && !futimens(fd, t) && !fchmod(fd, 0600) && !fstat(fd, &st) && st.st_mtime == 1000000000 && !st.st_mtim.tv_nsec);
        CHECK(!utimensat(d, "file", NULL, 0) && !fstatat(d, "file", &st, 0) && labs(st.st_mtime - time(NULL)) < 5);
        CHECK(!mkdirat(d, "sub", 0755) && !renameat(d, "file", d, "sub/moved") && !faccessat(d, "sub/moved", F_OK, 0) && !fchmodat(d, "sub", 0700, 0));
        DIR *dir2 = fdopendir(openat(d, "sub", O_RDONLY | O_DIRECTORY)); struct dirent *e; int seen = 0;
        while (dir2 && (e = readdir(dir2))) seen += !strcmp(e->d_name, "moved");
        CHECK(seen == 1 && dirfd(dir2) >= 0 && !closedir(dir2));
        CHECK(unlinkat(d, "sub", 0) && !unlinkat(d, "sub/moved", 0) && !unlinkat(d, "sub", AT_REMOVEDIR));
        for (int k = 0; k < 40; k++) { char n[16]; snprintf(n, sizeof n, "many%d", k); close(openat(d, n, O_CREAT | O_WRONLY, 0600)); } /* delete them while they are listed */
        dir2 = fdopendir(dup(d)); for (seen = 0; (e = readdir(dir2));) if (e->d_name[0] == 'm') seen += !unlinkat(d, e->d_name, 0);
        closedir(dir2); CHECK(seen == 40);
        errno = 0; CHECK(openat(fd, "x", O_RDONLY) == -1 && errno == ENOTDIR);
        CHECK(!rmdir(places[i])); errno = 0; CHECK(openat(d, "x", O_CREAT | O_RDWR, 0600) == -1 && errno == ENOENT);
        close(fd); close(d);
    }
    errno = 0; CHECK(utimensat(AT_FDCWD, "/etc/passwd", t, 0) == -1 && errno && utimensat(AT_FDCWD, "/tmp/none", t, 0) == -1 && errno == ENOENT);
    CHECK(!statvfs("/", &v) && v.f_blocks > v.f_bavail && v.f_bavail > 0 && v.f_frsize == 4096 && v.f_namemax >= 200);
    gettimeofday(&tv, NULL); clock_gettime(CLOCK_REALTIME, &now); usleep(5000); gettimeofday(&tv2, NULL);
    long us = (tv2.tv_sec - tv.tv_sec) * 1000000 + tv2.tv_usec - tv.tv_usec;
    CHECK(us >= 5000 && us < 500000 && labs(now.tv_sec - time(NULL)) <= 1 && timespec_get(&now, TIME_UTC) == TIME_UTC && !clock_getres(CLOCK_MONOTONIC, &now));
    char r1[32] = {0}, r2[32] = {0}; CHECK(!getentropy(r1, 32) && !getentropy(r2, 32) && memcmp(r1, r2, 32)); int u = open("/dev/urandom", O_RDONLY); CHECK(u >= 0 && read(u, r1, 32) == 32); close(u);
}
static double third(void) { volatile double a = 1, b = 3; return a / b; }
static void numbers(void) {
    volatile double a = 2.7, b = -2.1, c = -0.5; double down, up; int q; fenv_t env;
    CHECK(fegetround() == FE_TONEAREST); fesetround(FE_DOWNWARD); down = third(); CHECK(rint(a) == 2 && lrint(b) == -3); fesetround(FE_UPWARD); up = third(); CHECK(rint(a) == 3 && rint(b) == -2 && signbit(rint(c))); fesetround(FE_TONEAREST);
    CHECK(down < up && nextafter(down, 1) == up && rint(2.5) == 2 && rint(3.5) == 4 && nearbyint(-1.5) == -2);
    feclearexcept(FE_ALL_EXCEPT); a = third(); CHECK(fetestexcept(FE_INEXACT) && !fetestexcept(FE_DIVBYZERO)); feholdexcept(&env); CHECK(!fetestexcept(FE_ALL_EXCEPT)); feraiseexcept(FE_OVERFLOW); feupdateenv(&env); CHECK(fetestexcept(FE_OVERFLOW) && fetestexcept(FE_INEXACT));
    CHECK(remquo(10, 3, &q) == 1 && q == 3 && remquo(-11, 3, &q) == 1 && q == -4 && remquo(29, 3, &q) == -1 && (q & 7) == 2);
    CHECK(sizeof(long double) == 8 && LDBL_MANT_DIG == DBL_MANT_DIG && sinl(0.5L) == sin(0.5) && strtold("0.1", NULL) == 0.1L && fabsl(-2.0L) == 2 && isnan(nan("")) && scalbln(1, 10) == 1024 && nexttoward(1, 2) > 1 && nextafterf(1, 2) > 1 && llroundf(2.5f) == 3 && ilogbf(8) == 3);
    static const char *const none[] = {"  - 8", " ", "\t.", " +e5", "  x", ""}; char *stop; for (int i = 0; i < 6; i++) { CHECK(strtod(none[i], &stop) == 0 && stop == none[i]); CHECK(strtof(none[i], &stop) == 0 && stop == none[i]); CHECK(strtol(none[i], &stop, 10) == 0 && stop == none[i]); CHECK(strtoul(none[i], &stop, 0) == 0 && stop == none[i]); }
    errno = 0; CHECK(strtod("1e999", NULL) == HUGE_VAL && errno == ERANGE); errno = 0; CHECK(strtof("1e39", NULL) == HUGE_VALF && errno == ERANGE); errno = 0; CHECK(strtod("1e-999", NULL) == 0 && errno == ERANGE); errno = 0; CHECK(strtod("inf", NULL) == HUGE_VAL && strtod("0e999", NULL) == 0 && !errno);
    CHECK(strtof("1.00000017881393432617187499", NULL) == 1.00000011920928955078125f && strtof("1.00000017881393432617187501", NULL) == 1.0000002384185791015625f); /* rounded once */
    CHECK(imaxabs(-5) == 5 && imaxdiv(17, 5).quot == 3 && imaxdiv(17, 5).rem == 2);
    char o[64]; int8_t i8 = -5; uint_least16_t l = 77; intmax_t m = -9;
    CHECK(snprintf(o, 64, "%" PRId8 " %" PRIuLEAST16 " %" PRIiMAX " %" PRIX64, i8, l, m, (uint64_t)255) == 11 && !strcmp(o, "-5 77 -9 FF") && sscanf("-7 300", "%" SCNd8 " %" SCNuLEAST16, &i8, &l) == 2 && i8 == -7 && l == 300);
}
static void places(void) {
    CHECK(!strcmp(setlocale(LC_ALL, NULL), "C") && setlocale(LC_ALL, "") && !setlocale(LC_ALL, "de_DE") && !strcmp(nl_langinfo(CODESET), "UTF-8") && !strcmp(nl_langinfo(MON_1), "January") && !strcmp(localeconv()->decimal_point, "."));
    locale_t l = newlocale(LC_ALL_MASK, "C", (locale_t)0);
    CHECK(l && toupper_l('a', l) == 'A' && strtod_l("1.5", NULL, l) == 1.5 && strcoll_l("a", "b", l) < 0 && iswalpha_l('a', l) && uselocale(l) == LC_GLOBAL_LOCALE && uselocale((locale_t)0) == l && uselocale(LC_GLOBAL_LOCALE) == l);
    freelocale(l);
    CHECK(index("abc", 'b') && rindex("aba", 'a')[1] == 0);
}
static void last(void) { printf("the function that was named first runs last\n"); }
static void before(void) { printf("the other one before it\n"); }
int main(void) {
    atexit(last); for (int i = 0; i < 100; i++) CHECK(!atexit(i == 99 ? before : (void (*)(void))tzset));
    characters(); literals(); strings(); streams(); threads(); files(); numbers(); places();
    printf("wide: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
