/* whoami: Name of the user, from System Settings. */
#include <nova.h>

int main(void) { char u[32]; printf("%s\n", config_get("username", u, sizeof u) && *u ? u : "nova"); return 0; }
