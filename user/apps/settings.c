/* System Settings. What belongs to the user is stored in /home/.config/xevyron.conf and applied at once; what concerns everybody needs an administrator. */
#include <gui.h>
#include <picture.h>

#define SIDE 200
#define LEFT (SIDE + 2 * SIDE_INSET)
enum { USER, NETWORK, SOUND, DISPLAY, LOOK, WALLPAPER, DOCK, APPS, KEYS, TIME, STORAGE, ABOUT, PAGES };
static const struct { const char *arg, *name, *sym; bool gap; } page_list[PAGES] = {
    {"user", "Users", "person"}, {"network", "Network", "network"}, {"sound", "Sound", "speaker.2"}, {"display", "Display", "desktop"},
    {"appearance", "Appearance", "sun", true}, {"wallpaper", "Wallpaper", "photo"}, {"desktop", "Desktop & Dock", "window"}, {"applications", "Applications", "apps"},
    {"keyboard", "Keyboard & Mouse", "keyboard", true}, {"time", "Date & Time", "clock"}, {"storage", "Storage", "drive"}, {"about", "About", "info"},
};
static int page = LOOK, off, height, X, W;      /* scroll position, height of the page, left edge and width of the content */
static struct netinfo net;
static struct sysinfo si;
static struct hwinfo hw;
static struct statfs vol;
static struct audioinfo snd;
static bool no_net, other_net, dead_net; /* there is hardware for it, but no driver / but it does not answer */
static bool safe;                       /* started without some of the drivers */
static char gpu[64];

/* ---- storing ---- */
static struct { char key[16]; int v; bool on; u64 at; } wait_;  /* a slider that is still moving: applied a few times a second */
static void apply(const char *k, const char *v) {
    int e = config_set(k, v);
    if (e) notify("The setting was not saved", error_text(e));
    desktop_send(GUI_RELOAD, 0, 0, 0);
}
static void apply_int(const char *k, int v) { char t[12]; snprintf(t, sizeof t, "%d", v); apply(k, t); }
static int get_int(const char *k, int fallback) { char v[16]; return config_get(k, v, sizeof v) ? atoi(v) : fallback; }
static void apply_soon(const char *k, int v) { strlcpy(wait_.key, k, sizeof wait_.key); wait_.v = v; wait_.on = true; }

/* ---- cards made of rows ---- */
static struct { int y, end; bool first; } K;
static void heading(struct ui *u, int *y, const char *t) { g_text(&u->c, F_BOLD, X + 4, *y, t, T.text); *y += 26; }
static void card(struct ui *u, int *y, int h) { ui_card(u, R(X, *y, W, h)); K.y = *y; K.end = *y + h; K.first = true; *y += h + 22; }
static struct rect row(struct ui *u, const char *label, const char *note) { /* returns the area on the right for a control */
    int h = note ? 54 : 44, w = MIN(text_w(F_UI, label) + 24, W * 2 / 3);
    struct rect r = R(X + 16, K.y, W - 32, h);
    if (!K.first) g_fill(&u->c, R(r.x, r.y, r.w, 1), T.line);
    K.first = false;
    K.y += h;
    g_text_fit(&u->c, F_UI, R(r.x, r.y + (note ? 8 : 0), W * 2 / 3, note ? 20 : h), label, T.text, -1);
    if (note) { g_text_fit(&u->c, F_SMALL, R(r.x, r.y + 28, r.w - 70, 17), note, T.muted, -1); w = 60; }
    return R(r.x + w, r.y, r.w - w, h);
}
static void fact(struct ui *u, const char *k, const char *v) { struct rect r = row(u, k, NULL); g_text_fit(&u->c, F_UI, r, v, T.muted, 1); }
static bool choice(struct ui *u, const char *label, const char *note, bool on) { /* one of several, marked with a tick */
    struct rect all = R(X + 4, K.y + 2, W - 8, 40), r;
    if (ui_hover(u, all)) g_round(&u->c, all, 10, T.card);
    r = row(u, label, NULL);
    if (note) g_text_fit(&u->c, F_UI, R(r.x, r.y, r.w - 30, r.h), note, T.muted, 1);
    if (on) sym_draw(&u->c, "check", (float)(r.x + r.w) - 9, (float)r.y + 22, 17, T.accent);
    return ui_click(u, all) && !on;
}
static bool toggle(struct ui *u, const char *label, const char *note, bool *v) { return ui_switch(u, row(u, label, note), v); }
static bool slider(struct ui *u, const char *label, const char *lo, const char *hi, int *v, int max) {
    struct rect r = row(u, label, NULL);
    int w = MIN(r.w - 60, 300), x = r.x + r.w - w - 28;
    sym_draw(&u->c, lo, (float)x - 18, (float)r.y + 22, 15, T.muted);
    sym_draw(&u->c, hi, (float)(x + w) + 18, (float)r.y + 22, 19, T.muted);
    return ui_slider(u, R(x, r.y + 10, w, 24), v, max);
}

/* ---- pages: each returns where it ends ---- */
static void avatar(struct canvas *c, float x, float y, float r, const char *name) {
    char l[5];
    const char *p = name;
    u32 cp = *p ? utf8_next(&p) : 'N';
    l[utf8_put(l, cp >= 'a' && cp <= 'z' ? cp - 32 : cp)] = 0;
    g_disc(c, x, y, r, T.accent);
    g_text_fit(c, FT(SEMIBOLD, (int)(r * 10)), R((int)(x - r), (int)(y - r), (int)(2 * r), (int)(2 * r)), l, T.on_accent, 0);
}
static struct account me, people[64];
static int npeople;
static void users_load(void) {
    struct cred c;
    npeople = accounts(people, (int)ARRAY_LEN(people));
    if (cred_get(&c) || !account_find(NULL, c.uid, &me)) { strlcpy(me.full, "System", sizeof me.full); strlcpy(me.name, "root", sizeof me.name); me.admin = true; }
}
/* Something for the whole computer: an administrator is asked, and what happened is known when the question has ended. */
static struct { int pid; char failed[64]; } adm;
static void ask_admin(const char *why, char *const argv[], const char *input, const char *failed) {
    if (adm.pid > 0) return;
    adm.pid = admin_start(why, argv, input);
    strlcpy(adm.failed, failed, sizeof adm.failed);
}
static void system_set(const char *key, const char *v) {
    char *a[] = {"/bin/sysconf", (char *)(u64)key, (char *)(u64)v, NULL};
    ask_admin("“System Settings” wants to change a setting for all users.", a, NULL, "The setting was not changed");
}
static void admin_poll(void) {
    int st;
    if (adm.pid <= 0 || waitpid(adm.pid, &st, WAIT_NOHANG) != adm.pid) return;
    adm.pid = 0;
    if (st && st != 2) notify(adm.failed, "See “dmesg” or /var/log/system.log for the reason.");
    users_load();
    clock_apply();
    desktop_send(GUI_RELOAD, 0, 0, 0);
    app_redraw();
}
/* The own password: the program for it checks the old one. */
static int set_password(const char *old, const char *new_) {
    char *a[] = {"/bin/passwd", "-S", NULL};
    int p[2], st = 1;
    if (pipe(p)) return 1;
    struct spawn_opts o = {.fds = {p[0], -1, -1}};
    int pid = spawn_with(a[0], a, &o);
    close(p[0]);
    if (pid > 0) { write(p[1], old, strlen(old)); write(p[1], "\n", 1); write(p[1], new_, strlen(new_)); write(p[1], "\n", 1); }
    close(p[1]);
    if (pid > 0) waitpid(pid, &st, 0);
    return st;
}
static enum { S_NONE, S_PASS, S_NAME, S_NEW, S_REMOVE } sheet;
static char f_old[128], f_new[128], f_again[128], f_full[64], f_name[32], f_say[120];
static bool f_admin, f_named, f_first;
static struct account f_who;
static void sheet_start(int k) {
    sheet = k;
    f_first = true;
    f_named = f_admin = false;
    memset(f_old, 0, sizeof f_old); memset(f_new, 0, sizeof f_new); memset(f_again, 0, sizeof f_again);
    f_full[0] = f_name[0] = f_say[0] = 0;
    if (k == S_NAME) strlcpy(f_full, me.full, sizeof f_full);
}
static void user_sheet(struct ui *u) {
    static const char *const heads[] = {"", "Change Password", "Change Name", "New User", ""};
    if (sheet == S_REMOVE) {
        static const char *const b[] = {"Remove Account", "Cancel", "Remove with All Files"};
        char t[200], *a[] = {"/bin/user", "remove", f_who.name, NULL, NULL};
        snprintf(t, sizeof t, "%s will not be able to log in any more. The files in %s can stay on this computer.", f_who.full, f_who.home);
        int k = ui_dialog(u, "tile:person:7C818C", "Remove this user?", t, b, 3);
        if (k == 2) a[3] = "-f";
        if (k == 0 || k == 2) ask_admin("“System Settings” wants to remove a user from this computer.", a, NULL, "The user was not removed");
        if (k >= 0) sheet = S_NONE;
        return;
    }
    int rows = sheet == S_NAME ? 1 : sheet == S_PASS ? 3 : 5, y;
    struct rect r = ui_sheet(u, 420, 118 + rows * 42 + (*f_say ? 22 : 0));
    bool ok = false, done = false;
    g_text_fit(&u->c, F_BOLD, R(r.x + 22, r.y + 16, r.w - 44, 24), heads[sheet], T.text, -1);
    y = r.y + 54;
    int x = r.x + 146, w = r.w - 146 - 22;
    #define ROW(l) g_text_fit(&u->c, F_UI, R(r.x + 12, y, 122, 32), l, T.text, 1)
    if (sheet == S_PASS) {
        ROW("Old password"); ok |= ui_secret(u, R(x, y, w, 32), f_old, sizeof f_old, "") == 2; y += 42;
        if (f_first) u->focus = (u64)f_old;
    } else {
        ROW("Full name");
        int e = ui_field(u, R(x, y, w, 32), f_full, sizeof f_full, "Ada Lovelace");
        if (e == 1 && sheet == S_NEW && !f_named) account_name_from(f_full, f_name, sizeof f_name);
        ok |= e == 2; y += 42;
        if (f_first) ui_focus(u, f_full);
    }
    f_first = false;
    if (sheet == S_NEW) { ROW("Account name"); int e = ui_field(u, R(x, y, w, 32), f_name, sizeof f_name, "ada"); if (e == 1) f_named = *f_name != 0; ok |= e == 2; y += 42; }
    if (sheet != S_NAME) {
        ROW(sheet == S_PASS ? "New password" : "Password"); ok |= ui_secret(u, R(x, y, w, 32), f_new, sizeof f_new, "Empty: no password") == 2; y += 42;
        ROW("Once more"); ok |= ui_secret(u, R(x, y, w, 32), f_again, sizeof f_again, "") == 2; y += 42;
    }
    if (sheet == S_NEW) { ROW("Administrator"); ui_switch(u, R(x, y, 44, 32), &f_admin); y += 42; }
    #undef ROW
    if (*f_say) g_text_fit(&u->c, F_SMALL, R(r.x + 22, y, r.w - 44, 18), f_say, T.danger, -1);
    int by = r.y + r.h - 48;
    ok |= ui_button2(u, R(r.x + r.w - 122, by, 100, 32), sheet == S_NEW ? "Create" : "Change", BTN_PRIMARY, sheet == S_PASS || *f_full);
    if (ui_button(u, R(r.x + r.w - 232, by, 100, 32), "Cancel") || u->key == KEY_ESC) done = true;
    if (ok) {
        const char *bad = sheet == S_NEW ? account_problem(f_name) : NULL;
        struct account a;
        if (sheet != S_NAME && strcmp(f_new, f_again)) bad = "The two passwords are different";
        if (sheet != S_PASS && (!*f_full || strpbrk(f_full, ":\n"))) bad = "Please enter a name without a colon";
        if (sheet == S_NEW && account_find(f_name, 0, &a)) bad = "This account exists already";
        if (bad) strlcpy(f_say, bad, sizeof f_say);
        else if (sheet == S_PASS) { int st = set_password(f_old, f_new); if (st) strlcpy(f_say, st == 2 ? "The old password is not correct" : "The password could not be changed", sizeof f_say); else { done = true; notify("Password changed", "Use the new one from now on."); } }
        else if (sheet == S_NAME) { char *v[] = {"/bin/user", "change", me.name, "-n", f_full, NULL}; ask_admin("“System Settings” wants to change the name of an account.", v, NULL, "The name was not changed"); done = true; }
        else {
            char line[130], *v[] = {"/bin/user", "add", f_name, f_admin ? "-a" : "-s", "-n", f_full, "-p", NULL};
            snprintf(line, sizeof line, "%s\n", f_new);
            ask_admin("“System Settings” wants to add a user to this computer.", v, line, "The user was not added");
            memset(line, 0, sizeof line);
            done = true;
        }
    }
    ui_sheet_end(u, done);
    if (done) sheet_start(S_NONE);
}
static int user_page(struct ui *u, int y) {
    static const int after[] = {0, 1, 5, 15, 30};
    static const char *const names[] = {"Never", "1 min", "5 min", "15 min", "30 min"};
    static int lock = -1;
    char v[32] = "", *none = "";
    if (lock < 0) { int m = get_int("lockafter", 0); for (lock = 4; lock && after[lock] != m; lock--) {} }
    avatar(&u->c, (float)X + (float)W / 2, (float)y + 48, 44, me.full);
    g_text_fit(&u->c, F_LARGE, R(X, y + 102, W, 32), me.full, T.text, 0);
    g_text_fit(&u->c, F_UI, R(X, y + 132, W, 20), me.admin ? "Administrator" : "Standard user", T.muted, 0);
    y += 174;
    card(u, &y, 54 + 54 + 54 + 54);
    struct rect r = row(u, "Name", me.name);
    if (ui_button(u, R(r.x + r.w - 92, r.y + 12, 92, 30), "Change…")) sheet_start(S_NAME);
    r = row(u, "Password", "Needed to log in, to unlock the screen and to change the system");
    if (ui_button(u, R(r.x + r.w - 92, r.y + 12, 92, 30), "Change…")) sheet_start(S_PASS);
    r = row(u, "Lock the screen", "When nobody uses the computer for a while. Super+L locks at once");
    r = R(r.x + r.w - 270, r.y + 12, 270, 30);
    if (ui_segmented(u, r, names, 5, &lock)) apply_int("lockafter", after[lock]);
    conf_get(CONFIG_SYSTEM, "autologin", v, sizeof v);
    bool own = !strcmp(v, me.name);
    if (toggle(u, "Log in automatically", "The computer starts this session without asking for a password", &own)) system_set("autologin", own ? me.name : none);
    heading(u, &y, "Other Users");
    int others = 0;
    for (int i = 0; i < npeople; i++) others += people[i].uid != me.uid;
    card(u, &y, (others + 1) * 54);
    for (int i = 0; i < npeople; i++) {
        if (people[i].uid == me.uid) continue;
        bool adm_ = people[i].admin;
        r = row(u, "", NULL);
        K.y += 10; /* as high as a row with a note */
        avatar(&u->c, (float)X + 34, (float)r.y + 27, 16, people[i].full);
        g_text_fit(&u->c, F_UI, R(X + 62, r.y + 8, 200, 20), people[i].full, T.text, -1);
        g_text_fit(&u->c, F_SMALL, R(X + 62, r.y + 28, 200, 17), adm_ ? "Administrator" : "Standard user", T.muted, -1);
        int e = X + W - 16;
        if (ui_button(u, R(e - 84, r.y + 12, 84, 30), "Remove…")) { f_who = people[i]; sheet_start(S_REMOVE); }
        if (ui_button(u, R(e - 84 - 158, r.y + 12, 150, 30), adm_ ? "Make Standard" : "Make Administrator")) {
            char *a[] = {"/bin/user", "change", people[i].name, adm_ ? "-s" : "-a", NULL};
            ask_admin("“System Settings” wants to change what a user may do.", a, NULL, "The user was not changed");
        }
    }
    r = row(u, "Add a user", "Everybody has their own files, settings and programs");
    if (ui_button(u, R(r.x + r.w - 92, r.y + 12, 92, 30), "Add…")) sheet_start(S_NEW);
    return y;
}
/* Wi-Fi: the networks, and a sheet for the password of a new one */
static struct wifiview air;
static struct { bool open, other, first, trying, answering; char ssid[33], pw[72], say[96]; int security; struct port p; } join;
static void join_open(const char *ssid, int security) {
    memset(&join, 0, sizeof join);
    join.open = join.first = true;
    join.other = !ssid;
    if (ssid) strlcpy(join.ssid, ssid, sizeof join.ssid);
    join.security = security;
}
static void join_ask(void) {
    int e = wifi_ask(WIFID_JOIN, join.ssid, *join.pw ? WIFI_WPA2 : join.security, *join.pw ? join.pw : NULL, &join.p);
    join.trying = join.answering = !e;
    strlcpy(join.say, e == -EINVAL ? "A password has at least 8 characters." : e ? error_text(e) : "", sizeof join.say);
}
static void join_poll(void) {
    struct wifiresult r;
    int e;
    if (!join.answering || (e = wifi_answer(&join.p, 0, &r)) == -ETIMEDOUT) return;
    close(join.p.fd);
    join.trying = join.answering = false;
    if (r.why == WIFI_PASSWORD) { memset(join.pw, 0, sizeof join.pw); join.first = !join.other; } /* it cannot be seen, so it is typed again */
    wifi_look(&air, true);
    app_redraw();
    if (!e && !r.error) { join.open = false; memset(join.pw, 0, sizeof join.pw); return; }
    if (r.why == WIFI_UNSUPPORTED && join.other && !*join.pw) strlcpy(join.say, "This network needs a password.", sizeof join.say);
    else strlcpy(join.say, r.error == -ECANCELED ? "It was cancelled." : r.why ? wifi_error(r.why) : error_text(e ? e : r.error), sizeof join.say);
    if (!join.open) { char t[64]; wifi_name(t, join.ssid); notify(t, join.say); }
}
static void join_sheet(struct ui *u) {
    char name[64], t[100];
    struct rect r = ui_sheet(u, 420, 118 + (join.other ? 84 : 42) + 22);
    int x = r.x + 126, w = r.w - 126 - 22, y = r.y + 54, by = r.y + r.h - 48;
    bool ok = false, done = false, ready = join.other ? *join.ssid && (!*join.pw || strlen(join.pw) >= 8) : strlen(join.pw) >= 8;
    wifi_name(name, join.ssid);
    if (join.other) strlcpy(t, "Join Another Network", sizeof t); else snprintf(t, sizeof t, "Password for “%s”", name);
    g_text_fit(&u->c, F_BOLD, R(r.x + 22, r.y + 16, r.w - 44, 24), t, T.text, -1);
    if (join.other) {
        g_text_fit(&u->c, F_UI, R(r.x + 12, y, 102, 32), "Name", T.text, 1);
        ok |= ui_field(u, R(x, y, w, 32), join.ssid, sizeof join.ssid, "") == 2;
        y += 42;
    }
    g_text_fit(&u->c, F_UI, R(r.x + 12, y, 102, 32), "Password", T.text, 1);
    ok |= ui_secret(u, R(x, y, w, 32), join.pw, sizeof join.pw, join.other ? "Empty: no password" : "") == 2;
    y += 42;
    if (join.first) { if (join.other) ui_focus(u, join.ssid); else u->focus = (u64)join.pw; join.first = false; }
    if (join.trying) g_text_fit(&u->c, F_SMALL, R(r.x + 22, y, r.w - 44, 18), "Connecting…", T.muted, -1);
    else if (*join.say) g_text_fit(&u->c, F_SMALL, R(r.x + 22, y, r.w - 44, 18), join.say, T.danger, -1);
    ok |= ui_button2(u, R(r.x + r.w - 122, by, 100, 32), "Join", BTN_PRIMARY, ready && !join.trying);
    if (ui_button(u, R(r.x + r.w - 232, by, 100, 32), "Cancel") || u->key == KEY_ESC) done = true;
    if (ok && ready && !join.trying) { join_ask(); u->again = true; }
    if (done && join.answering) { close(join.p.fd); join.answering = false; wifi_ask(WIFID_LEAVE, NULL, 0, NULL, NULL); wifi_ask(WIFID_ON, NULL, 0, NULL, NULL); } /* back to the one before */
    ui_sheet_end(u, done);
    if (done) { join.open = false; memset(join.pw, 0, sizeof join.pw); }
}
static void join_known(const char *ssid, int security) { /* without a question */
    memset(&join, 0, sizeof join);
    strlcpy(join.ssid, ssid, sizeof join.ssid);
    join.security = security;
    join_ask();
}
static int wifi_part(struct ui *u, int y) {
    static u64 looked;
    char t[64], n[96];
    const struct wifistate *s = &air.s;
    bool on = s->state != WIFI_OFF || s->why == WIFI_BROKEN, was;
    if (!looked || u->now - looked > 20000) { looked = u->now; wifi_look(&air, true); }
    wifi_name(t, s->ssid);
    if (s->state == WIFI_JOINED) snprintf(n, sizeof n, "Connected to “%s”%s", t, net.wireless && !net.configured ? ", waiting for an address" : "");
    else if (s->state == WIFI_JOINING) snprintf(n, sizeof n, "Connecting to “%s”…", t);
    else strlcpy(n, s->why ? wifi_error((int)s->why) : on ? "Not connected" : "Off", sizeof n);
    card(u, &y, 64);
    icon_draw(&u->c, s->state == WIFI_OFF ? "tile:wifi.off:7C818C" : "tile:wifi:2A8CFF", (float)X + 16, (float)y - 86 + 15, 34);
    g_text(&u->c, F_MED, X + 62, y - 86 + 15, "Wi-Fi", T.text);
    g_text_fit(&u->c, F_SMALL, R(X + 62, y - 86 + 33, W - 140, 18), n, T.muted, -1);
    was = on;
    if (s->why == WIFI_SWITCH) on = false;
    if (ui_switch(u, R(X + W - 76, y - 86, 60, 64), &on) && s->why != WIFI_SWITCH && on != was) { wifi_ask(on ? WIFID_ON : WIFID_OFF, NULL, 0, NULL, NULL); looked = 0; u->again = true; }
    if (s->state == WIFI_OFF) return y;
    heading(u, &y, "Networks");
    card(u, &y, (air.n + 1) * 44);
    for (int i = 0; i < air.n; i++) {
        const struct wifinet *w = &air.net[i];
        struct rect all = R(X + 4, K.y + 2, W - 8, 40), r;
        bool known = wifi_known(&air, w->ssid), possible = w->security <= WIFI_WPA2, used = w->used && s->state == WIFI_JOINED;
        if (ui_hover(u, all)) g_round(&u->c, all, 10, T.card);
        r = row(u, "", NULL);
        int e = r.x + r.w;
        wifi_name(t, w->ssid);
        if (used) sym_draw(&u->c, "check", (float)X + 22, (float)r.y + 22, 15, T.accent);
        sym_draw(&u->c, wifi_symbol(w->signal), (float)e - 10, (float)r.y + 21, 17, possible ? T.text : T.faint);
        if (w->security) sym_draw(&u->c, "lock", (float)e - 34, (float)r.y + 21, 14, T.muted);
        g_text_fit(&u->c, F_UI, R(X + 38, r.y, W - 250, 44), t, possible ? T.text : T.muted, -1);
        const char *forget = used || known ? "Forget" : NULL;
        if (forget && ui_button(u, R(e - 122, r.y + 7, 70, 30), forget)) { wifi_ask(WIFID_FORGET, w->ssid, 0, NULL, NULL); looked = 0; u->again = true; }
        else if (!possible) g_text_fit(&u->c, F_SMALL, R(e - 250, r.y, 198, 44), "Protection not supported", T.muted, 1);
        else if (ui_click(u, forget ? R(all.x, all.y, e - 130 - all.x, all.h) : all) && !used) { if (known || !w->security) join_known(w->ssid, w->security); else join_open(w->ssid, w->security); }
    }
    struct rect r = row(u, air.n ? "Another network" : s->scanning ? "Searching…" : "No network was found", NULL);
    if (ui_button(u, R(r.x + r.w - 92, r.y + 7, 92, 30), "Join…")) join_open(NULL, 0);
    int far = 0;
    for (int i = 0; i < air.nknown; i++) { bool here = false; for (int k = 0; k < air.n; k++) here |= !strcmp(air.net[k].ssid, air.known[i]); if (!here) far++; }
    if (!far) return y;
    heading(u, &y, "Remembered");
    card(u, &y, far * 44);
    for (int i = 0; i < air.nknown; i++) {
        bool here = false;
        for (int k = 0; k < air.n; k++) here |= !strcmp(air.net[k].ssid, air.known[i]);
        if (here) continue;
        wifi_name(t, air.known[i]);
        r = row(u, t, NULL);
        if (ui_button(u, R(r.x + r.w - 70, r.y + 7, 70, 30), "Forget")) { wifi_ask(WIFID_FORGET, air.known[i], 0, NULL, NULL); looked = 0; u->again = true; }
    }
    return y;
}
static int network_page(struct ui *u, int y) {
    char a[64], b[24];
    bool on = !no_net && net.configured;
    if (air.there) {
        y = wifi_part(u, y);
        if (net.wireless && !on) return y;
        if (net.wireless) goto address;
    }
    card(u, &y, 64);
    icon_draw(&u->c, on ? "tile:network:2A8CFF" : "tile:network.off:7C818C", (float)X + 16, (float)y - 86 + 15, 34);
    g_text(&u->c, F_MED, X + 62, y - 86 + 15, "Wired Connection", T.text);
    snprintf(a, sizeof a, "Connected at %u Mbit/s%s", net.speed, net.full_duplex ? "" : ", half duplex");
    g_text(&u->c, F_SMALL, X + 62, y - 86 + 34, no_net ? (safe ? "Not available after a safe start" : dead_net ? "The network adapter does not respond" : other_net ? "The network adapter of this computer is not supported yet" : "No network adapter was found") : !net.up ? "The cable is unplugged" : on ? a : "Waiting for an address", T.muted);
    if (!no_net) g_disc(&u->c, (float)(X + W) - 26, (float)y - 86 + 32, 5, on ? T.good : T.faint);
    if (no_net) return y;
address:
    heading(u, &y, "Address");
    card(u, &y, 4 * 44);
    ip_str(a, net.ip); fact(u, "IP address", on ? a : "–");
    ip_str(a, net.mask); fact(u, "Subnet mask", on ? a : "–");
    ip_str(a, net.gateway); fact(u, "Router", on ? a : "–");
    ip_str(a, net.dns); fact(u, "DNS server", on ? a : "–");
    heading(u, &y, "Hardware");
    card(u, &y, 4 * 44);
    snprintf(a, sizeof a, "%s, driver %s", net.name, net.driver); fact(u, "Adapter", a);
    snprintf(a, sizeof a, "%02x:%02x:%02x:%02x:%02x:%02x", net.mac[0], net.mac[1], net.mac[2], net.mac[3], net.mac[4], net.mac[5]); fact(u, "Hardware address", a);
    format_size(b, sizeof b, net.rx_bytes); snprintf(a, sizeof a, "%s in %lu packets", b, (unsigned long)net.rx_packets); fact(u, "Received", a);
    format_size(b, sizeof b, net.tx_bytes); snprintf(a, sizeof a, "%s in %lu packets", b, (unsigned long)net.tx_packets); fact(u, "Sent", a);
    return y;
}
static int sound_page(struct ui *u, int y) {
    static bool effects, loaded;
    if (!loaded) { loaded = true; effects = get_int("sounds", 1); }
    if (!snd.present) { card(u, &y, 44); fact(u, "Output", safe ? "Not available after a safe start" : "No sound device was found"); return y; }
    static int v;
    static bool sliding;
    heading(u, &y, "Output");
    card(u, &y, 3 * 44);
    fact(u, "Device", snd.device);
    if (!sliding) v = (int)snd.volume;
    if (slider(u, "Volume", "speaker.1", "speaker.3", &v, 100)) { sliding = true; SC(audio, AUDIO_VOLUME, v); if (snd.muted) SC(audio, AUDIO_MUTE, 0); }
    if (sliding && !u->down) { sliding = false; config_set("volume", (char[4]){(char)('0' + v / 100), (char)('0' + v / 10 % 10), (char)('0' + v % 10), 0}); desktop_send(GUI_RELOAD, 0, 0, 0); sound_play(SND_POP); }
    bool m = snd.muted;
    if (toggle(u, "Mute", NULL, &m)) SC(audio, AUDIO_MUTE, m);
    SC(audio, AUDIO_INFO, &snd);
    heading(u, &y, "Sounds");
    card(u, &y, 54 + 44);
    if (toggle(u, "Play interface sounds", "For notifications, the volume and emptying the Trash", &effects)) { apply_int("sounds", effects); if (effects) sound_play(SND_POP); }
    struct rect r = row(u, "Test the output", NULL);
    if (ui_button(u, R(r.x + r.w - 90, r.y + 7, 90, 30), "Play")) sound_play(SND_TEST);
    return y;
}
static int display_page(struct ui *u, int y) {
    static const int m[][2] = {{1024, 768}, {1280, 720}, {1280, 800}, {1360, 768}, {1440, 900}, {1600, 900}, {1680, 1050}, {1920, 1080}, {2560, 1440}};
    static int light, loaded;
    static bool night;
    char t[32], r[32];
    if (!loaded) { loaded = 1; light = get_int("brightness", 100) - 20; night = get_int("night", 0); }
    heading(u, &y, "Picture");
    card(u, &y, 44 + 54);
    if (slider(u, "Brightness", "sun", "sun", &light, 80)) apply_soon("brightness", light + 20);
    if (toggle(u, "Night Light", "Warmer colours that are easier on the eyes in the evening", &night)) apply_int("night", night);
    heading(u, &y, "Resolution");
    if (!hw.can_modeset) {
        card(u, &y, 54);
        struct rect q = row(u, "Set by the computer", "The firmware has chosen it when the computer was started");
        snprintf(r, sizeof r, "%u × %u", hw.width, hw.height);
        g_text_fit(&u->c, F_UI, q, r, T.muted, 1);
        g_text_fit(&u->c, F_SMALL, R(X + 4, y - 14, W - 8, 18), gpu, T.muted, -1);
        return y + 10;
    }
    card(u, &y, (int)ARRAY_LEN(m) * 44);
    snprintf(r, sizeof r, "%ux%u", hw.width, hw.height);
    for (int i = 0; i < (int)ARRAY_LEN(m); i++) {
        char show[32];
        snprintf(t, sizeof t, "%dx%d", m[i][0], m[i][1]);
        snprintf(show, sizeof show, "%d × %d", m[i][0], m[i][1]);
        if (choice(u, show, m[i][0] == 1440 ? "Default" : NULL, !strcmp(t, r))) { config_set("resolution", t); desktop_send(GUI_MODE, m[i][0], m[i][1], 0); hw.width = (u32)m[i][0]; hw.height = (u32)m[i][1]; } /* shown at once; the next look at the hardware corrects it if need be */
    }
    g_text_fit(&u->c, F_SMALL, R(X + 4, y - 14, W - 8, 18), gpu, T.muted, -1);
    return y + 10;
}

static char wall[PATH_MAX];
static struct canvas shots[2][8];       /* small wallpapers, light and dark */
static const struct canvas *preview(int i, const char *id, int d, int w, int h) {
    struct canvas *c = &shots[d][i];
    if (c->w != w || c->h != h) { canvas_free(c); *c = canvas_new(w, h); if (c->px) wallpaper_draw(c, id, d); }
    return c;
}
static void picture(struct ui *u, struct rect r, int rad, const struct canvas *c) { if (c->px) g_over_round(&u->c, r, rad, r.x, r.y, c, R(0, 0, r.w, r.h), 255); }
static int current(void) { const char *id, *name; for (int i = 0; wallpaper_list(i, &id, &name); i++) if (!strcmp(id, wall)) return i; return 0; }
static int look_page(struct ui *u, int y) {
    static const char *const names[] = {"Light", "Dark"};
    const char *id = "flow", *n;
    int w = 172, h = 108, k = current();
    wallpaper_list(k, &id, &n);
    heading(u, &y, "Appearance");
    for (int d = 0; d < 2; d++) { /* a small desktop in each of the two */
        struct rect r = R(X + (W - 2 * w - 40) / 2 + d * (w + 40), y + 4, w, h), win = R(r.x + 44, r.y + 26, w - 62, h - 48);
        picture(u, r, 12, preview(k, id, d, w, h));
        g_fill(&u->c, R(r.x + 12, r.y + 7, 18, 3), 0xD0FFFFFF); g_fill(&u->c, R(r.x + 34, r.y + 7, 30, 3), 0x90FFFFFF); g_fill(&u->c, R(r.x + w - 34, r.y + 7, 22, 3), 0xD0FFFFFF);
        g_shadow(&u->c, win, 7, 10, 3, 90);
        g_round(&u->c, win, 7, d ? 0xFF1D1E21 : 0xFFFFFFFF);
        g_round(&u->c, R(win.x + 3, win.y + 3, 28, win.h - 6), 5, d ? 0xFF33353B : 0xFFEDF0F5);
        for (int i = 0; i < 3; i++) g_disc(&u->c, (float)win.x + 9 + (float)i * 6, (float)win.y + 9, 2, (u32[]){0xFFFF5F57, 0xFFFEBC2E, 0xFF28C840}[i]);
        for (int i = 0; i < 3; i++) g_round(&u->c, R(win.x + 38, win.y + 11 + i * 9, win.w - 48 - i * 9, 4), 2, i ? (d ? 0x40FFFFFF : 0x24000000) : T.accent);
        g_round(&u->c, R(r.x + w / 2 - 34, r.y + h - 15, 68, 10), 5, d ? 0x90303540 : 0x90FFFFFF);
        if (T.dark == d) for (int i = 2; i < 5; i++) g_round_border(&u->c, r_inset(r, -i), 12 + i, T.accent);
        g_text_fit(&u->c, T.dark == d ? F_MED : F_UI, R(r.x, r.y + h + 8, w, 20), names[d], T.text, 0);
        if (ui_click(u, R(r.x, r.y, w, h + 28)) && T.dark != d) apply("theme", d ? "dark" : "light");
    }
    y += h + 54;
    card(u, &y, 44);
    struct rect r = row(u, "Accent colour", NULL);
    for (int n_ = 0; theme_accent(n_, NULL); n_++) {
        const char *name;
        u32 c = theme_accent(n_, &name);
        struct rect b = R(r.x + r.w - (7 - n_) * 32 + 6, r.y + 6, 32, 32);
        bool on = T.accent == c;
        g_disc(&u->c, (float)b.x + 16, (float)b.y + 16, 10, c);
        if (on) g_disc(&u->c, (float)b.x + 16, (float)b.y + 16, 4, 0xFFFFFFFF);
        else if (ui_hover(u, b)) g_ring(&u->c, (float)b.x + 16, (float)b.y + 16, 13, 1.5f, T.faint);
        if (on) g_text_fit(&u->c, F_UI, R(r.x, r.y, r.w - 7 * 32 - 4, 44), name, T.muted, 1);
        if (g_readout) { char s[40]; snprintf(s, sizeof s, ":accent %s", name); g_note(&u->c, b, s, -1); }
        if (ui_click(u, b)) apply_int("accent", n_);
    }
    return y;
}
static bool choosing;
static int wallpaper_page(struct ui *u, int y) {
    const char *id, *name;
    int cols = W >= 560 ? 3 : 2, w = (W - (cols - 1) * 16) / cols, h = w * 10 / 16, i = 0;
    heading(u, &y, "Made for Xevyron OS");
    for (; wallpaper_list(i, &id, &name); i++) {
        struct rect r = R(X + i % cols * (w + 16), y + i / cols * (h + 38), w, h);
        bool on = !strcmp(wall, id) || (!*wall && !i);
        picture(u, r, 14, preview(i, id, T.dark, w, h));
        if (on) for (int k = 2; k < 5; k++) g_round_border(&u->c, r_inset(r, -k), 14 + k, T.accent);
        g_text_fit(&u->c, on ? F_MED : F_UI, R(r.x, r.y + h + 7, w, 20), name, T.text, 0);
        if (ui_click(u, r) && !on) { strlcpy(wall, id, sizeof wall); apply("wallpaper", id); }
    }
    y += (i + cols - 1) / cols * (h + 38) + 8;
    heading(u, &y, "Your Pictures");
    card(u, &y, 54);
    struct rect r = row(u, wall[0] == '/' ? path_base(wall) : "Use a picture of your own", wall[0] == '/' ? "This picture is shown on the desktop" : "PNG, JPEG and BMP, for example a photo or a screenshot");
    if (ui_button(u, R(r.x + r.w - 92, r.y + 12, 92, 30), "Choose…")) choosing = true;
    return y;
}
static int dock_page(struct ui *u, int y) {
    static int size;
    static bool zoom, widgets, dnd, loaded;
    if (!loaded) { loaded = true; size = get_int("docksize", 54) - 36; zoom = get_int("dockzoom", 1); widgets = get_int("widgets", 1); dnd = get_int("dnd", 0); }
    heading(u, &y, "Dock");
    card(u, &y, 44 + 54 + 54);
    if (slider(u, "Size", "minus", "plus", &size, 36)) apply_soon("docksize", size + 36);
    if (toggle(u, "Magnification", "Icons grow under the pointer", &zoom)) apply_int("dockzoom", zoom);
    struct rect r = row(u, "Applications in the Dock", "Right-click an icon in the Dock to keep or remove it");
    if (ui_button(u, R(r.x + r.w - 80, r.y + 12, 80, 30), "Reset")) apply("dock", "terminal,editor,browser,paint,calculator,monitor,settings");
    heading(u, &y, "Desktop");
    card(u, &y, 54);
    if (toggle(u, "Widgets", "Clock, calendar and system load on the desktop", &widgets)) apply_int("widgets", widgets);
    heading(u, &y, "Notifications");
    card(u, &y, 54);
    if (toggle(u, "Do Not Disturb", "Notifications are collected silently, a click on the clock shows them", &dnd)) apply_int("dnd", dnd);
    return y;
}
static int keyboard_page(struct ui *u, int y) {
    static const char *const maps[] = {"English (US)", "German"};
    static const char *const k[][2] = {
        {"Apps overlay and search", "Super or Ctrl+Space"}, {"Switch between applications", "Alt+Tab"}, {"Close the window", "Ctrl+W or Alt+F4"}, {"Tile to the left or right", "Super+Left, Super+Right"},
        {"Fill the screen, restore", "Super+Up, Super+Down"}, {"Show the desktop", "Super+D"}, {"New Finder window", "Super+E"}, {"New Terminal window", "Super+T"}, {"Take a screenshot", "Super+S"},
    };
    static int map = -1;
    static char test[128];
    if (map < 0) { char v[8]; map = config_get("keymap", v, sizeof v) && !strcmp(v, "de"); }
    static const int speed[] = {25, 40, 60, 80, 100, 135, 180, 240, 320};
    static int step = -1;
    if (step < 0) { int now = get_int("mousespeed", 100); for (step = 0; step < (int)ARRAY_LEN(speed) - 1 && speed[step] < now; step++); }
    heading(u, &y, "Mouse");
    card(u, &y, 44);
    int was = step;
    slider(u, "Pointer speed", "minus", "plus", &step, (int)ARRAY_LEN(speed) - 1);
    if (step != was) apply_int("mousespeed", speed[step]);
    heading(u, &y, "Keyboard");
    card(u, &y, 2 * 44 + 6);
    struct rect r = row(u, "Layout", NULL);
    if (ui_segmented(u, R(r.x + r.w - 230, r.y + 7, 230, 30), maps, 2, &map)) { SC(keymap, map ? KEYMAP_DE : KEYMAP_US); config_set("keymap", map ? "de" : "us"); }
    r = row(u, "Try it", NULL);
    ui_field(u, R(r.x + r.w - 230, r.y + 8, 230, 30), test, sizeof test, "Type here");
    heading(u, &y, "Shortcuts");
    card(u, &y, (int)ARRAY_LEN(k) * 44);
    for (int i = 0; i < (int)ARRAY_LEN(k); i++) fact(u, k[i][0], k[i][1]);
    return y;
}
static int time_page(struct ui *u, int y) {
    static const struct { const char *city, *area, *value; } z[] = {
        {"Los Angeles", "Pacific Time", "PST"}, {"Denver", "Mountain Time", "MST"}, {"Chicago", "Central Time", "CST"}, {"New York", "Eastern Time", "EST"}, {"Coordinated Universal Time", "UTC", "0"}, {"London", "United Kingdom", "GMT"},
        {"Berlin", "Central Europe", "CET"}, {"Athens", "Eastern Europe", "EET"}, {"Dubai", "Gulf Time", "240"}, {"Mumbai", "India", "330"}, {"Singapore", "Singapore Time", "480"}, {"Tokyo", "Japan", "540"},
    };
    static const char *const day[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"}, *const mon[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    struct date m;
    char t[64], v[16] = "0";
    int o = timezone_offset() / 60;
    time_split(time_now() + timezone_offset(), &m);
    snprintf(t, sizeof t, "%02d:%02d:%02d", m.hour, m.min, m.sec);
    g_text_fit(&u->c, FT(LIGHT, 640), R(X, y - 6, W, 76), t, T.text, 0);
    snprintf(t, sizeof t, "%s, %d %s %d", day[m.wday % 7], m.day, mon[CLAMP(m.mon, 1, 12) - 1], m.year);
    g_text_fit(&u->c, F_TITLE, R(X, y + 74, W, 24), t, T.muted, 0);
    y += 124;
    config_get("timezone", v, sizeof v);
    heading(u, &y, "Time Zone");
    card(u, &y, (int)ARRAY_LEN(z) * 44);
    for (int i = 0; i < (int)ARRAY_LEN(z); i++) if (choice(u, z[i].city, z[i].area, !strcmp(v, z[i].value))) system_set("timezone", z[i].value);
    snprintf(t, sizeof t, "%s%d:%02d from UTC now. Summer time is applied automatically.", o < 0 ? "−" : "+", ABS(o) / 60, ABS(o) % 60);
    g_text_fit(&u->c, F_SMALL, R(X + 4, y - 14, W - 8, 18), t, T.muted, -1);
    y += 18;
    heading(u, &y, "Clock");
    card(u, &y, 54);
    bool local = config_get("clock", t, sizeof t) && !strcmp(t, "local");
    if (toggle(u, "The computer keeps local time", "As Windows does. Turn this on if the time is wrong by your time zone", &local)) system_set("clock", local ? "local" : "utc");
    return y;
}

/* Storage: the sizes are added up by a second thread. */
enum { S_SYSTEM, S_APPS, S_DOCS, S_PICS, S_OTHER, S_TRASH, S_COUNT };
static struct { struct thread t; volatile u64 size[S_COUNT]; volatile bool done; bool started; } sizes;
static void add_up(const char *p, int k) {
    struct dirent *ls;
    int n = dir_list(p, &ls, true);
    char q[PATH_MAX];
    for (int i = 0; i < n; i++) {
        path_join(q, sizeof q, p, ls[i].name);
        if (ls[i].type != FT_DIR) sizes.size[k] += (ls[i].size + vol.block_size - 1) / vol.block_size * vol.block_size;
        else add_up(q, !strcmp(q, "/home/Documents") ? S_DOCS : !strcmp(q, "/home/Pictures") ? S_PICS : !strcmp(q, TRASH) ? S_TRASH : k);
    }
    if (n >= 0) free(ls);
}
static void count_all(void *arg) { (void)arg; add_up("/apps", S_APPS); add_up("/home", S_OTHER); sizes.done = true; }
static int storage_page(struct ui *u, int y) {
    static const struct { const char *name; u32 light, dark; } part[S_COUNT] = {{"System", 0xFF257DE0, 0xFF338CED}, {"Applications", 0xFFF47230, 0xFFE76624}, {"Documents", 0xFF00B894, 0xFF00A888}, {"Pictures", 0xFFF2A600, 0xFFD28E05}, {"Other files", 0xFFEE7FAC, 0xFFE24D8B}, {"Trash", 0xFF008A17, 0xFF0AAC23}};
    char a[24], b[24], t[120];
    u64 total = vol.blocks * vol.block_size, used = total - vol.free_blocks * vol.block_size, sum = 0;
    if (!sizes.started) { sizes.started = true; if (thread_start(&sizes.t, count_all, NULL) < 0) sizes.done = true; }
    if (!sizes.done) u->moving = true;
    for (int i = 1; i < S_COUNT; i++) sum += sizes.size[i];
    sizes.size[S_SYSTEM] = used > sum ? used - sum : 0; /* everything else: kernel, commands, tables of the file system */
    card(u, &y, 90);
    struct rect r = R(X + 16, y - 112 + 14, W - 32, 0), bar = R(r.x, r.y + 38, r.w, 24);
    icon_draw(&u->c, "drive", (float)r.x, (float)r.y - 4, 32);
    g_text_fit(&u->c, F_BOLD, R(r.x + 42, r.y - 2, 200, 28), "Xevyron OS", T.text, -1);
    format_size(a, sizeof a, used); format_size(b, sizeof b, total);
    snprintf(t, sizeof t, "%s of %s used", a, b);
    g_text_fit(&u->c, F_UI, R(r.x + 200, r.y - 2, r.w - 200, 28), t, T.muted, 1);
    g_round(&u->c, bar, 6, T.fill);
    int x = bar.x;
    for (int i = 0; i < S_COUNT; i++) {
        int w = sizes.size[i] ? MAX(5, (int)((u64)bar.w * sizes.size[i] / MAX(total, 1ul))) : 0;
        if (!w) continue;
        g_round(&u->c, R(x, bar.y, w, bar.h), MIN(4, w / 2), T.dark ? part[i].dark : part[i].light);
        x += w + 2;
    }
    format_size(a, sizeof a, total - used);
    snprintf(t, sizeof t, "%s available", a);
    if (bar.x + bar.w - x > text_w(F_SMALL, t) + 20) g_text_fit(&u->c, F_SMALL, R(x, bar.y, bar.x + bar.w - x - 10, bar.h), t, T.muted, 1);
    if (hw.live) {
        card(u, &y, 54);
        struct rect q = row(u, "Install Xevyron OS on a drive", "Files and settings then stay when the computer is switched off");
        if (ui_button(u, R(q.x + q.w - 92, q.y + 12, 92, 30), "Install…")) { char *run[] = {"/apps/installer", NULL}; admin_start("“Install to Disk” wants to write to the drives of this computer.", run, NULL); }
    }
    card(u, &y, S_COUNT * 44);
    for (int i = 0; i < S_COUNT; i++) {
        struct rect q = row(u, "", NULL);
        g_round(&u->c, R(X + 16, q.y + 16, 12, 12), 4, T.dark ? part[i].dark : part[i].light);
        g_text_fit(&u->c, F_UI, R(X + 38, q.y, 200, q.h), part[i].name, T.text, -1);
        format_size(a, sizeof a, sizes.size[i]);
        g_text_fit(&u->c, F_UI, q, sizes.done ? a : "Measuring…", T.muted, 1);
    }
    snprintf(t, sizeof t, "%s with a journal, %lu files and folders%s", vol.type, (unsigned long)(vol.inodes - vol.free_inodes), hw.live ? ", kept in memory until the computer is switched off" : "");
    g_text_fit(&u->c, F_SMALL, R(X + 4, y - 14, W - 8, 18), t, T.muted, -1);
    return y + 10;
}
static int about_page(struct ui *u, int y) {
    char a[96], b[24];
    icon_draw(&u->c, "xevyron", (float)X + (float)(W - 104) / 2, (float)y - 6, 104);
    g_text_fit(&u->c, FT(BOLD, 280), R(X, y + 102, W, 36), "Xevyron OS", T.text, 0);
    snprintf(a, sizeof a, "Version %s", strncmp(si.version, "Xevyron OS ", 11) ? si.version : si.version + 11);
    g_text_fit(&u->c, F_UI, R(X, y + 138, W, 20), a, T.muted, 0);
    y += 180;
    heading(u, &y, "Computer");
    int rows = 5 + (*hw.product != 0) + (*hw.firmware != 0);
    card(u, &y, rows * 44);
    if (*hw.product) { snprintf(a, sizeof a, "%s%s%s", hw.maker, *hw.maker ? ", " : "", hw.product); fact(u, "Model", a); }
    fact(u, "Processor", si.cpu);
    snprintf(a, sizeof a, "%u.%02u GHz, %u %s", hw.cpu_mhz / 1000, hw.cpu_mhz % 1000 / 10, hw.cpus, hw.cpus == 1 ? "processor" : "processors"); fact(u, "Speed", a);
    format_size(a, sizeof a, si.mem_total); fact(u, "Memory", a);
    fact(u, "Graphics", gpu);
    format_size(b, sizeof b, vol.blocks * vol.block_size); snprintf(a, sizeof a, "%s%s, %s", hw.live ? "In memory, " : "", b, vol.type); fact(u, "Startup disk", a);
    if (*hw.firmware) fact(u, "Firmware", hw.firmware);
    heading(u, &y, "Software");
    card(u, &y, 3 * 44);
    fact(u, "Kernel", "xevyron, x86_64, written for Xevyron OS");
    fact(u, "Interface fonts", "Aileron (CC0), JetBrains Mono (OFL 1.1)");
    u64 t = si.uptime_ns / 1000000000;
    snprintf(a, sizeof a, "%lu:%02lu:%02lu", (unsigned long)(t / 3600), (unsigned long)(t / 60 % 60), (unsigned long)(t % 60)); fact(u, "Running for", a);
    return y;
}

static struct appinfo added[MAX_APPS];
static int nadded;
static u32 apps_seen = ~0u;
#define PACKAGES "/sys/packages"               /* those that come with the system, not installed yet */
static struct { struct appinfo a; char file[96]; int state; } ready[8]; /* state 0: not installed, 1: another version is, 2: this one */
static int nready;
static int removing = -1;
static void apps_look(void) {
    u32 g = apps_generation();
    if (g == apps_seen) return;
    apps_seen = g;
    nadded = apps_load(added, MAX_APPS);
    struct dirent *l;
    int n = dir_list(PACKAGES, &l, false);
    nready = 0;
    for (int i = 0; i < n && nready < (int)ARRAY_LEN(ready); i++) {
        snprintf(ready[nready].file, sizeof ready->file, PACKAGES "/%s", l[i].name);
        if (!xapp_file(l[i].name) || !xapp_peek(ready[nready].file, &ready[nready].a)) continue;
        ready[nready].state = 0;
        for (int k = 0; k < nadded; k++) if (!strcmp(added[k].id, ready[nready].a.id)) ready[nready].state = strcmp(added[k].version, ready[nready].a.version) ? 1 : 2;
        nready++;
    }
    if (n >= 0) free(l);
    if (removing >= nadded) removing = -1;
}
static void remove_sheet(struct ui *u) {
    static const char *const b[] = {"Remove", "Cancel"};
    char t[200];
    const struct appinfo *a = &added[removing];
    bool everybody = !strncmp(a->dir, "/apps", 5);
    snprintf(t, sizeof t, everybody ? "It will be gone for all users of this computer. What it has stored for them stays." : "What it has stored in its own folder will be deleted too.");
    char q[80];
    snprintf(q, sizeof q, "Remove “%s”?", a->name);
    int k = ui_dialog(u, a->icon, q, t, b, 2);
    if (k < 0) return;
    if (!k && everybody) { char *v[] = {"/bin/xpkg", "remove", (char *)(u64)a->id, NULL}; ask_admin("“System Settings” wants to remove an application for all users.", v, NULL, "The application was not removed"); }
    else if (!k) { int e = app_remove(a, true); if (e) notify("The application was not removed", error_text(e)); }
    removing = -1;
    apps_seen = ~0u;
}
static int apps_page(struct ui *u, int y) {
    int own = 0;
    apps_look();
    heading(u, &y, "Added Applications");
    for (int i = 0; i < nadded; i++) {
        const struct appinfo *a = &added[i];
        const char *text;
        char t[120];
        u32 d, no;
        int k = 0;
        if (!*a->id) continue;
        own++;
        for (int p = 0; app_permission_text(p, &d); p++) k += !(a->deny & d);
        no = k ? app_refused(a->id) : 0;
        card(u, &y, 62 + k * 44);
        icon_draw(&u->c, a->icon, (float)X + 14, (float)K.y + 11, 40);
        snprintf(t, sizeof t, "Version %s%s%s, for %s", a->version, *a->author ? " by " : "", a->author, strncmp(a->dir, "/apps", 5) ? "you" : "all users");
        g_text_fit(&u->c, F_BOLD, R(X + 66, K.y + 12, W - 190, 20), a->name, T.text, -1);
        g_text_fit(&u->c, F_SMALL, R(X + 66, K.y + 32, W - 190, 17), t, T.muted, -1);
        if (ui_button(u, R(X + W - 108, K.y + 16, 92, 30), "Remove…")) removing = i;
        K.y += 62; K.first = false;
        for (int p = 0; (text = app_permission_text(p, &d)); p++) {
            if (a->deny & d) continue;
            bool may = !(no & d);
            if (toggle(u, text, NULL, &may)) { int e = app_refuse(a->id, may ? no & ~d : no | d); if (e) notify("The setting was not saved", error_text(e)); }
        }
    }
    if (!own) { card(u, &y, 62); row(u, "None yet", "Open a package (.xvapp) in the Finder to add an application"); }
    else { g_text_fit(&u->c, F_SMALL, R(X + 4, y - 14, W - 8, 17), "What is switched off here counts from the next start of the application.", T.muted, -1); y += 14; }
    if (nready) {
        heading(u, &y, "Ready to Install");
        card(u, &y, nready * 62);
        for (int i = 0; i < nready; i++) {
            const struct appinfo *a = &ready[i].a;
            if (!K.first) g_fill(&u->c, R(X + 16, K.y, W - 32, 1), T.line);
            K.first = false;
            icon_draw(&u->c, !strncmp(a->look, "tile:", 5) ? a->look : "tile:package:B07B45", (float)X + 14, (float)K.y + 11, 40);
            g_text_fit(&u->c, F_BOLD, R(X + 66, K.y + 12, W - 190, 20), a->name, T.text, -1);
            g_text_fit(&u->c, F_SMALL, R(X + 66, K.y + 32, W - 190, 17), a->desc, T.muted, -1);
            if (ready[i].state == 2) g_text_fit(&u->c, F_UI, R(X + W - 124, K.y, 108, 62), "Installed", T.muted, 1);
            else if (ui_button(u, R(X + W - 108, K.y + 16, 92, 30), ready[i].state ? "Update…" : "Install…")) { char *v[] = {ready[i].file, NULL}; app_start("/apps/package", v); }
            K.y += 62;
        }
    }
    heading(u, &y, "Part of Xevyron OS");
    card(u, &y, (nadded - own) * 44);
    for (int i = 0; i < nadded; i++) {
        if (*added[i].id) continue;
        if (!K.first) g_fill(&u->c, R(X + 16, K.y, W - 32, 1), T.line);
        K.first = false;
        icon_draw(&u->c, added[i].icon, (float)X + 14, (float)K.y + 8, 28);
        g_text_fit(&u->c, F_UI, R(X + 54, K.y, 170, 44), added[i].name, T.text, -1);
        g_text_fit(&u->c, F_SMALL, R(X + 230, K.y, W - 246, 44), added[i].desc, T.muted, 1);
        K.y += 44;
    }
    return y;
}

/* ---- window ---- */
static void refresh(void) {
    no_net = SC(netinfo, &net) != 0;
    sysinfo(&si);
    SC(hwinfo, &hw);
    SC(statfs, "/", &vol);
    SC(audio, AUDIO_INFO, &snd);
}
static void go(int p) { if (p != page) { page = p; off = 0; height = 0; refresh(); } }
static void frame(struct ui *u) {
    static int (*const draw[PAGES])(struct ui *, int) = {user_page, network_page, sound_page, display_page, look_page, wallpaper_page, dock_page, apps_page, keyboard_page, time_page, storage_page, about_page};
    char k[16];
    ui_menu(u, "File");
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    ui_edit_menu(u);
    ui_menu(u, "View");
    for (int i = 0; i < PAGES; i++) { if (page_list[i].gap) ui_separator(u); snprintf(k, sizeof k, "Ctrl+%d", i + 1); if (ui_command(u, page_list[i].name, i < 9 ? k : NULL, page == i ? CMD_ON : 0)) go(i); }

    struct rect v = R(LEFT, TOOL_H, u->w - LEFT, u->h - TOOL_H), old = u->c.clip;
    W = MIN(v.w - 48, 620);
    X = v.x + (v.w - W) / 2 - 2;
    if (u->mx < LEFT) { int w = u->wheel; u->wheel = 0; ui_scroll(u, v, height, &off); u->wheel = w; }
    else { bool over = u->active; int w = u->wheel; if (over) u->wheel = 0; ui_scroll(u, v, height, &off); u->wheel = over ? w : 0; }
    u->c.clip = r_and(old, R(v.x, 0, v.w - 12, u->h));
    u->live = R(v.x, TOOL_H, v.w, v.h);
    int end = draw[page](u, v.y + 16 - off) + off - v.y;
    u->live = R(0, 0, u->w, u->h);
    u->c.clip = old;
    if (end != height) { height = end; u->again = true; }
    ui_toolbar(u, R(LEFT - 8, 0, u->w - LEFT + 8, TOOL_H + 6));
    g_text_fit(&u->c, F_TITLE, R(LEFT + 14, 11, u->w - LEFT - 30, 34), page_list[page].name, u->focused ? T.text : T.muted, -1);

    struct rect sb = ui_sidebar(u, SIDE);
    int y = sb.y;
    struct rect who = R(sb.x, y, sb.w, 46);
    if (page == USER) g_round(&u->c, who, 10, T.fill);
    avatar(&u->c, (float)who.x + 24, (float)who.y + 23, 16, me.full);
    g_text_fit(&u->c, F_MED, R(who.x + 48, who.y + 5, who.w - 54, 20), me.full, T.text, -1);
    g_text_fit(&u->c, F_SMALL, R(who.x + 48, who.y + 23, who.w - 54, 17), me.admin ? "Administrator" : "Standard user", T.muted, -1);
    if (ui_click(u, who)) { go(USER); u->again = true; }
    y += 58;
    for (int i = 1; i < PAGES; i++) {
        if (page_list[i].gap) y += 12;
        if (ui_side_item(u, R(sb.x, y, sb.w, 29), page_list[i].sym, page_list[i].name, page == i)) { go(i); u->again = true; }
        y += 30;
    }
    if (sheet) user_sheet(u);
    if (join.open) join_sheet(u);
    if (page == APPS && removing >= 0) remove_sheet(u);
    if (choosing) {
        static char p[PATH_MAX] = "/home/Pictures/";
        int r = ui_filedialog(u, "Choose a Picture", p, sizeof p, false);
        if (r >= 0) choosing = false;
        if (r == 1) {
            struct canvas c;
            if (!picture_small(p, 64, &c)) notify("Wallpaper", "This is not a PNG, JPEG or BMP picture.");
            else { canvas_free(&c); strlcpy(wall, p, sizeof wall); apply("wallpaper", p); }
        }
    }
    if (wait_.on && (!u->down || u->now - wait_.at > 120)) { wait_.on = false; wait_.at = u->now; apply_int(wait_.key, wait_.v); }
    if (wait_.on) u->moving = true;
}
static void tick(void) {
    static int k;
    admin_poll();
    join_poll();
    if (page == NETWORK && wifi_look(&air, false)) app_redraw();
    if (++k % 5) return;
    refresh();
    if (page == APPS && apps_generation() != apps_seen) app_redraw();
    if (page == NETWORK || page == SOUND || page == TIME || page == STORAGE || page == ABOUT || page == DISPLAY) app_redraw();
}

/* ---- widget: the connection ---- */
static u64 net_was[2];
static float net_now[2];
static void net_tick(void) {
    static u64 at;
    u64 t = clock_ms();
    no_net = SC(netinfo, &net) != 0;
    u64 v[2] = {net.rx_bytes, net.tx_bytes};
    for (int i = 0; i < 2; i++) { net_now[i] = at && t > at && v[i] >= net_was[i] ? (float)(v[i] - net_was[i]) * 1000 / (float)(t - at) : 0; net_was[i] = v[i]; }
    at = t;
    app_redraw();
}
static void net_widget(struct ui *u) {
    bool on = !no_net && net.configured;
    char a[40] = "";
    if (!net_was[0]) net_tick();
    widget_ground(u, 0);
    g_disc(&u->c, 38, 38, 19, on ? T.accent : T.fill);
    sym_draw(&u->c, net.wireless ? on ? "wifi" : "wifi.off" : on ? "network" : "network.off", 38, 38, 21, on ? T.on_accent : T.muted);
    if (on) ip_str(a, net.ip);
    g_text_fit(&u->c, F_BOLD, R(18, 64, u->w - 30, 20), on ? "Connected" : no_net ? "No adapter" : !net.up ? net.wireless ? "Not connected" : "Unplugged" : "Connecting…", T.text, -1);
    g_text_fit(&u->c, F_SMALL, R(18, 83, u->w - 30, 17), on ? a : "No address", T.muted, -1);
    for (int i = 0; i < 2 && on; i++) {
        char s[24], t[32];
        format_size(s, sizeof s, (u64)net_now[i]);
        snprintf(t, sizeof t, "%s/s", s);
        sym_draw(&u->c, i ? "arrow.up" : "download", 25, 114 + (float)i * 19, 13, T.muted);
        g_text_fit(&u->c, F_SMALL, R(38, 105 + i * 19, u->w - 50, 18), t, T.text, -1);
    }
    if (ui_click(u, R(0, 0, u->w, u->h))) widget_open("network");
}

int main(int argc, char **argv) {
    icon_picture = picture_load;
    static const struct widget widgets[] = {{"network", net_widget, net_tick, 2000}};
    int shown = widget_run(widgets, 1, argc, argv);
    if (shown >= 0) return shown;
    static struct app a = {.title = "System Settings", .icon = "settings", .w = 800, .h = 620, .min_w = 640, .min_h = 420, .frame = frame, .tick = tick, .tick_ms = 200};
    static struct pciinfo pci[64];
    int n = (int)SC(pcilist, pci, 64);
    strlcpy(gpu, "Set up by the firmware", sizeof gpu);
    for (int i = 0; i < n; i++) if (pci[i].cls == 3) { snprintf(gpu, sizeof gpu, "%s (%04x:%04x)", pci[i].vendor == 0x1234 ? "QEMU Standard VGA" : pci[i].vendor == 0x8086 ? "Intel Graphics" : pci[i].vendor == 0x10DE ? "NVIDIA Graphics" : pci[i].vendor == 0x1002 ? "AMD Graphics" : pci[i].vendor == 0x15AD ? "VMware SVGA" : "Graphics adapter", pci[i].vendor, pci[i].device); break; }
    if (!config_get("wallpaper", wall, sizeof wall)) wall[0] = 0;
    users_load();
    wifi_look(&air, true);
    if (argc > 1 && !strncmp(argv[1], "wifi:", 5)) { page = NETWORK; join_open(argv[1] + 5, WIFI_WPA2); }
    for (int i = 0; i < PAGES && argc > 1; i++) if (!strcmp(argv[1], page_list[i].arg)) page = i;
    for (int i = 0; i < n; i++) if (pci[i].cls == 2) { if (*pci[i].driver) dead_net = true; else other_net = true; }
    char *words = (char *)read_file("/dev/cmdline", NULL);
    safe = words && strstr(words, "safe");
    free(words);
    refresh();
    return app_run(&a);
}
