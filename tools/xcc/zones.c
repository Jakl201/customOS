/* Time zones out of the variable TZ, Bessel functions, and how much sound is waiting. Prints one line for each thing that is wrong. */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/soundcard.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
static int checks, failed;
static void check(bool ok, const char *what, int line) { checks++; if (!ok) { failed++; printf("zones.c:%d: %s (errno %d)\n", line, what, errno); } }
#define CHECK(x) check(x, #x, __LINE__)
/* the second in which a zone changes: what counts before it and from then on */
static const struct { const char *tz; time_t at; int before, after; const char *was, *is; } zones[] = {
    {"CET-1CEST,M3.5.0,M10.5.0/3", 1774746000, 3600, 7200, "CET", "CEST"},
    {"CET-1CEST,M3.5.0,M10.5.0/3", 1792890000, 7200, 3600, "CEST", "CET"},
    {"EST5EDT", 1772953200, -18000, -14400, "EST", "EDT"},
    {"EST5EDT,M3.2.0,M11.1.0", 1793512800, -14400, -18000, "EDT", "EST"},
    {"AEST-10AEDT,M10.1.0,M4.1.0/3", 1775318400, 39600, 36000, "AEDT", "AEST"},
    {"AEST-10AEDT,M10.1.0,M4.1.0/3", 1791043200, 36000, 39600, "AEST", "AEDT"},
    {"<+1245>-12:45<+1345>,M9.5.0/2:45,M4.1.0/3:45", 1790431200, 45900, 49500, "+1245", "+1345"},
    {"AAA0BBB,J60/0,J300/0", 1709251200, 0, 3600, "AAA", "BBB"},
    {"AAA0BBB,J60/0,J300/0", 1740787200, 0, 3600, "AAA", "BBB"},
    {"AAA0BBB,59/0,300/0", 1709164800, 0, 3600, "AAA", "BBB"},
    {"AAA0BBB,59/0,300/0", 1740787200, 0, 3600, "AAA", "BBB"},
    {":CET-1CEST,M3.5.0,M10.5.0/3", 2531955600, 3600, 7200, "CET", "CEST"},
    {"CET", 1774746000, 3600, 7200, "CET", "CET"}};
static void t_zones(void) {
    char b[200];
    for (int i = 0; i < (int)(sizeof zones / sizeof *zones); i++) for (int k = 0; k < 2; k++) {
        time_t t = zones[i].at - 1 + k;
        struct tm m;
        setenv("TZ", zones[i].tz, 1); tzset();
        localtime_r(&t, &m);
        int off = k ? zones[i].after : zones[i].before;
        snprintf(b, sizeof b, "%s, %s the change: %ld instead of %d", zones[i].tz, k ? "after" : "before", m.tm_gmtoff, off);
        check(m.tm_gmtoff == off, b, __LINE__);
        CHECK(m.tm_isdst == (off == (zones[i].before > zones[i].after ? zones[i].before : zones[i].after)));
        struct tm c = m;
        check(mktime(&c) == t, b, __LINE__);
        strftime(b, sizeof b, "%Z", &m);
        check(!strcmp(b, k ? zones[i].is : zones[i].was), b, __LINE__);
        c = m;
        check(timegm(&c) == t + off, zones[i].tz, __LINE__);
    }
    static const char *const none[] = {"", "UTC", "UTC0", "nonsense", "CET-1CEST,M3.5.0", "CET-1CEST,M13.1.0,M10.5.0", "A1", "<+01", "CET-999", "CET-1CEST,M3.5.0,M10.5.0/3x"};
    for (int i = 0; i < (int)(sizeof none / sizeof *none); i++) { setenv("TZ", none[i], 1); time_t t = 1790000000; check(localtime(&t)->tm_gmtoff == 0, none[i], __LINE__); }
    static char own[] = "TZ=XYZ-3:30";
    putenv(own); time_t t = 0; CHECK(localtime(&t)->tm_gmtoff == 12600 && localtime(&t)->tm_min == 30);
    unsetenv("TZ");
}
static void t_bessel(void) {
    const double v[][2] = {{j0(0.5), 0.93846980724081290423}, {j0(3.75), -0.401406054936174335}, {j0(-7.25), 0.29199692419177899751}, {j0(25.5), 0.14406215754684786173}, {j0(1000), 0.024786686152420175921}, {j1(0.5), 0.24226845767487388638}, {j1(3.75), 0.033229349129679728504}, {j1(-7.25), -0.068581700653131744531}, {j1(25.5), -0.062048536491484101721}, {j1(1000), 0.0047283119070895239522}, {y0(0.25), -0.9315730249300586685}, {y0(3.75), 0.085256756977362693761}, {y0(25.5), -0.064859765498783486515}, {y0(1000), 0.0047159179776228134576}, {y1(0.25), -2.7041052293152825214}, {y1(3.75), 0.41586877934522709088}, {y1(25.5), -0.14536105872304941333}, {y1(1000), -0.024784331292351777926}, {jn(2, 0.5), 0.030604023458682641307}, {jn(5, 3.75), 0.10459554742314069759}, {jn(9, 25.5), 0.15104843439415967512}, {jn(3, -2.5), -0.21660039103911352477}, {jn(30, 10), 1.55109607825746702e-12}, {yn(2, 0.5), -5.4413708371742659509}, {yn(5, 3.75), -0.9434310515143164988}, {yn(9, 25.5), -0.062093841526263016117}};
    for (int i = 0; i < (int)(sizeof v / sizeof *v); i++) if (!(fabs(v[i][0] - v[i][1]) < 1e-13 * fmax(1, fabs(v[i][1])))) { checks++; failed++; printf("bessel %d: %.17g instead of %.17g\n", i, v[i][0], v[i][1]); } else checks++;
    CHECK(j0(0) == 1 && j1(0) == 0 && jn(4, 0) == 0); CHECK(isinf(y0(0)) && y0(0) < 0); CHECK(isnan(y1(-1)) && isnan(j0(NAN))); CHECK(jn(-3, 2.5) == -jn(3, 2.5)); CHECK(fabs(j0f(3.75f) - j0(3.75)) < 1e-6 && fabs(ynf(2, 3.75f) - yn(2, 3.75)) < 1e-6); CHECK(j0(INFINITY) == 0);
}
static void t_sound(void) {
    static short s[4800][2];
    int f = open("/dev/audio", O_WRONLY), n = -1, z = open("/dev/null", O_WRONLY);
    CHECK(ioctl(z, SNDCTL_DSP_GETODELAY, &n) < 0 && errno == EINVAL);
    CHECK(ioctl(-1, SNDCTL_DSP_GETODELAY, &n) < 0 && errno == EBADF);
    if (f < 0 || write(f, s, 4) < 0) { puts("no sound"); return; }
    usleep(100000);
    CHECK(!ioctl(f, SNDCTL_DSP_GETODELAY, &n) && n == 0);
    CHECK(write(f, s, sizeof s) == sizeof s);
    CHECK(!ioctl(f, SNDCTL_DSP_GETODELAY, &n) && n > 9600 && n <= 19200);
    int was = n;
    usleep(30000);
    CHECK(!ioctl(f, SNDCTL_DSP_GETODELAY, &n) && n < was && was - n >= 2000 && was - n < 14000);
    usleep(200000);
    CHECK(!ioctl(f, SNDCTL_DSP_GETODELAY, &n) && n == 0);
    puts("sound");
}
int main(void) {
    t_zones(); t_bessel(); t_sound();
    printf("zones: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
