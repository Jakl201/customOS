/* The window of the game: picture, keys, messages. */
#include <gui.h>
#include "port.h"

static struct app a;
static struct mutex lock;
static u32 fresh[PIC_W * PIC_H], shown[PIC_W * PIC_H];
static volatile u32 drawn;                          /* number of pictures so far */
static volatile bool closing, focused = true;
static char title[64] = "Freedoom", trouble[600];
static volatile bool failed;

/* ---- keys ---- */
enum { D_RIGHT = 0xAE, D_LEFT = 0xAC, D_UP = 0xAD, D_DOWN = 0xAF, D_STRAFE_L = 0xA0, D_STRAFE_R = 0xA1, D_USE = 0xA2, D_FIRE = 0xA3, D_SHIFT = 0xB6, D_ALT = 0xB8 }; /* as in doomkeys.h */
static struct { u8 down, key; } queue[128];
static u32 qr, qw;
static u8 held[256][2];                             /* what was reported for each key that is down */
static void push(bool down, u8 key) { mutex_lock(&lock); if (qw - qr < ARRAY_LEN(queue)) { queue[qw % ARRAY_LEN(queue)].down = down; queue[qw++ % ARRAY_LEN(queue)].key = key; } mutex_unlock(&lock); }
bool port_key(int *down, unsigned char *key) {
    mutex_lock(&lock);
    bool any = qr != qw;
    if (any) { *down = queue[qr % ARRAY_LEN(queue)].down; *key = queue[qr++ % ARRAY_LEN(queue)].key; }
    mutex_unlock(&lock);
    return any;
}
static u8 key_of(int code, int ch) {
    static const u8 fixed[128] = {
        [KEY_ESC] = 27, [KEY_ENTER] = 13, [KEY_KPENTER] = 13, [KEY_TAB] = 9, [KEY_BACKSPACE] = 0x7F, [KEY_LEFT] = D_LEFT, [KEY_RIGHT] = D_RIGHT, [KEY_UP] = D_UP, [KEY_DOWN] = D_DOWN,
        [KEY_LCTRL] = D_FIRE, [KEY_RCTRL] = D_FIRE, [KEY_LSHIFT] = D_SHIFT, [KEY_RSHIFT] = D_SHIFT, [KEY_LALT] = D_ALT, [KEY_RALT] = D_ALT, [KEY_COMMA] = ',', [KEY_DOT] = '.', [KEY_MINUS] = '-', [KEY_EQUAL] = '=',
        [KEY_KPMINUS] = '-', [KEY_KPPLUS] = '=', [KEY_1] = '1', [KEY_2] = '2', [KEY_3] = '3', [KEY_4] = '4', [KEY_5] = '5', [KEY_6] = '6', [KEY_7] = '7', [KEY_8] = '8', [KEY_9] = '9', [KEY_0] = '0',
    };
    if (code == KEY_SPACE) return game_typing() ? ' ' : D_USE;
    if (code >= KEY_F1 && code <= KEY_F10) return (u8)(0x80 + 0x3B + code - KEY_F1);
    if (code == KEY_F11) return 0x80 + 0x57;
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) return (u8)(ch | 32); /* as the keyboard layout has it */
    if (code > 0 && code < 128 && fixed[code]) return fixed[code];
    return ch > 32 && ch < 127 ? (u8)ch : 0;
}
static bool on_key(int code, bool down, int ch) {
    if (failed || code <= 0 || code > 255 || code == KEY_LSUPER || code == KEY_RSUPER) return false;
    if (!down) { for (int i = 0; i < 2; i++) if (held[code][i]) { push(false, held[code][i]); held[code][i] = 0; } return true; }
    if (*held[code]) return true;                   /* it repeats */
    u8 k = key_of(code, ch), more = 0;
    if (!k) return true;
    if (!game_typing()) more = k == 'w' ? D_UP : k == 's' ? D_DOWN : k == 'a' ? D_STRAFE_L : k == 'd' ? D_STRAFE_R : 0;
    push(true, held[code][0] = k);
    if (more) push(true, held[code][1] = more);
    return true;
}

/* ---- picture ---- */
void port_show(const u32 *px) { mutex_lock(&lock); memcpy(fresh, px, sizeof fresh); mutex_unlock(&lock); drawn++; }
bool port_closing(void) { return closing; }
bool port_focused(void) { return focused; }
void port_title(const char *s) { mutex_lock(&lock); strlcpy(title, s, sizeof title); mutex_unlock(&lock); }
void port_trouble(const char *s) {
    strlcpy(trouble, s, sizeof trouble);
    failed = true;
    drawn++;
    while (!closing) sleep_ms(50);
}

/* One axis of the enlargement: every pixel of the window lies in one of the picture, or on the border of two and gets a share of both. So the pixels are of the same size at any size of the window. */
struct step { u16 at, share; };
static void steps(struct step *s, int from, int to) {
    for (int i = 0; i < to; i++) {
        float l = (float)i * (float)from / (float)to, r = (float)(i + 1) * (float)from / (float)to;
        int k = (int)l;
        s[i].at = (u16)MIN(k, from - 1);
        s[i].share = r > (float)(k + 1) && k + 1 < from ? (u16)(256 * (r - (float)(k + 1)) / (r - l)) : 0;
    }
}
static inline u32 blend(u32 p, u32 q, u32 t) { u32 rb = ((p & 0xFF00FF) * (256 - t) + (q & 0xFF00FF) * t) >> 8 & 0xFF00FF, g = ((p & 0xFF00) * (256 - t) + (q & 0xFF00) * t) >> 8 & 0xFF00; return 0xFF000000 | rb | g; }
static struct canvas big;
static struct step *sx, *sy;
static u32 *row[2];
static struct rect inner;
static bool sized(int w, int h) {
    if (big.px && big.w == w && big.h == h) return true;
    canvas_free(&big); free(sx); free(sy); free(row[0]);
    int pw = MIN(w, h * 4 / 3), ph = MIN(h, w * 3 / 4); /* the pixels of those screens were higher than wide: 320 x 200 filled 4 : 3 */
    inner = R((w - pw) / 2, (h - ph) / 2, pw, ph);
    big = canvas_new(w, h);
    sx = malloc((size_t)pw * sizeof *sx); sy = malloc((size_t)ph * sizeof *sy); row[0] = malloc((size_t)pw * 8);
    if (!big.px || !sx || !sy || !row[0]) { canvas_free(&big); return false; }
    row[1] = row[0] + pw;
    g_clear(&big, R(0, 0, w, h), 0xFF000000);
    steps(sx, PIC_W, pw); steps(sy, PIC_H, ph);
    return true;
}
static void enlarge(void) {
    int have[2] = {-1, -1};
    for (int y = 0; y < inner.h; y++) {
        for (int k = 0; k < (sy[y].share ? 2 : 1); k++) { /* the rows of the picture this one is made of, widened */
            int want = sy[y].at + k, slot = want & 1;
            if (have[slot] == want) continue;
            const u32 *s = shown + want * PIC_W;
            u32 *d = row[slot];
            for (int x = 0; x < inner.w; x++) d[x] = sx[x].share ? blend(s[sx[x].at], s[sx[x].at + 1], sx[x].share) : s[sx[x].at] | 0xFF000000;
            have[slot] = want;
        }
        u32 *o = big.px + (inner.y + y) * big.stride + inner.x;
        const u32 *p = row[sy[y].at & 1], *q = row[(sy[y].at + 1) & 1];
        if (!sy[y].share) memcpy(o, p, (size_t)inner.w * 4);
        else for (int x = 0; x < inner.w; x++) o[x] = blend(p[x], q[x], sy[y].share);
    }
}
static void frame(struct ui *u) {
    static char now_title[64];
    char t[64];
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    mutex_lock(&lock);
    memcpy(shown, fresh, sizeof shown);
    strlcpy(t, title, sizeof t);
    mutex_unlock(&lock);
    if (strcmp(t, now_title)) { strlcpy(now_title, t, sizeof now_title); app_title(t); }
    ui_titlebar(u, t);
    if (focused && !u->focused) for (int i = 0; i < 256; i++) on_key(i, false, 0); /* what is released now, nobody would say */
    focused = u->focused;
    if (failed) {
        icon_draw(&u->c, "warning", (float)u->w / 2 - 38, (float)u->h / 2 - 120, 76);
        g_text_fit(&u->c, F_TITLE, R(40, u->h / 2 - 30, u->w - 80, 28), "The game cannot go on", T.text, 0);
        ui_text(u, F_UI, R(60, u->h / 2 + 10, u->w - 120, 0), trouble, T.muted, true);
        if (ui_button2(u, R(u->w / 2 - 52, u->h - 60, 104, 32), "Close", BTN_PRIMARY, true) || u->key == KEY_ENTER || u->key == KEY_ESC) { closing = true; app_quit(); }
        return;
    }
    if (!sized(u->w, u->h - TITLE_H)) return;
    enlarge();
    g_over_round(&u->c, R(0, 0, u->w, u->h), WIN_RADIUS, 0, TITLE_H, &big, R(0, 0, big.w, big.h), 255);
    if (focused && u->my >= TITLE_H) u->cursor = CUR_NONE;
    g_note(&u->c, R(inner.x, inner.y + TITLE_H, inner.w, inner.h), game_typing() ? ":game menu" : ":game", -1);
}
static void tick(void) { static u32 last; if (drawn != last) { last = drawn; app_redraw(); } }
static bool on_close(void) { bool again = closing || failed; closing = true; return again; } /* the game saves its settings and ends the program; a second click does not wait for it */

int main(int argc, char **argv) {
    a = (struct app){.title = title, .icon = "app:org.xevyron.freedoom", .w = 800, .h = 600 + TITLE_H, .min_w = PIC_W, .min_h = PIC_W * 3 / 4 + TITLE_H, .flags = WIN_KEYS, .frame = frame, .tick = tick, .tick_ms = 8, .on_close = on_close, .on_key = on_key};
    app_prepare(&a);
    game_start(argc, argv);
    return app_run(&a);
}
