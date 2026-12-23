/* env: Shows the environment, or starts a program with more of it: env NAME=VALUE... COMMAND. */
#include <xev.h>

int main(int argc, char **argv) {
    int i = 1, st = 127;
    for (char *eq; i < argc && (eq = strchr(argv[i], '=')); i++) { *eq = 0; setenv(argv[i], eq + 1, 1); }
    if (i == argc) { for (char **e = environ; *e; e++) printf("%s\n", *e); return 0; }
    char p[PATH_MAX];
    if (strchr(argv[i], '/')) strlcpy(p, argv[i], sizeof p); else snprintf(p, sizeof p, "/bin/%s", argv[i]);
    int pid = spawn(p, argv + i, NULL, SPAWN_FOREGROUND);
    if (pid < 0) die("env: %s: %s", argv[i], strerror(pid));
    waitpid(pid, &st, 0);
    return st;
}
