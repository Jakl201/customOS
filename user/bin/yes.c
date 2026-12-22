/* yes: Repeat a line until stopped. */
#include <nova.h>

int main(int argc, char **argv) { for (;;) printf("%s\n", argc > 1 ? argv[1] : "y"); }
