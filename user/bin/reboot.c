/* reboot: Restart the machine. */
#include <xev.h>

int main(void) { die("reboot: %s", SC(power, POWER_REBOOT) == -EBUSY ? "a program is writing to a drive" : "not possible"); }
