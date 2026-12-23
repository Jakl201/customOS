/* shutdown: Power off. -r: reboot. */
#include <nova.h>

int main(int argc, char **argv) { die("shutdown: %s", SC(power, argc > 1 && !strcmp(argv[1], "-r") ? POWER_REBOOT : POWER_OFF) == -EBUSY ? "a program is writing to a drive" : "not possible"); }
