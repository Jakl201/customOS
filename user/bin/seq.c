/* seq: Print numbers FROM..TO. */
#include <nova.h>

int main(int argc, char **argv) { int a = argc > 2 ? atoi(argv[1]) : 1, b = argc > 1 ? atoi(argv[argc - 1]) : 0; for (; a <= b; a++) printf("%d\n", a); return 0; }
