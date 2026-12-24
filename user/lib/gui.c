/* Client side of the window system: connection, frames, surfaces, menus. */
#include <gui.h>

static struct app *A;
static struct ui U;
static struct port P;
static int server, server_pid, win, shm_id;
static struct canvas back, surf;
static bool redraw, quitting, lost;

void read_answer(const char *text, size_t n) {
    int fd = open(READ_FILE, O_WRONLY | O_TRUNC);
    if (fd < 0) return;
    write_all(fd, text, n);
    close(fd);
}
int desktop_port(void) {
    for (int i = 0; i < 100; i++) {
        int p = port_find("desktop");
        if (p > 0) return p;
        sleep_ms(50);
    }
    return -ENOENT;
}
static void post(const struct msg *m) {
    int e;
    for (int i = 0; i < 1000 && (e = port_send(server, m)) == -EAGAIN; i++) sleep_ms(2);
    if (e) lost = true;
}
static void post_ints(int type, int a, int b, int c, int d) {
    struct msg m = {.type = (u32)type};
    m.d[0] = win; m.d[1] = a; m.d[2] = b; m.d[3] = c; m.d[4] = d;
    post(&m);
}
void desktop_send(int type, int a, int b, int c) {
    struct msg m = {.type = (u32)type};
    m.d[0] = a; m.d[1] = b; m.d[2] = c;
    int p = port_find("desktop");
    if (p > 0) port_send(p, &m);
}
static void post_text(int type, const char *s) {
    struct msg m = {.type = (u32)type};
    m.d[0] = win;
    size_t n = strnlen(s, 51);
    while (n && ((u8)s[n] & 0xC0) == 0x80) n--; /* do not cut a character in half */
    memcpy(m.s + 4, s, n);
    post(&m);
}
static void post_long(int type, int info, const char *s, size_t n) { /* 48 bytes at a time, d[1] bit 8 marks the last part */
    size_t i = 0;
    do {
        struct msg m = {.type = (u32)type};
        size_t k = MIN(n - i, 48ul);
        memcpy(m.s + 8, s + i, k);
        i += k;
        m.d[0] = win; m.d[1] = info | (i >= n) << 8;
        post(&m);
    } while (i < n);
}
void app_title(const char *t) { A->title = t; if (win) post_text(GUI_TITLE, t); }
void app_redraw(void) { redraw = true; }
void app_fullscreen(bool on) { post_ints(GUI_ZOOM, on ? ZOOM_FULL : ZOOM_BACK, 0, 0, 0); }
void app_watched(void) { post_ints(GUI_ZOOM, ZOOM_WATCHED, 0, 0, 0); }
void app_resize(int w, int h) { post_ints(GUI_SIZE, w, h, 0, 0); }
void app_quit(void) { quitting = true; }
void app_drag_file(const char *path) { post_long(GUI_DRAG_FILE, 0, path, strlen(path)); U.down = false; U.active = 0; }

void notify(const char *title, const char *body) {
    char t[256];
    int n = snprintf(t, sizeof t, "%s\n%s", title, body), p = port_find("desktop");
    if (p <= 0) return;
    n = MIN(n, (int)sizeof t - 1);
    for (int i = 0; i < n; i += 51) {
        struct msg m = {.type = GUI_NOTIFY};
        m.d[0] = i + 51 >= n;
        memcpy(m.s + 4, t + i, (size_t)MIN(51, n - i));
        port_send(p, &m);
    }
}

/* ---- menus ----
 * The entries are written down as text, one line each: depth digit, kind (M menu, I entry, S submenu, - separator),
 * flags digit (CMD_*), label, tab, shortcut. The desktop shows them; a choice comes back as a hash of menu and entry. */
struct script { char s[4096]; size_t n; };
static struct script bar, bar_sent, pop;
static struct { char menu[48], id[24]; int depth, x, y; bool in_popup, open, fresh; } M;
static u32 picked[2];

u32 menu_hash(const char *a, const char *b) {
    u32 h = 2166136261u;
    for (int k = 0; k < 2; k++, a = b) { for (; *a; a++) h = (h ^ (u8)*a) * 16777619u; h = (h ^ 1) * 16777619u; }
    return h | 1;
}
static void emit(char kind, int flags, const char *label, const char *keys) {
    struct script *s = M.in_popup ? &pop : &bar;
    int n = snprintf(s->s + s->n, sizeof s->s - s->n, "%d%c%d%s\t%s\n", M.depth, kind, flags, label, keys ? keys : "");
    if (n > 0 && s->n + (size_t)n < sizeof s->s) s->n += (size_t)n;
}
void ui_menu(struct ui *u, const char *title) { M.depth = 0; strlcpy(M.menu, title, sizeof M.menu); emit('M', 0, title, NULL); M.depth = 1; }
void ui_submenu(struct ui *u, const char *title) { emit('S', 0, title, NULL); M.depth++; }
void ui_submenu_end(struct ui *u) { M.depth--; }
void ui_separator(struct ui *u) { emit('-', 0, "", NULL); }

bool key_matches(const char *k, int code, int ch, int mods) {
    static const struct { const char *n; int bit; } mod[] = {{"Ctrl+", MOD_CTRL}, {"Shift+", MOD_SHIFT}, {"Alt+", MOD_ALT}, {"Super+", MOD_SUPER}};
    static const struct { const char *n; int code; } key[] = {{"Enter", KEY_ENTER}, {"Delete", KEY_DELETE}, {"Backspace", KEY_BACKSPACE}, {"Esc", KEY_ESC}, {"Space", KEY_SPACE}, {"Tab", KEY_TAB}, {"Left", KEY_LEFT}, {"Right", KEY_RIGHT}, {"Up", KEY_UP}, {"Down", KEY_DOWN}, {"Home", KEY_HOME}, {"End", KEY_END}, {"PageUp", KEY_PGUP}, {"PageDown", KEY_PGDN}, {"Insert", KEY_INSERT}};
    int want = 0;
    for (int i = 0; i < 4; i++) if (!strncmp(k, mod[i].n, strlen(mod[i].n))) { want |= mod[i].bit; k += strlen(mod[i].n); i = -1; }
    if (*k == '+' && !k[1]) { mods &= ~MOD_SHIFT; if (ch == '=') ch = '+'; } /* the plus sign needs Shift on some keyboards */
    if ((mods & (MOD_CTRL | MOD_SHIFT | MOD_ALT | MOD_SUPER)) != want) return false;
    if (*k == 'F' && k[1] >= '1' && k[1] <= '9') { int f = atoi(k + 1); return code == (f <= 10 ? KEY_F1 + f - 1 : KEY_F11 + f - 11); }
    for (int i = 0; i < (int)ARRAY_LEN(key); i++) if (!strcmp(k, key[i].n)) return code == key[i].code;
    int c = (u8)*k;
    if (c >= 'A' && c <= 'Z') c += 32;
    if (ch >= 'A' && ch <= 'Z') ch += 32;
    return c && c == ch && !k[1];
}
bool ui_command(struct ui *u, const char *label, const char *keys, int fl) {
    emit('I', fl, label, keys);
    if (fl & CMD_OFF) return false;
    u32 *p = &picked[M.in_popup];
    if (*p && *p == menu_hash(M.menu, label)) { *p = 0; u->again = true; return true; } /* the frame began with the state before the command: draw another one */
    if (M.in_popup || !keys || !u->key) return false;
    bool plain = strncmp(keys, "Ctrl+", 5) && strncmp(keys, "Alt+", 4) && strncmp(keys, "Super+", 6) && *keys != 'F';
    if ((plain && u->focus) || !key_matches(keys, u->key, u->ch, u->mods)) return false; /* a text field keeps its Delete and Enter keys */
    u->key = u->ch = 0;
    u->again = true;
    return true;
}
void ui_edit_commands(struct ui *u) {
    static const struct { const char *label, *keys; int code, ch; } e[] = {{"Cut", "Ctrl+X", KEY_X, 'x'}, {"Copy", "Ctrl+C", KEY_C, 'c'}, {"Paste", "Ctrl+V", KEY_V, 'v'}, {"Select All", "Ctrl+A", KEY_A, 'a'}};
    for (int i = 0; i < 4; i++) {
        if (i == 3) ui_separator(u);
        if (ui_command(u, e[i].label, e[i].keys, u->focus ? 0 : CMD_OFF)) { u->key = e[i].code; u->ch = e[i].ch; u->mods = MOD_CTRL; } /* the focused field handles the key */
    }
}
void ui_edit_menu(struct ui *u) { ui_menu(u, "Edit"); ui_edit_commands(u); }
void ui_popup_open(struct ui *u, const char *id) { strlcpy(M.id, id, sizeof M.id); M.open = M.fresh = true; M.x = u->mx; M.y = u->my; u->again = true; }
bool ui_popup(struct ui *u, const char *id) {
    if (!M.open || strcmp(M.id, id) || (!M.fresh && !picked[1])) return false; /* only to send the entries and to deliver a choice */
    M.in_popup = true;
    pop.n = 0;
    ui_menu(u, id); /* the first line carries the name that is part of the hash */
    return true;
}
void ui_popup_end(struct ui *u) {
    M.in_popup = false;
    if (!M.fresh) { M.open = false; return; } /* a choice was delivered in this frame */
    M.fresh = false;
    post_long(GUI_MENU, 1, pop.s, pop.n);
    post_ints(GUI_POPUP, M.x, M.y, 0, 0);
}

/* ---- connection and surface ---- */
static void set_size(int w, int h) {
    if (surf.px) munmap(surf.px, (size_t)surf.w * (size_t)surf.h * 4);
    canvas_free(&back);
    back = canvas_new(w, h);
    size_t bytes = (size_t)w * (size_t)h * 4;
    int id = (int)SC(shm_create, bytes);
    if (id < 0 || !back.px) die("%s: no memory for the window", A->title);
    SC(shm_grant, id, server_pid);
    surf = (struct canvas){(u32 *)SC(shm_map, id, bytes), w, h, w, {0, 0, w, h}};
    post_ints(GUI_BUFFER, id, w, h, 0);
    if (shm_id) SC(shm_close, shm_id);
    shm_id = id;
    U.w = w; U.h = h;
    redraw = true;
}
static struct glass_region sent_g[ARRAY_LEN(U.g)];
static int sent_ng, sent_lx, sent_ly;
static bool attach(void) {
    if ((server = desktop_port()) <= 0) return false;
    struct msg m = {.type = GUI_CREATE};
    m.d[0] = P.id; m.d[1] = U.w ? U.w : A->w; m.d[2] = U.h ? U.h : A->h; m.d[3] = (int)A->flags; m.d[4] = A->min_w; m.d[5] = A->min_h;
    lost = false;
    post(&m);
    while (!port_recv(P.fd, &m, 5000)) {
        if (m.type != GUI_CREATED) continue;
        win = m.d[0];
        server_pid = m.pid;
        const char *id = getenv("APP_ID");
        char icon[48];
        snprintf(icon, sizeof icon, "app:%s", id ? id : "");
        post_text(GUI_ICON, id ? icon : A->icon);
        post_text(GUI_TITLE, A->title);
        set_size(m.d[1], m.d[2]);
        bar_sent.n = 0; sent_ng = -1; sent_lx = 0;
        return !lost;
    }
    return false;
}

/* ---- frames ---- */
static void frame(void) {
    bool press = U.pressed, dbl = U.dbl;
    redraw = false;
    U.now = clock_ms();
    U.c = back;
    U.cursor = CUR_ARROW;
    U.again = U.moving = false;
    U.live = R(0, 0, U.w, U.h);
    U.ng = 0;
    U.lx = U.ly = TITLE_H / 2;
    U.grip = A->flags & WIN_WIDGET ? 0 : TITLE_H; /* the desktop itself moves widgets */
    g_clear(&U.c, U.live, premul(T.bg));
    bar.n = 0;
    M.in_popup = false;
    sheet_frame_begin(&U);
    bool modal = sheet_open(&U), poll_popup = M.open && !M.fresh;
    A->frame(&U);
    sheet_frame_end(&U);
    if (press && !modal && !U.full && !U.active && U.press_y < U.grip) { post_ints(dbl ? GUI_ZOOM : GUI_DRAG, 0, 0, 0, 0); U.down = false; } /* nothing else wanted this press */
    if (poll_popup && picked[1]) { picked[1] = 0; M.open = false; }
    picked[0] = 0;
    if (U.released) U.active = 0;
    U.pressed = U.released = U.right = U.dbl = false;
    U.wheel = U.key = U.ch = 0;
    if (U.again) redraw = true;
}
/* Copy what changed into the shared surface and tell the desktop about it. */
static void present(bool all) {
    int x0 = back.w, x1 = -1, y0 = -1, y1 = -1;
    if (U.ng != sent_ng || memcmp(U.g, sent_g, (size_t)U.ng * sizeof *sent_g)) {
        for (int i = 0; i < MAX(U.ng, 1); i++) {
            struct msg m = {.type = GUI_GLASS};
            struct rect r = U.g[i].r;
            m.d[0] = win; m.d[1] = i; m.d[2] = U.ng; m.d[3] = r.x << 16 | (r.y & 0xFFFF); m.d[4] = r.w << 16 | (r.h & 0xFFFF); m.d[5] = U.g[i].radius << 16 | U.g[i].style;
            post(&m);
        }
        sent_ng = U.ng;
        memcpy(sent_g, U.g, sizeof sent_g);
        all = true;
    }
    if (U.lx != sent_lx || U.ly != sent_ly) post_ints(GUI_LIGHTS, sent_lx = U.lx, sent_ly = U.ly, 0, 0);
    if (bar.n != bar_sent.n || memcmp(bar.s, bar_sent.s, bar.n)) { memcpy(&bar_sent, &bar, sizeof bar); post_long(GUI_MENU, 0, bar.s, bar.n); }
    for (int y = 0; y < back.h; y++) {
        u32 *a = back.px + y * back.w, *b = surf.px + y * back.w;
        if (!memcmp(a, b, (size_t)back.w * 4)) continue;
        int l = 0, r = back.w - 1;
        while (l < x0 && a[l] == b[l]) l++;
        while (r > x1 && a[r] == b[r]) r--;
        x0 = MIN(x0, l); x1 = MAX(x1, r);
        if (y0 < 0) y0 = y;
        y1 = y;
        memcpy(b, a, (size_t)back.w * 4);
    }
    if (all) { x0 = y0 = 0; x1 = back.w - 1; y1 = back.h - 1; }
    if (y0 >= 0) post_ints(GUI_PRESENT, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}

static bool handle(struct msg *m, int *rw, int *rh) {
    if (m->pid != server_pid && m->type >= MSG_USER) return false; /* only the desktop may send events */
    switch (m->type) {
    case GUI_KEY:
        U.mods = m->d[3];
        if (A->on_key && !sheet_open(&U) && A->on_key(m->d[1], m->d[2], m->d[4])) return false;
        if (!m->d[2]) return false;
        switch (m->d[1]) { /* on their own these are no input: a selection stays when Ctrl+C begins with Ctrl */
        case KEY_LCTRL: case KEY_RCTRL: case KEY_LSHIFT: case KEY_RSHIFT: case KEY_LALT: case KEY_RALT: case KEY_LSUPER: case KEY_RSUPER: case KEY_CAPS: case KEY_NUM: case KEY_SCROLL: return U.down;
        }
        U.key = m->d[1]; U.ch = m->d[4];
        return true;
    case GUI_MOUSE:
        U.mx = m->d[2]; U.my = m->d[3];
        U.mods = m->d[4] >> 8;
        U.carry = m->d[4] & 64;
        switch (m->d[1]) {
        case MOUSE_DOWN:
            if (m->d[4] & 2) U.right = true;
            else { U.pressed = U.down = true; U.dbl = m->d[6] >= 2; U.press_x = U.mx; U.press_y = U.my; }
            return true;
        case MOUSE_UP: if (!U.down) return false; U.down = false; U.released = true; return true;
        case MOUSE_WHEEL: U.wheel = m->d[5]; return true;
        case MOUSE_LEAVE: U.mx = U.my = -1; return true;
        }
        redraw = true;
        return false; /* plain motion: merged, drawn once the queue is empty */
    case GUI_RESIZE: *rw = m->d[1]; *rh = m->d[2]; if (U.full != (m->d[3] != 0)) { U.full = m->d[3]; redraw = true; } return false;
    case GUI_FOCUS: U.focused = m->d[1]; redraw = true; return false;
    case GUI_THEME: theme_load(); redraw = true; return false;
    case GUI_COMMAND:
        if (sheet_open(&U)) return false;
        if (m->d[1] == 1 && !m->d[2]) { M.open = false; return false; }
        picked[m->d[1] & 1] = (u32)m->d[2];
        return true;
    case GUI_DROP: {
        static char path[DRAG_MAX];
        static size_t n;
        size_t k = strnlen(m->s + 8, 48);
        if (n + k < sizeof path) { memcpy(path + n, m->s + 8, k); n += k; }
        if (!(m->d[1] >> 8 & 1)) return false;
        path[n] = 0;
        n = 0;
        if (A->on_drop && path[0] == '/') A->on_drop(path);
        return true;
    }
    case GUI_READ: { /* draw once more, writing down the texts */
        static char text[1 << 16];
        struct readout o = {.s = text, .cap = sizeof text, .px = back.px};
        struct msg r = {.type = GUI_READ};
        g_readout = &o;
        for (int i = 0; i < 5; i++) { o.n = 0; frame(); if (!redraw) break; } /* until nothing changes any more */
        g_readout = NULL;
        redraw = true; /* what has been drawn is not on the screen yet */
        read_answer(text, o.n);
        port_send(m->d[1], &r);
        return false;
    }
    case GUI_CLOSE:
        post_ints(GUI_CLOSE, 0, 0, 0, 0);
        if (!A->on_close || A->on_close()) quitting = true;
        redraw = true;
        return false;
    }
    return false;
}

void app_prepare(struct app *a) { A = a; }
int app_run(struct app *a) {
    A = a;
    if (!A->min_w) A->min_w = MIN(A->w, 320);
    if (!A->min_h) A->min_h = MIN(A->h, 200);
    theme_load();
    U.mx = U.my = -1;
    int e = port_open(&P, NULL, 0);
    if (e) die("%s: %s", a->title, strerror(e));
    if (!attach()) die("%s: the desktop is not running", a->title);
    u64 next_tick = clock_ms() + (u64)A->tick_ms;
    int cursor = CUR_ARROW, blink = 0;
    bool fresh = true;
    while (!quitting) {
        if (lost && A->flags & WIN_WIDGET) return 1; /* the next desktop starts its own */
        if (lost) { win = 0; if (!attach()) return 1; fresh = true; }
        for (int i = 0; redraw && !quitting && i < 20; i++) { frame(); if (!U.again) break; }
        if (quitting) break;
        present(fresh);
        fresh = false;
        if (U.cursor != cursor) post_ints(GUI_CURSOR, cursor = U.cursor, 0, 0, 0);
        u64 now = clock_ms();
        i64 wait = redraw ? 0 : 2000;
        if (U.moving) wait = MIN(wait, MAX(0, (i64)U.now + 15 - (i64)now));
        if (A->tick_ms) wait = MIN(wait, (i64)next_tick - (i64)now);
        if (U.focus && U.focused) wait = MIN(wait, 530 - (i64)(now % 530));
        struct pollfd pf[1 + ARRAY_LEN(A->fds)] = {{P.fd, POLLIN, 0}};
        int nf = A->nfds;
        for (int i = 0; i < nf; i++) pf[i + 1] = (struct pollfd){A->fds[i], POLLIN, 0};
        poll(pf, 1 + nf, (int)MAX(wait, 0));
        struct msg m;
        int rw = 0, rh = 0;
        while (!quitting && !port_recv(P.fd, &m, 0)) if (handle(&m, &rw, &rh)) frame();
        if (rw && (rw != U.w || rh != U.h)) { set_size(rw, rh); fresh = true; }
        for (int i = 1; i <= nf && !quitting; i++) if (pf[i].revents) A->on_fd(pf[i].fd);
        now = clock_ms();
        if (U.moving && now >= U.now + 15) redraw = true;
        if (A->tick_ms && now >= next_tick) { next_tick = now + (u64)A->tick_ms; A->tick(); }
        if ((int)(now / 530 & 1) != blink) { blink = (int)(now / 530 & 1); if (U.focus && U.focused) redraw = true; }
        if (port_find("desktop") != server) lost = true;
    }
    if (win) post_ints(GUI_DESTROY, 0, 0, 0, 0);
    return 0;
}

/* ---- widgets ---- */
int widget_run(const struct widget *list, int n, int argc, char **argv) {
    static struct app a;
    if (argc < 4 || strcmp(argv[1], "--widget")) return -1;
    struct rect r = widget_size(atoi(argv[3]));
    for (int i = 0; i < n; i++) if (!strcmp(list[i].name, argv[2])) {
        a = (struct app){.title = list[i].name, .icon = "program", .w = r.w, .h = r.h, .flags = WIN_FIXED | WIN_WIDGET, .frame = list[i].frame, .tick = list[i].tick, .tick_ms = list[i].tick ? list[i].tick_ms : 0};
        return app_run(&a);
    }
    die("%s: there is no widget %s", argv[0], argv[2]);
}
void widget_ground(struct ui *u, u32 col) {
    struct rect r = R(0, 0, u->w, u->h);
    ui_glass(u, r, WIDGET_RADIUS, GLASS_CLEAR);
    g_round(&u->c, r, WIDGET_RADIUS, col ? col : T.dark ? 0xD8191A1E : 0xF2FFFFFF);
}
void widget_open(const char *arg) { post_text(GUI_OPEN, arg ? arg : ""); }

/* ---- what only an administrator may do ---- */
int admin_start(const char *reason, char *const argv[], const char *input) {
    char *a[48] = {"/apps/authorize"};
    int n = 1, p[2] = {-1, -1};
    if (input) { if (pipe(p)) return -EMFILE; a[n++] = "--input"; }
    a[n++] = (char *)(u64)reason;
    for (int i = 0; argv[i] && n < 47; i++) a[n++] = argv[i];
    struct spawn_opts o = {.fds = {input ? p[0] : -1, 1, 2}};
    int pid = spawn_with(a[0], a, &o);
    if (input) { close(p[0]); if (pid > 0) write(p[1], input, strlen(input)); close(p[1]); }
    return pid;
}
