/* whoami: Name of the user. */
#include <xev.h>

int main(void) { struct cred c; struct account a; cred_get(&c); if (account_find(NULL, c.uid, &a)) printf("%s\n", a.name); else printf("%u\n", c.uid); return 0; }
