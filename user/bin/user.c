/* user: Shows and manages the accounts. */
#include <xev.h>

int main(int argc, char **argv) {
    static struct account all[64];
    struct account a = {0};
    const char *op = argc > 1 ? argv[1] : "list", *name = argc > 2 ? argv[2] : NULL;
    int n = accounts(all, 64), e = 0, admins = 0;
    for (int i = 0; i < n; i++) admins += all[i].admin;
    if (!strcmp(op, "list")) { for (int i = 0; i < n; i++) printf("%-5u %-16s %-14s %s\n", all[i].uid, all[i].name, all[i].admin ? "Administrator" : "Standard", all[i].full); return 0; }
    if (!name) die("usage: user list | add NAME [-a] [-n FULLNAME] [-p] | change NAME [-a or -s] [-n FULLNAME] [-p] | remove NAME [-f]\n  -a administrator, -s standard user, -p asks for a password, -f with all files");
    bool known = account_find(name, 0, &a), files = false, secret = false, was = known && a.admin;
    if (!strcmp(op, "add") && known) die("user: %s exists already", name);
    if (strcmp(op, "add") && (!known || !a.uid)) die("user: there is no user %s", name);
    if (!known) { const char *bad = account_problem(name); if (bad) die("user: %s", bad); strlcpy(a.name, name, sizeof a.name); }
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-a")) a.admin = true;
        else if (!strcmp(argv[i], "-s")) a.admin = false;
        else if (!strcmp(argv[i], "-f")) files = true;
        else if (!strcmp(argv[i], "-p")) secret = true;
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) strlcpy(a.full, argv[++i], sizeof a.full);
        else die("user: %s means nothing here", argv[i]);
    }
    if (was && admins == 1 && (!strcmp(op, "remove") || !a.admin)) die("user: %s is the only administrator", name);
    if (!strcmp(op, "add") || !strcmp(op, "change")) { 
        char pw[128] = "";
        if (secret && !read_password("Password of the new account: ", pw, sizeof pw) && isatty(0)) return 2;
        if (!(e = account_save(&a)) && (!known || secret)) e = account_password(name, pw);
        memset(pw, 0, sizeof pw);
    }
    else if (!strcmp(op, "remove")) {
        static struct procinfo p[256];
        int k = (int)SC(proclist, p, 256);
        for (int i = 0; i < k; i++) if (p[i].uid == a.uid) die("user: %s is logged in", name);
        e = account_remove(name, files);
    } else die("user: unknown: %s", op);
    if (e) die("user: %s: %s", name, e == -EACCES || e == -EPERM ? "only an administrator can do this: sudo user ..." : strerror(e));
    sys_log("account %s: %s", name, op);
    sync();
    return 0;
}
