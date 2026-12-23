/* passwd: Changes a password. Without a name the own one; the old one is asked for, unless the system itself does it. */
#include <xev.h>

int main(int argc, char **argv) {
    struct cred c;
    struct account a;
    char old[128], one[128], two[128];
    bool pipe = argc > 1 && !strcmp(argv[1], "-S"), check = argc > 1 && !strcmp(argv[1], "--check"); /* for windows: old and new password on the standard input */
    if (cred_get(&c) || c.uid) die("passwd: this copy is not allowed to do anything (it has to belong to the system)");
    const char *name = argc > 1 + (pipe || check) ? argv[argc - 1] : NULL;
    if (name ? !account_find(name, 0, &a) : !account_find(NULL, c.ruid, &a)) die("passwd: there is no such user");
    if (!a.uid) die("passwd: nobody logs in as root");
    if (c.ruid && a.uid != c.ruid) die("passwd: only an administrator changes the password of somebody else: sudo passwd %s", a.name);
    bool must = c.ruid && !account_open(a.name);
    if (check && !must) return 0;
    if (must || check || pipe) { /* a window always sends a line for the old one */
        if (!read_password("Old password: ", old, sizeof old) && !pipe) return 2;
        if (must && account_check(a.name, old)) { sleep_ms(1000); sys_log("wrong password of %s", a.name); fdprintf(2, "passwd: the old password is not correct\n"); return 2; }
    }
    if (check) return 0;
    if (!read_password("New password (empty: none): ", one, sizeof one) && !pipe && isatty(0)) return 2;
    if (!pipe) { if (!read_password("Once more: ", two, sizeof two) && *one) return 2; if (strcmp(one, two)) die("passwd: these are two different passwords, nothing was changed"); }
    int e = account_password(a.name, one);
    if (e) die("passwd: %s", strerror(e));
    sys_log("the password of %s has been changed", a.name);
    if (!pipe) printf("The password of %s has been changed.\n", a.name);
    return 0;
}
