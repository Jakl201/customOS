/* sleep: Wait for a number of seconds. */
#include <nova.h>

int main(int argc, char **argv) { if (argc > 1) sleep_ms((u64)(strtod(argv[1], NULL) * 1000)); return 0; }
