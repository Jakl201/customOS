/* uptime: Time since boot and load. */
#include <nova.h>

int main(void) {
    struct sysinfo s;
    sysinfo(&s);
    u64 t = s.uptime_ns / 1000000000;
    printf("up %lu:%02lu:%02lu, %u processes, %u threads, %lu%% idle\n", t / 3600, t / 60 % 60, t % 60, s.procs, s.threads, s.idle_ns * 100 / s.uptime_ns);
    return 0;
}
