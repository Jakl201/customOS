/* ps: List processes. */
#include <xev.h>

int main(void) {
    static struct procinfo p[128];
    static const char *const st[] = {"run", "ready", "sleep", "zombie"};
    int n = (int)SC(proclist, p, 128);
    struct account a;
    printf("  PID  PPID  USER        THR  STATE       CPU     MEM  NAME\n");
    for (int i = n - 1; i >= 0; i--) {
        char who[32];
        if (account_find(NULL, p[i].uid, &a)) strlcpy(who, a.name, sizeof who); else snprintf(who, sizeof who, "%u", p[i].uid);
        printf("%5d %5d  %-10s %4u  %-6s %5lu.%02lus %6luK  %s\n", p[i].pid, p[i].ppid, who, p[i].threads, p[i].stopped ? "stop" : st[p[i].state], p[i].cpu_ns / 1000000000, p[i].cpu_ns / 10000000 % 100, p[i].mem_bytes >> 10, p[i].name);
    }
    return 0;
}
