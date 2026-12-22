/* ps: List processes. */
#include <nova.h>

int main(void) {
    static struct procinfo p[128];
    static const char *const st[] = {"run", "ready", "sleep", "zombie"};
    int n = (int)SC(proclist, p, 128);
    printf("  PID  PPID  THR  STATE       CPU     MEM  NAME\n");
    for (int i = n - 1; i >= 0; i--) printf("%5d %5d %4u  %-6s %5lu.%02lus %6luK  %s\n", p[i].pid, p[i].ppid, p[i].threads, st[p[i].state], p[i].cpu_ns / 1000000000, p[i].cpu_ns / 10000000 % 100, p[i].mem_bytes >> 10, p[i].name);
    return 0;
}
