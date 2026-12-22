/* shutdown: Power off. -r: reboot. */
#include <nova.h>

int main(int argc, char **argv) { SC(power, argc > 1 && !strcmp(argv[1], "-r") ? POWER_REBOOT : POWER_OFF); return 1; }
