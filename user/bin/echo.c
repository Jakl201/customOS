/* echo: Print arguments. -n: no newline. */
#include <nova.h>

int main(int argc, char **argv) {
    int i = 1;
    bool nl = true;
    if (argc > 1 && !strcmp(argv[1], "-n")) { nl = false; i++; }
    for (; i < argc; i++) printf("%s%s", argv[i], i < argc - 1 ? " " : "");
    if (nl) putch('\n');
    return 0;
}
