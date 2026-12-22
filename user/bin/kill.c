/* kill: Terminate processes. */
#include <nova.h>

int main(int argc, char **argv) {
    int r = 0;
    for (int i = 1; i < argc; i++) { int e = kill(atoi(argv[i])); if (e) { fdprintf(2, "kill: %s: %s\n", argv[i], e == -ENOENT ? "no such process" : strerror(e)); r = 1; } }
    return r;
}
