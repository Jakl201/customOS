/* The dock: applications, minimised windows and the trash on a sheet of glass. */
#include "desktop.h"

static int size = 54;                   /* of the icons at rest */
static bool zoom = true;
#define ICON size
#define PITCH (ICON + 4)
#define PAD 10
#define HEIGHT (ICON + 16)
#define EDGE 8
#define ROOM 44                         /* above the glass, for grown and jumping icons */
#define GROW (zoom ? 22.f : 0.f)
#define SEPW 15
enum { D_APP, D_APPS, D_SEP, D_WIN, D_TRASH };

struct item {
    int kind, wid;                      /* wid: window id of a minimised window */
    char icon[48], name[64], exec[128];
    bool pinned, running, leaving, fresh;
    u64 bounce;                         /* start of the launch animation */
    float x, w, s;                      /* place and size as drawn last */
};
static struct panel dock, tip;
static struct item it[72];
static int n, over = -1, held = -1;
static bool full, moving;
static char tip_text[80];
static struct item ctx;

static u64 key(const struct item *i) {
    u64 h = 14695981039346656037ull ^ (u64)(i->kind * 7919 + i->wid);
    for (const char *p = i->icon; *p; p++) h = (h ^ (u8)*p) * 1099511628211ull;
    return h | 1;
}
static bool same(const struct item *a, const struct item *b) { return a->kind == b->kind && a->wid == b->wid && !strcmp(a->icon, b->icon); }
static struct win *window_of(int id) { for (int i = 0; i < nz; i++) if (z[i]->id == id) return z[i]; return NULL; }

/* ---- contents ---- */
static void pins(char *out, size_t cap) { if (!config_get("dock", out, cap)) strlcpy(out, "terminal,editor,browser,paint,calculator,monitor,settings", cap); }
static void save_pins(void) {
    char s[256] = "";
    for (int i = 0; i < n; i++) if (it[i].kind == D_APP && it[i].pinned && strcmp(it[i].icon, "files")) { if (*s) strlcat(s, ",", sizeof s); strlcat(s, it[i].icon, sizeof s); }
    config_set("dock", s);
}
static struct item *add_app(struct item *l, int *k, const struct appinfo *a, const char *icon, const char *name) {
    for (int i = 0; i < *k; i++) if (l[i].kind == D_APP && !strcmp(l[i].icon, icon)) return &l[i];
    if (*k == 40) return NULL;
    struct item *t = &l[(*k)++];
    *t = (struct item){.kind = D_APP};
    strlcpy(t->icon, icon, sizeof t->icon);
    strlcpy(t->name, a ? a->name : name, sizeof t->name);
    strlcpy(t->exec, a ? a->exec : "", sizeof t->exec);
    return t;
}
void dock_layout(void) {
    struct item l[72];
    int k = 0;
    static char list[256];
    if (!*list) pins(list, sizeof list);
    if (!dock.px.px && n) return;
    add_app(l, &k, app_by_icon("files"), "files", "Finder")->pinned = true;
    l[k++] = (struct item){.kind = D_APPS, .icon = "apps", .name = "Applications"};
    char s[256];
    pins(s, sizeof s);
    for (char *p = s, *e; p && *p; p = e) {
        if ((e = strchr(p, ','))) *e++ = 0;
        const struct appinfo *a = app_by_icon(p);
        struct item *t = a ? add_app(l, &k, a, p, "") : NULL;
        if (t) t->pinned = true;
    }
    for (int i = 0; i < nz; i++) if (z[i]->shown) {
        struct item *t = add_app(l, &k, app_by_icon(z[i]->icon), z[i]->icon, z[i]->title);
        if (t) t->running = true;
    }
    l[k++] = (struct item){.kind = D_SEP};
    for (int i = 0; i < nz && k < 70; i++) if (z[i]->minimized) {
        l[k] = (struct item){.kind = D_WIN, .wid = z[i]->id};
        strlcpy(l[k].icon, z[i]->icon, sizeof l->icon);
        strlcpy(l[k++].name, z[i]->title, sizeof l->name);
    }
    l[k++] = (struct item){.kind = D_TRASH, .icon = "trash", .name = "Trash"};
    /* carry the animation state over; what is gone stays for a moment while it shrinks */
    for (int i = 0; i < k; i++) {
        int j = 0;
        while (j < n && !same(&it[j], &l[i])) j++;
        if (j == n) { l[i].fresh = n > 0; continue; }
        l[i].bounce = it[j].bounce; l[i].x = it[j].x; l[i].w = it[j].w; l[i].s = it[j].s;
    }
    for (int j = 0; j < n && k < 72; j++) {
        int i = 0, at = 0;
        while (i < k && !same(&it[j], &l[i])) i++;
        if (i < k) continue;
        for (int b = j - 1; b >= 0 && !at; b--) for (i = 0; i < k; i++) if (same(&it[b], &l[i])) { at = i + 1; break; }
        memmove(l + at + 1, l + at, (size_t)(k++ - at) * sizeof *l);
        l[at] = it[j];
        l[at].leaving = true;
        l[at].running = false;
    }
    memcpy(it, l, sizeof *l * (size_t)k);
    n = k;
    int width = 0;
    for (int i = 0; i < n; i++) width += it[i].kind == D_SEP ? SEPW : PITCH;
    width = MIN(((width + 2 * PAD + 3 * (int)GROW + 40 + 63) & ~63), scr.w & ~1);
    if (scr.w - width & 1) width--;
    struct rect r = R((scr.w - width) / 2, scr.h - HEIGHT - EDGE - ROOM, width, HEIGHT + EDGE + ROOM);
    if (!r_eq(dock.l.r, r)) panel_place(&dock, r); else dock.dirty = true;
}
int dock_space(void) { return HEIGHT + EDGE; }
void dock_reload(void) {
    int old = size;
    size = CLAMP(setting("docksize", 54), 36, 72);
    zoom = setting("dockzoom", 1);
    dock.dirty = true;
    dock_layout();
    if (old != size) windows_refit();
}
void dock_badge(void) { full = trash_count() > 0; dock.dirty = true; bar_changed(); }
void dock_launched(const char *icon) { for (int i = 0; i < n; i++) if (it[i].kind == D_APP && !strcmp(it[i].icon, icon) && !it[i].bounce) { it[i].bounce = clock_ms(); dock.dirty = true; } }

/* Where a minimised window ends up when everything has settled. */
struct rect dock_slot(struct win *w) {
    int total = 2 * PAD, x = 0, at = -1;
    for (int i = 0; i < n; i++) {
        if (it[i].leaving) continue;
        if (it[i].kind == D_WIN && it[i].wid == w->id) at = total - PAD;
        total += it[i].kind == D_SEP ? SEPW : PITCH;
    }
    if (at < 0) at = total - PAD - 2 * PITCH;
    x = dock.l.r.x + (dock.l.r.w - total) / 2 + PAD + at;
    float k = MIN((float)(ICON - 4) / (float)MAX(w->l.r.w, 1), (float)(ICON - 10) / (float)MAX(w->l.r.h, 1));
    int tw = (int)((float)w->l.r.w * k), th = (int)((float)w->l.r.h * k);
    return R(x + (PITCH - tw) / 2, scr.h - EDGE - HEIGHT + 5 + (ICON - th) / 2, tw, th);
}

/* ---- actions ---- */
static void activate(const struct item *i) {
    int vis = 0, all = 0;
    struct win *w;
    switch (i->kind) {
    case D_APPS: apps_toggle(); return;
    case D_WIN: if ((w = window_of(i->wid))) win_focus(w); return;
    case D_TRASH: mkdir(TRASH); launch("/apps/files", TRASH); return;
    case D_APP:
        for (int k = 0; k < nz; k++) if (z[k]->shown && !strcmp(z[k]->icon, i->icon)) { all++; vis += win_visible(z[k]); }
        if (!all) { if (*i->exec) launch(i->exec, NULL); }
        else if (vis && focus && !strcmp(focus->icon, i->icon)) win_minimize(focus);
        else app_show(i->icon);
    }
}
static void yes_empty(void) { if (!trash_empty()) sound_play(SND_TRASH); dock_badge(); }
static void pick(const char *l) {
    struct win *w;
    if (!strcmp(l, "Open") || !strcmp(l, "Restore")) activate(&ctx);
    else if (!strcmp(l, "New Window")) launch(ctx.exec, NULL);
    else if (!strcmp(l, "Keep in Dock")) {
        char s[256];
        pins(s, sizeof s);
        if (ctx.pinned) { for (int i = 0; i < n; i++) if (it[i].kind == D_APP && !strcmp(it[i].icon, ctx.icon)) it[i].pinned = false; save_pins(); }
        else { if (*s) strlcat(s, ",", sizeof s); strlcat(s, ctx.icon, sizeof s); config_set("dock", s); }
        dock_layout();
    } else if (!strcmp(l, "Hide")) app_hide(ctx.icon, false);
    else if (!strcmp(l, "Show")) app_show(ctx.icon);
    else if (!strcmp(l, "Quit")) app_quit_all(ctx.icon);
    else if (!strcmp(l, "Close")) { if ((w = window_of(ctx.wid))) win_close(w); }
    else if (!strcmp(l, "Dock Settings…")) launch("/apps/settings", "desktop");
    else if (!strncmp(l, "Empty", 5)) confirm("trash.full", "Empty the Trash?", "Everything in it is deleted for good. This cannot be undone.", "Empty Trash", yes_empty);
    else for (int i = nz - 1; i >= 0; i--) if (!strcmp(z[i]->title, l)) { win_focus(z[i]); break; }
}
static void context(const struct item *i) {
    static char s[2048];
    int k = 0;
    #define PUT(...) k += snprintf(s + k, sizeof s - (size_t)MIN(k, (int)sizeof s - 1), __VA_ARGS__)
    ctx = *i;
    s[0] = 0;
    if (i->kind == D_SEP) PUT("1I0Dock Settings…\t\n");
    if (i->kind == D_APPS) PUT("1I0Open\t\n");
    if (i->kind == D_WIN) PUT("1I0Restore\t\n1I0Close\t\n");
    if (i->kind == D_TRASH) PUT("1I0Open\t\n1-0\t\n1I%dEmpty Trash…\t\n", full ? 0 : CMD_OFF);
    if (i->kind == D_APP) {
        int wins = 0, vis = 0;
        for (int j = nz - 1; j >= 0; j--) if (z[j]->shown && !strcmp(z[j]->icon, i->icon)) { PUT("1I%d%s\t\n", z[j] == focus ? CMD_ON : 0, z[j]->title); wins++; vis += win_visible(z[j]); }
        if (wins) PUT("1-0\t\n");
        PUT("1I0%s\t\n", wins ? "New Window" : "Open");
        if (strcmp(i->icon, "files") && *i->exec) PUT("1I%dKeep in Dock\t\n", i->pinned ? CMD_ON : 0);
        if (wins) PUT("1-0\t\n1I0%s\t\n1I0Quit\t\n", vis ? "Hide" : "Show");
    }
    menu_popup(s, dock.l.r.x + (int)(i->x + i->w / 2) - 80, scr.h - EDGE - HEIGHT - 6, NULL, pick);
}
bool dock_has(struct layer *l) { return l == &dock.l; }
bool dock_drop(const char *paths) {
    char path[PATH_MAX];
    if (over < 0) return false;
    struct item *i = &it[over];
    if (i->kind == D_TRASH) {
        int e = 0;
        while (!e && next_path(&paths, path, sizeof path)) e = trash_put(path);
        if (e) toast("The item was not moved to the Trash", error_text(e));
        dock_badge();
        desk_reload();
    } else if (i->kind == D_APP && *i->exec) while (next_path(&paths, path, sizeof path)) launch(i->exec, path);
    else return false;
    return true;
}

/* ---- drawing ---- */
static void tip_frame(struct ui *u) {
    ui_glass(u, R(0, 0, u->w, u->h), u->h / 2, GLASS_MENU);
    g_text_fit(&u->c, F_UI, R(8, 0, u->w - 16, u->h), tip_text, T.text, 0);
}
static void show_tip(const struct item *i, float cx, float top) {
    if (!i) { if (tip.l.on) layer_show(&tip.l, false); return; }
    strlcpy(tip_text, i->name, sizeof tip_text);
    int w = MIN(text_w(F_UI, tip_text) + 26, 340), x = dock.l.r.x + (int)cx - w / 2;
    panel_place(&tip, R(CLAMP(x, 4, scr.w - w - 4), dock.l.r.y + (int)top - 36, w, 27));
    layer_show(&tip.l, true);
}
static void picture(struct ui *u, const struct item *i, float x, float y, float s, int alpha) {
    if (i->kind == D_WIN) {
        struct win *w = window_of(i->wid);
        if (!w || !w->thumb.px || w->l.on) return; /* it is still on its way */
        float k = s / ICON, tw = (float)w->thumb.w / 2 * k, th = (float)w->thumb.h / 2 * k, tx = x + (s - tw) / 2, ty = y + (s - th) / 2;
        g_shadow(&u->c, R((int)tx, (int)ty, (int)tw, (int)th), 4, 5, 1, 70);
        g_scaled(&u->c, tx, ty, tw, th, &w->thumb, alpha);
        g_scaled(&u->c, x + s - 21 * k, y + s - 21 * k, 22 * k, 22 * k, icon_get(i->icon, 44), 255);
        return;
    }
    const char *name = i->kind == D_TRASH && full ? "trash.full" : i->icon;
    if (s < ICON + .5f && s > ICON - .5f && alpha == 255) icon_draw(&u->c, name, x, y, ICON); /* exactly on the pixel grid */
    else g_scaled(&u->c, x, y, s, s, icon_get(name, ICON * 2), alpha);
}
static void frame(struct ui *u) {
    float top = ROOM, m = 0, total = 2 * PAD, base = 2 * PAD, x;
    static float mag;
    if (!menu_active()) mag = ui_anim(u, 0xD0C1, u->mx >= 0 && (float)u->my >= top - 14 && held < 0, 160);
    m = mag;
    for (int i = 0; i < n; i++) {
        u64 k = key(&it[i]);
        if (it[i].fresh) { ui_anim(u, k, 0, 0); it[i].fresh = false; }
        float g = ui_anim(u, k, it[i].leaving ? 0 : 1, 240);
        if (it[i].leaving && g < .02f) { memmove(it + i, it + i + 1, sizeof *it * (size_t)(--n - i)); i--; continue; }
        it[i].w = g; /* for now the share of its width */
        base += g * (it[i].kind == D_SEP ? SEPW : PITCH);
    }
    x = ((float)u->w - base) / 2 + PAD;
    for (int i = 0; i < n; i++) { /* grow around the pointer; distances refer to the dock at rest */
        float g = it[i].w, w0 = g * (it[i].kind == D_SEP ? SEPW : PITCH), d = ABS((float)u->mx - (x + w0 / 2)), f = d < 156 ? ((float)cos(d / 156 * PI) + 1) / 2 : 0;
        it[i].s = it[i].kind == D_SEP ? 0 : ICON + GROW * f * m;
        it[i].w = it[i].kind == D_SEP ? w0 : g * (it[i].s + PITCH - ICON);
        x += w0;
        total += it[i].w;
    }
    x = ((float)u->w - total) / 2;
    if (m == 0) x = (float)(int)x;
    ui_glass(u, R((int)x, (int)top, (int)(total + .5f), HEIGHT), 24, GLASS_DOCK);
    x += PAD;
    over = -1;
    for (int i = 0; i < n; i++) {
        it[i].x = x;
        x += it[i].w;
        if (g_readout && it[i].kind != D_SEP) g_note(&u->c, R((int)it[i].x, (int)top + 5, (int)it[i].w, ICON), it[i].name, -1);
        if (u->mx >= 0 && (float)u->mx >= it[i].x && (float)u->mx < x && (float)u->my >= top + 5 + ICON - MAX(it[i].s, (float)ICON)) over = i;
    }
    /* clicks, and dragging a pinned application to another place */
    if (u->right && over >= 0) { context(&it[over]); u->right = false; }
    if (u->pressed) { held = over; moving = false; }
    if (held >= 0 && held < n && u->down) {
        struct item *h = &it[held];
        if (!moving && ABS(u->mx - u->press_x) > 9 && h->kind == D_APP && h->pinned && strcmp(h->icon, "files")) moving = true;
        if (moving) {
            int to = held;
            if (held > 0 && (float)u->mx < it[held - 1].x + it[held - 1].w / 2) to--;
            if (held + 1 < n && (float)u->mx > it[held + 1].x + it[held + 1].w / 2) to++;
            if (to != held && it[to].kind == D_APP && it[to].pinned && strcmp(it[to].icon, "files")) { struct item t = it[to]; it[to] = it[held]; it[held] = t; held = to; u->again = true; }
        }
    }
    if (u->released) {
        int h = held;
        held = -1;
        u->again = true;
        if (moving) { save_pins(); moving = false; }
        else if (h >= 0 && h == over && h < n && !it[h].leaving) { struct item c = it[h]; show_tip(NULL, 0, 0); activate(&c); }
    }
    for (int i = 0; i < n; i++) {
        struct item *t = &it[i];
        if (t->kind == D_SEP) { g_fill(&u->c, R((int)(t->x + t->w / 2), (int)top + 13, 1, HEIGHT - 26), T.dark ? 0x38FFFFFF : 0x50FFFFFF); continue; }
        float g = t->w / (t->s + PITCH - ICON), s = t->s * (g < .99f ? g : 1), px_ = t->x + (t->w - s) / 2, py = top + 5 + ICON - s, up = 0;
        if (g >= .99f) px_ = t->x + (PITCH - ICON) / 2;
        if (t->bounce) {
            u64 age = u->now - t->bounce;
            float ph = (float)(age % 560) / 560;
            if (age > 9000 || (t->running && (ph > .96f || age < 30))) t->bounce = 0;
            else { up = 25 * 4 * ph * (1 - ph); u->moving = true; }
        }
        if (moving && i == held) px_ = (float)u->mx - s / 2;
        if (u->carry && i == over && (t->kind == D_TRASH || t->kind == D_APP)) g_round(&u->c, R((int)px_ - 1, (int)py - 1, (int)s + 2, (int)s + 2), 14, 0x40FFFFFF);
        picture(u, t, px_, py - up, s, i == held && i == over && !moving ? 176 : 255);
        if (t->running && t->kind == D_APP) g_disc(&u->c, t->x + t->w / 2, top + (float)HEIGHT - 5.5f, 2.1f, T.dark ? 0xE6FFFFFF : 0xC8000000);
    }
    bool show = over >= 0 && it[over].kind != D_SEP && held < 0 && !menu_active() && !it[over].leaving && !overlays_open();
    show_tip(show ? &it[over] : NULL, show ? it[over].x + it[over].w / 2 : 0, show ? top + 5 + ICON - it[over].s : 0);
}
static bool hit(struct layer *l, int x, int y) {
    if (l->ng && r_has(l->g[0].r, x, y)) return true;
    for (int i = 0; i < n; i++) if ((float)x >= it[i].x && (float)x < it[i].x + it[i].w && (float)y >= ROOM + 5 + ICON - it[i].s && y < ROOM) return true;
    return l->ng && x >= l->g[0].r.x && x < l->g[0].r.x + l->g[0].r.w && y >= ROOM; /* down to the edge of the screen */
}
void dock_init(void) {
    panel_init(&dock, Z_DOCK, SH_DOCK, frame);
    panel_init(&tip, Z_DOCK + 1, SH_MENU, tip_frame);
    dock.l.hit = hit;
    tip.l.mouse = NULL;
    full = trash_count() > 0;
    size = CLAMP(setting("docksize", 54), 36, 72);
    zoom = setting("dockzoom", 1);
    dock_layout();
    layer_show(&dock.l, true);
}
