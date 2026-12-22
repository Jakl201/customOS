/* reboot: Restart the machine. */
#include <nova.h>

int main(void) { SC(power, POWER_REBOOT); return 1; }
