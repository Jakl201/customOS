/* date: Date and time in the configured time zone. */
#include <xev.h>

int main(void) {
    static const char *const wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    struct date t;
    int off = timezone_offset();
    time_split(time_now() + off, &t);
    printf("%s %04d-%02d-%02d %02d:%02d:%02d UTC%+d\n", wd[t.wday], t.year, t.mon, t.day, t.hour, t.min, t.sec, off / 3600);
    return 0;
}
