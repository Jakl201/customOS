/* Asks an administrator before a program runs as the system: authorize [--input] REASON PROGRAM [ARGUMENT...]
 * It decides nothing itself. sudo checks who asks and the password; without it nothing happens.
 * --input: what follows on the standard input goes on to the program. */
#include <gui.h>

static char **run_, why[200], pw[128], hint[120], shown[64];
static bool input, need, other;     /* need: with a password; other: an administrator other than the user */
static int pid, status = 2;
static struct account admins[16];
static int nadmins, pick;

static int start(void) {
    char *argv[40] = {"/bin/sudo", "-S"};
    int n = 2, p[2] = {-1, -1};
    if (other) { argv[n++] = "-a"; argv[n++] = admins[pick].name; }
    for (int i = 0; run_[i] && n < 39; i++) argv[n++] = run_[i];
    if (pipe(p)) return -EMFILE;
    struct spawn_opts o = {.fds = {p[0], 1, 2}};
    pid = spawn_with(argv[0], argv, &o);
    close(p[0]);
    if (pid > 0) {
        char b[512];
        i64 k;
        if (need) { write(p[1], pw, strlen(pw)); write(p[1], "\n", 1); }
        while (input && (k = read(0, b, sizeof b)) > 0) write(p[1], b, (size_t)k);
        input = false;
        memset(b, 0, sizeof b);
    }
    close(p[1]);
    memset(pw, 0, sizeof pw);
    return pid;
}
static int sudo_says(char *out, size_t cap) { /* free, confirm or password; otherwise why not */
    int p[2], st = 1;
    char *argv[] = {"/bin/sudo", "-l", NULL};
    out[0] = 0;
    if (pipe(p)) return 1;
    struct spawn_opts o = {.fds = {-1, p[1], -1}};
    int q = spawn_with(argv[0], argv, &o);
    close(p[1]);
    i64 n = q > 0 ? read(p[0], out, cap - 1) : 0;
    out[n > 0 ? n : 0] = 0;
    out[strcspn(out, "\n")] = 0;
    close(p[0]);
    if (q > 0) waitpid(q, &st, 0);
    return st;
}
static void go(void) { if (start() <= 0) strlcpy(hint, "The program could not be started", sizeof hint); }
static void tick(void) {
    int st;
    if (pid <= 0 || waitpid(pid, &st, WAIT_NOHANG) != pid) return;
    pid = 0;
    if (st == 2 && need) { strlcpy(hint, "This is not the password", sizeof hint); app_redraw(); return; }
    status = st;
    app_quit();
}
static void frame(struct ui *u) {
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    u->grip = 60;
    icon_draw(&u->c, "xevyron", 22, 46, 56);
    sym_draw(&u->c, "lock", 70, 96, 22, T.text);
    g_text_fit(&u->c, F_BOLD, R(96, 46, u->w - 116, 22), "Allow a change to the system?", T.text, -1);
    int y = 72 + ui_text(u, F_UI, R(96, 70, u->w - 116, 0), why, T.text, true);
    g_text_fit(&u->c, F_SMALL, R(96, y, u->w - 116, 18), shown, T.muted, -1);
    y += 32;
    if (other) {
        const char *n[4];
        int k = MIN(nadmins, 4);
        for (int i = 0; i < k; i++) n[i] = admins[i].full;
        g_text_fit(&u->c, F_UI, R(22, y, u->w - 44, 20), "You are not an administrator. One of them has to allow it:", T.muted, -1);
        y += 26;
        if (k > 1) { ui_segmented(u, R(22, y, u->w - 44, 30), n, k, &pick); }
        else g_text_fit(&u->c, F_MED, R(22, y, u->w - 44, 30), k ? n[0] : "There is none", T.text, -1);
        y += 40;
    }
    bool ok = false, busy = pid > 0;
    if (need) ok = ui_secret(u, R(22, y, u->w - 44, 32), pw, sizeof pw, other ? "Password of the administrator" : "Your password") == 2;
    if (*hint) g_text_fit(&u->c, F_SMALL, R(22, y + 36, u->w - 44, 18), hint, T.danger, -1);
    int by = u->h - 48;
    ok |= !need && u->key == KEY_ENTER;
    ok |= ui_button2(u, R(u->w - 22 - 104, by, 104, 32), busy ? "Checking…" : "Allow", BTN_PRIMARY, !busy && (*pw || !need));
    if (ui_button(u, R(u->w - 22 - 104 - 114, by, 104, 32), "Cancel") || u->key == KEY_ESC) { if (!busy) app_quit(); }
    if (ok && !busy && (*pw || !need)) { hint[0] = 0; go(); }
}

int main(int argc, char **argv) {
    static struct app a = {.title = "Authorisation", .icon = "authorize", .w = 430, .flags = WIN_FIXED, .frame = frame, .tick = tick, .tick_ms = 60};
    char say[64];
    int i = 1;
    if (i < argc && !strcmp(argv[i], "--input")) { input = true; i++; }
    if (argc - i < 2) die("usage: authorize [--input] REASON PROGRAM [ARGUMENT...]");
    strlcpy(why, argv[i], sizeof why);
    run_ = argv + i + 1;
    snprintf(shown, sizeof shown, "%s %s", run_[0], run_[1] ? run_[1] : "");
    int st = sudo_says(say, sizeof say);
    if (!st && !strcmp(say, "free")) { /* there is nothing to ask */
        if (start() <= 0) return 127;
        waitpid(pid, &status, 0);
        return status;
    }
    need = strcmp(say, "confirm") != 0;
    if (st == 3) {
        static struct account all[64];
        int n = accounts(all, (int)ARRAY_LEN(all));
        other = true;
        for (int k = 0; k < n && nadmins < (int)ARRAY_LEN(admins); k++) if (all[k].admin) admins[nadmins++] = all[k];
        need = true; /* sudo asks for the password of somebody else in any case */
    } else if (st) die("authorize: sudo does not work here");
    a.h = 206 + (need ? 50 : 0) + (other ? 70 : 0);
    app_run(&a);
    return status;
}
