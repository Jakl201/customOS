/* id: Shows who the user is and what they may do. */
#include <xev.h>

int main(int argc, char **argv) {
    struct cred c;
    struct account a;
    cred_get(&c);
    if (argc > 1 ? !account_find(argv[1], 0, &a) : !account_find(NULL, c.uid, &a)) { if (argc > 1) die("id: there is no user %s", argv[1]); a = (struct account){.uid = c.uid, .gid = c.gid}; }
    printf("uid=%u(%s) gid=%u(%s) %s\n", a.uid, a.name, a.gid, a.gid == GID_USERS ? "users" : a.gid ? "?" : "system", !a.uid ? "system" : a.admin ? "administrator" : "standard user");
    return 0;
}
