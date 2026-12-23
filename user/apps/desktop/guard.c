/* The screen before and between sessions: login, the first start, and the lock. It covers everything and takes all input. */
#include "desktop.h"
#include <xevyron/init.h>

enum { G_NONE, G_LOGIN, G_SETUP, G_LOCK };
static int mode;
static struct panel gp;
static struct account who[64];
static int nwho, sel;
static char pw[128], again_[128], full[64], name[32], hint[160];
static bool named, automatic, german, off_asked;    /* named: the account name was typed, not derived */
static bool has_pw;
static struct canvas back;              /* the wallpaper, a little darker */
static u64 shake;                       /* when a wrong password was entered */
static int check_pid;                   /* of the program that looks at the password on the lock screen */

bool guard_active(void) { return mode != G_NONE; }
static bool anywhere(struct layer *l, int x, int y) { (void)l; (void)x; (void)y; return true; }
static struct rect whole(void) { return R(0, 0, scr.w, scr.h); }
static void backdrop(void) {
    if (back.w != scr.w || back.h != scr.h) { canvas_free(&back); back = canvas_new(scr.w, scr.h); }
    if (!back.px) return;
    g_blit(&back, 0, 0, &wall, whole());
    g_blur(&back, whole(), 18);
    g_fill(&back, whole(), 0x38000000);
}
static void leave(int status) { /* the first process starts what comes next */
    memset(pw, 0, sizeof pw); memset(again_, 0, sizeof again_);
    for (int i = 0; i < 10; i++) { fade = 256 - i * 28; scene_expose(); scene_frame(); sleep_ms(14); }
    exit(status);
}
static void power(int how) { farewell(how == POWER_REBOOT ? "Restarting" : "Shutting down"); sync(); SC(power, how); scene_expose(); damage_all(); }
static void choose(int i) {
    sel = CLAMP(i, 0, MAX(nwho - 1, 0));
    memset(pw, 0, sizeof pw);
    hint[0] = 0;
    has_pw = mode == G_LOCK ? true : nwho && !account_open(who[sel].name);
    gp.u.focus = (u64)pw;
}
static void wrong(const char *t) { strlcpy(hint, t, sizeof hint); shake = clock_ms(); memset(pw, 0, sizeof pw); gp.u.focus = (u64)pw; }
static void unlock(void) { mode = G_NONE; memset(pw, 0, sizeof pw); layer_show(&gp.l, false); canvas_free(&back); hit_dirty = true; damage_all(); }

static void portrait(struct ui *u, float x, float y, float r, const char *n) {
    char l[5];
    const char *p = n;
    u32 cp = *p ? utf8_next(&p) : '?';
    l[utf8_put(l, cp >= 'a' && cp <= 'z' ? cp - 32 : cp)] = 0;
    g_disc(&u->c, x, y, r + 2, 0x38FFFFFF);
    g_disc(&u->c, x, y, r, T.accent);
    g_text_fit(&u->c, FT(SEMIBOLD, (int)(r * 10)), R((int)(x - r), (int)(y - r), (int)(2 * r), (int)(2 * r)), l, 0xFFFFFFFF, 0);
}
static bool round_button(struct ui *u, int x, int y, const char *sym, const char *label) {
    struct rect r = R(x - 22, y - 22, 44, 44);
    bool h = ui_hover(u, r);
    g_disc(&u->c, (float)x, (float)y, 22, h ? 0x60FFFFFF : 0x34FFFFFF);
    sym_draw(&u->c, sym, (float)x, (float)y, 19, 0xFFFFFFFF);
    g_text_fit(&u->c, F_SMALL, R(x - 60, y + 27, 120, 18), label, 0xE0FFFFFF, 0);
    return ui_click(u, R(x - 40, y - 22, 80, 68));
}
static void clock_big(struct ui *u) {
    static const char *const day[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"}, *const mon[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    char t[64];
    struct date m;
    time_split(time_now() + timezone_offset(), &m);
    snprintf(t, sizeof t, "%s, %d %s", day[m.wday % 7], m.day, mon[CLAMP(m.mon, 1, 12) - 1]);
    g_text_fit(&u->c, F_TITLE, R(0, u->h / 12, u->w, 26), t, 0xE8FFFFFF, 0);
    snprintf(t, sizeof t, "%02d:%02d", m.hour, m.min);
    g_text_fit(&u->c, FT(SEMIBOLD, 860), R(0, u->h / 12 + 22, u->w, 104), t, 0xF4FFFFFF, 0);
}
static void layout_button(struct ui *u) { /* a password is hard to type when it is not known what the keys mean */
    struct rect r = R(u->w - 116, 20, 96, 30);
    g_round(&u->c, r, 15, ui_hover(u, r) ? 0x50FFFFFF : 0x2CFFFFFF);
    sym_draw(&u->c, "keyboard", (float)r.x + 20, (float)r.y + 15, 17, 0xFFFFFFFF);
    g_text_fit(&u->c, F_MED, R(r.x + 34, r.y, r.w - 40, r.h), german ? "DE" : "US", 0xFFFFFFFF, 0);
    if (ui_click(u, r)) { german = !german; SC(keymap, german ? KEYMAP_DE : KEYMAP_US); }
}

/* ---- login and lock ---- */
static void enter(void) {
    if (mode == G_LOGIN) {
        if (!account_check(who[sel].name, pw)) { sys_log("%s has logged in on the screen", who[sel].name); leave((int)(SESSION_USER + who[sel].uid)); }
        sys_log("wrong password of %s on the screen", who[sel].name);
        sleep_ms(700); /* makes guessing slow */
        wrong("This is not the password");
        return;
    }
    if (check_pid > 0) return;
    int p[2];
    if (pipe(p)) return;
    struct spawn_opts o = {.fds = {p[0], -1, -1}};
    char *argv[] = {"/bin/passwd", "--check", NULL};
    check_pid = spawn_with(argv[0], argv, &o);
    close(p[0]);
    write(p[1], pw, strlen(pw));
    write(p[1], "\n", 1);
    close(p[1]);
    memset(pw, 0, sizeof pw);
    if (check_pid <= 0) wrong("The password cannot be checked");
}
static void login_frame(struct ui *u) {
    int cx = u->w / 2, cy = u->h * 55 / 100, dx = 0;
    clock_big(u);
    layout_button(u);
    if (shake) { u64 t = u->now - shake; if (t < 420) { dx = (int)(sin((double)t / 22.) * 9. * (1. - (double)t / 420.)); u->moving = true; } else shake = 0; }
    const struct account *a = &who[sel];
    portrait(u, (float)cx, (float)cy - 66, 46, a->full);
    g_text_fit(&u->c, FT(SEMIBOLD, 190), R(cx - 200, cy - 10, 400, 30), a->full, 0xFFFFFFFF, 0);
    struct rect f = R(cx - 120 + dx, cy + 30, 240, 34);
    if (mode == G_LOCK && check_pid > 0) { g_text_fit(&u->c, F_UI, f, "Checking…", 0xE0FFFFFF, 0); u->moving = true; }
    else if (has_pw) {
        g_round(&u->c, f, 17, 0x44FFFFFF);
        int e = ui_password(u, R(f.x + 14, f.y, f.w - 50, f.h), pw, sizeof pw, "Password", 0xFFFFFFFF);
        if (e == 1) hint[0] = 0;
        struct rect go = R(f.x + f.w - 31, f.y + 3, 28, 28);
        g_disc(&u->c, (float)go.x + 14, (float)go.y + 14, 13, *pw ? 0x90FFFFFF : 0x30FFFFFF);
        sym_draw(&u->c, "chevron.right", (float)go.x + 14, (float)go.y + 14, 14, 0xFFFFFFFF);
        if (*pw && (e == 2 || ui_click(u, go))) enter();
    } else {
        f = R(cx - 60, cy + 30, 120, 34);
        g_round(&u->c, f, 17, ui_hover(u, f) ? 0x60FFFFFF : 0x44FFFFFF);
        g_text_fit(&u->c, F_MED, f, "Log In", 0xFFFFFFFF, 0);
        if (ui_click(u, f) || u->key == KEY_ENTER || u->key == KEY_KPENTER) enter();
    }
    if (*hint) g_text_fit(&u->c, F_UI, R(cx - 250, cy + 72, 500, 20), hint, 0xFFFFFFFF, 0);
    int shown = MIN(nwho - 1, 7), pick = -1;
    for (int k = 0; k < shown; k++) { /* the others stay in reach */
        int i = (sel + 1 + k) % nwho, x = cx + (2 * k - shown + 1) * 56, y = cy + 122;
        portrait(u, (float)x, (float)y, ui_hover(u, R(x - 40, y - 22, 80, 66)) ? 22 : 20, who[i].full);
        g_text_fit(&u->c, F_SMALL, R(x - 52, y + 26, 104, 18), who[i].full, 0xE0FFFFFF, 0);
        if (ui_click(u, R(x - 40, y - 22, 80, 66))) pick = i;
    }
    if (pick >= 0) { choose(pick); u->again = true; }
    if (nwho > 1 && (u->key == KEY_UP || u->key == KEY_DOWN)) { choose((sel + (u->key == KEY_UP ? nwho - 1 : 1)) % nwho); u->again = true; }
    if (mode == G_LOCK) { g_text_fit(&u->c, F_UI, R(0, u->h - 60, u->w, 20), "Your programs keep running while the screen is locked", 0xB0FFFFFF, 0); return; }
    if (round_button(u, cx - 50, u->h - 92, "reload", "Restart")) power(POWER_REBOOT);
    if (round_button(u, cx + 50, u->h - 92, "power", "Shut Down")) power(POWER_OFF);
}

/* ---- the first start ---- */
static void create(void) {
    struct account a = {.admin = true}, old;
    const char *bad = account_problem(name);
    if (!*full) bad = "Please enter your name";
    else if (strpbrk(full, ":\n")) bad = "A name cannot contain a colon";
    else if (!bad && strcmp(pw, again_)) bad = "The two passwords are different";
    if (bad) { strlcpy(hint, bad, sizeof hint); return; }
    int e = 0;
    if (nwho) { /* the one account of a system that has been installed or updated gets its name now, and keeps its files */
        old = a = who[0];
        a.admin = true;
        if (strcmp(old.name, name)) {
            snprintf(a.home, sizeof a.home, "/users/%s", name);
            if (!(e = rename(old.home, a.home))) e = account_remove(old.name, false);
        }
    }
    strlcpy(a.name, name, sizeof a.name);
    strlcpy(a.full, full, sizeof a.full);
    if (!e) e = account_save(&a);
    if (!e) e = account_password(name, pw);
    if (!e) e = conf_set(CONFIG_SYSTEM, "keymap", german ? "de" : "us");
    if (!e) e = conf_set(CONFIG_SYSTEM, "autologin", automatic || !*pw ? name : NULL);
    if (!e) e = conf_set(CONFIG_SYSTEM, "setup", NULL);
    if (!e && !account_find(name, 0, &a)) e = -EIO;
    if (e) { snprintf(hint, sizeof hint, "The account could not be created: %s", strerror(e)); return; }
    sync();
    sys_log("the first account %s has been created", name);
    leave((int)(SESSION_USER + a.uid));
}
static void field_row(struct ui *u, struct rect c, int *y, const char *label) { g_text_fit(&u->c, F_UI, R(c.x + 28, *y, 126, 32), label, T.text, 1); }
static void setup_frame(struct ui *u) {
    static const char *const maps[] = {"English (US)", "German"};
    int w = 500, h = 520, y, k = german;
    struct rect c = R((u->w - w) / 2, MAX((u->h - h) / 2, 0), w, h);
    g_shadow(&u->c, c, 28, 40, 14, 110);
    g_round(&u->c, c, 28, T.dark ? 0xF0222327 : 0xF4F7F8FB);
    icon_draw(&u->c, "xevyron", (float)(c.x + w / 2 - 36), (float)c.y + 24, 72);
    g_text_fit(&u->c, FT(BOLD, 240), R(c.x, c.y + 104, w, 32), nwho ? "Welcome Back to Xevyron OS" : "Welcome to Xevyron OS", T.text, 0);
    g_text_fit(&u->c, F_UI, R(c.x + 20, c.y + 136, w - 40, 20), nwho ? "Your files are still there. Set up your account to go on." : "Create your account. It manages this computer.", T.muted, 0);
    y = c.y + 178;
    int fx = c.x + 166, fw = w - 166 - 34;
    bool done = false;
    field_row(u, c, &y, "Keyboard");
    if (ui_segmented(u, R(fx, y, fw, 32), maps, 2, &k)) { german = k; SC(keymap, german ? KEYMAP_DE : KEYMAP_US); }
    y += 44; field_row(u, c, &y, "Your name");
    int e = ui_field(u, R(fx, y, fw, 32), full, sizeof full, "Ada Lovelace");
    if (e == 1 && !named) { account_name_from(full, name, sizeof name); u->again = true; }
    done |= e == 2;
    y += 44; field_row(u, c, &y, "Account name");
    e = ui_field(u, R(fx, y, fw, 32), name, sizeof name, "ada");
    if (e == 1) named = *name != 0;
    done |= e == 2;
    y += 44; field_row(u, c, &y, "Password");
    done |= ui_secret(u, R(fx, y, fw, 32), pw, sizeof pw, "Empty: no password") == 2;
    y += 44; field_row(u, c, &y, "Once more");
    done |= ui_secret(u, R(fx, y, fw, 32), again_, sizeof again_, "Repeat the password") == 2;
    y += 44; field_row(u, c, &y, "Log in by itself");
    ui_switch(u, R(fx, y, 44, 32), &automatic);
    if (*hint) g_text_fit(&u->c, F_UI, R(c.x + 20, c.y + h - 78, w - 40, 20), hint, T.danger, 0);
    if (ui_button2(u, R(c.x + w - 34 - 150, c.y + h - 52, 150, 34), "Create Account", BTN_PRIMARY, *full && *name) || (done && *full && *name)) create();
    if (ui_button(u, R(c.x + 34, c.y + h - 52, 110, 34), "Shut Down")) power(POWER_OFF);
}
static void frame(struct ui *u) {
    if (back.px) g_blit(&u->c, 0, 0, &back, whole());
    if (mode == G_SETUP) setup_frame(u); else login_frame(u);
}

/* ---- what the rest calls ---- */
static void cover(void) {
    backdrop();
    panel_place(&gp, whole());
    gp.keys = true;
    layer_show(&gp.l, true);
    gp.dirty = true;
    hit_dirty = true;
}
void guard_refit(void) { if (mode) cover(); }
static void start(void) {
    char v[16];
    if (gp.frame) return;
    panel_init(&gp, Z_GUARD, SH_NONE, frame);
    gp.l.hit = anywhere;
    gp.l.solid = true;
    gp.l.radius = 0;
    german = config_get("keymap", v, sizeof v) && !strcmp(v, "de");
}
void guard_login(void) {
    char v[32];
    start();
    nwho = accounts(who, (int)ARRAY_LEN(who));
    bool fresh = conf_get(CONFIG_SYSTEM, "setup", v, sizeof v) && !strcmp(v, "account") && nwho <= 1;
    mode = !nwho || fresh ? G_SETUP : G_LOGIN;
    if (mode == G_SETUP && nwho && strcmp(who[0].full, "User")) { strlcpy(full, who[0].full, sizeof full); strlcpy(name, who[0].name, sizeof name); }
    choose(0);
    if (mode == G_SETUP) gp.u.focus = 0, ui_focus(&gp.u, full);
    cover();
    printf("desktop: %s\n", mode == G_SETUP ? "first start" : "login");
}
void guard_lock(void) {
    struct cred c;
    if (mode || cred_get(&c) || !account_find(NULL, c.uid, &who[0]) || installing()) return;
    start();
    menu_close();
    overlays_close();
    nwho = 1;
    mode = G_LOCK;
    choose(0);
    cover();
}
void guard_key(const struct key_event *k) { if (k->code == KEY_POWER) { if (k->down) guard_power(); return; } panel_key(&gp, k); }
void guard_power(void) { /* the button on the computer */
    if (mode != G_LOCK) { power(POWER_OFF); return; }
    if (off_asked) { unlock(); session_end(POWER_OFF); return; }
    off_asked = true;
    strlcpy(hint, "Press the button again to shut down. Programs are asked to close first.", sizeof hint);
    gp.dirty = true;
}
int guard_tick(void) {
    static int minute = -1;
    int m = (int)(time_now() / 60), status;
    if (!mode) return 1000;
    if (m != minute) { minute = m; gp.dirty = true; }
    if (check_pid > 0 && waitpid(check_pid, &status, WAIT_NOHANG) == check_pid) {
        check_pid = 0;
        if (!status) unlock(); else wrong("This is not the password");
        gp.dirty = true;
    }
    return check_pid > 0 ? 40 : 500;
}
