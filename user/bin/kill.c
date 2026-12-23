/* kill: Terminate processes. -s: stop them, -c: let them go on. */
#include <xev.h>

int main(int argc, char **argv) {
    int r = 0, how = argc > 1 && !strcmp(argv[1], "-s") ? KILL_STOP : argc > 1 && !strcmp(argv[1], "-c") ? KILL_CONTINUE : KILL_END;
    for (int i = 1 + (how != KILL_END); i < argc; i++) { int e = (int)SC(kill, atoi(argv[i]), how); if (e) { fdprintf(2, "kill: %s: %s\n", argv[i], e == -ENOENT ? "no such process" : strerror(e)); r = 1; } }
    return r;
}
