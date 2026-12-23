/* ulimit: Runs a command that can only use so much memory or start so many processes. */
#include <xev.h>

int main(int argc, char **argv) {
    int i = 1, st = 127;
    for (; i + 1 < argc && argv[i][0] == '-'; i += 2) {
        u64 v = (u64)atoi(argv[i + 1]);
        int which = argv[i][1] == 'm' ? LIMIT_MEMORY : argv[i][1] == 'p' ? LIMIT_PROCESSES : -1;
        i64 e = which < 0 ? -EINVAL : SC(limit, which, which == LIMIT_MEMORY ? v << 20 : v);
        if (e < 0) die("ulimit: %s %s: %s", argv[i], argv[i + 1], strerror((int)e));
    }
    if (i == argc) {
        i64 m = SC(limit, LIMIT_MEMORY, LIMIT_KEEP), p = SC(limit, LIMIT_PROCESSES, LIMIT_KEEP);
        printf("-m memory of a process:    %ld MB\n-p processes of the user:  %ld\n(0 = no limit)\n", m >> 20, p);
        return 0;
    }
    char p[PATH_MAX];
    if (strchr(argv[i], '/')) strlcpy(p, argv[i], sizeof p); else snprintf(p, sizeof p, "/bin/%s", argv[i]);
    int pid = spawn(p, argv + i, NULL, SPAWN_FOREGROUND);
    if (pid < 0) die("ulimit: %s: %s", argv[i], strerror(pid));
    waitpid(pid, &st, 0);
    return st;
}
