/* Snake: the snake glides from field to field. */
#include <gui.h>
#define GW 24
#define GH 16
#define CS 24
static struct { i8 x, y; } body[GW * GH + 1], food, tail;   /* tail: the field that was left last */
static int len, dir, turns[3], nt, score, best, speed = 1;
static bool over, paused, started;
static u64 stepped;
static const int DX[] = {1, 0, -1, 0}, DY[] = {0, 1, 0, -1};
static struct app a;

static int rnd(int n) { u32 v; SC(random, &v, 4); return (int)(v % (u32)n); }
static bool on_body(int x, int y) { for (int i = 0; i < len; i++) if (body[i].x == x && body[i].y == y) return true; return false; }
static void place(void) { do { food.x = (i8)rnd(GW); food.y = (i8)rnd(GH); } while (on_body(food.x, food.y)); }
static int pace(void) { static const int base[] = {180, 130, 90}; return MAX(50, base[speed] - score * 2); }
static void start(void) {
    len = 4; dir = 0; nt = 0; score = 0; over = paused = started = false;
    for (int i = 0; i < len; i++) { body[i].x = (i8)(8 - i); body[i].y = GH / 2; }
    tail = body[len - 1];
    place();
    a.tick_ms = pace();
}
static void step(void) {
    if (over || paused || !started) return;
    app_redraw();
    stepped = clock_ms();
    if (nt) { dir = turns[0]; memmove(turns, turns + 1, sizeof(int) * 2); nt--; }
    int x = body[0].x + DX[dir], y = body[0].y + DY[dir];
    bool grow = x == food.x && y == food.y;
    tail = body[len - 1];
    if (!grow) len--; /* the tail moves away first, following it closely is allowed */
    if (x < 0 || y < 0 || x >= GW || y >= GH || on_body(x, y)) {
        if (!grow) len++;
        over = true;
        if (score > best) { best = score; char v[12]; snprintf(v, sizeof v, "%d", best); config_set("snake_best", v); }
        return;
    }
    memmove(body + 1, body, sizeof *body * (size_t)len++);
    body[0].x = (i8)x; body[0].y = (i8)y;
    if (!grow) return;
    score++;
    sound_play(SND_POP);
    if (len == GW * GH) over = true; else place();
    a.tick_ms = pace();
}
static void turn(int d) {
    int l = nt ? turns[nt - 1] : dir;
    if (over || paused) return;
    started = true;
    if (d == l || d == (l ^ 2) || nt == 3) return;
    turns[nt++] = d;
}
static void toggle(void) { if (over) { start(); started = true; } else if (!started) started = true; else paused = !paused; }
static void frame(struct ui *u) {
    static const char *const sp[] = {"Slow", "Normal", "Fast"};
    ui_menu(u, "Game");
    if (ui_command(u, "New Game", "Ctrl+N", 0)) start();
    if (ui_command(u, paused ? "Continue" : "Pause", "Space", 0)) toggle();
    ui_separator(u);
    for (int i = 0; i < 3; i++) if (ui_command(u, sp[i], (const char *[]){"Ctrl+1", "Ctrl+2", "Ctrl+3"}[i], speed == i ? CMD_ON : 0)) { speed = i; a.tick_ms = pace(); }
    ui_separator(u);
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    switch (u->key) {
    case KEY_RIGHT: case KEY_D: turn(0); break;
    case KEY_DOWN: case KEY_S: turn(1); break;
    case KEY_LEFT: case KEY_A: turn(2); break;
    case KEY_UP: case KEY_W: turn(3); break;
    case KEY_ENTER: toggle(); break;
    }
    if (!u->focused && started && !over) paused = true;
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    u->lx = u->ly = TOOL_H / 2;
    u->grip = TOOL_H;
    char t[64];
    int ox = 20, oy = TOOL_H, bw = GW * CS, bh = GH * CS;
    snprintf(t, sizeof t, "%d", score);
    sym_draw(&u->c, "star", 106, 28, 15, T.accent);
    g_text_fit(&u->c, F_TITLE, R(120, 11, 80, 34), t, T.text, -1);
    snprintf(t, sizeof t, "Best %d", MAX(best, score));
    g_text_fit(&u->c, F_UI, R(u->w - 204, 12, 140, 34), t, T.muted, 1);
    if (ui_tool(u, R(u->w - 56, 11, 36, 34), over ? "reload" : paused || !started ? "play" : "pause", false, true)) toggle();

    struct rect b = R(ox, oy, bw, bh);
    g_round(&u->c, b, 14, T.dark ? 0x60000000 : 0x90FFFFFF);
    for (int y = 0; y < GH; y++) for (int x = 0; x < GW; x++) if ((x + y) & 1 && !((x == 0 || x == GW - 1) && (y == 0 || y == GH - 1))) g_fill(&u->c, R(ox + x * CS, oy + y * CS, CS, CS), T.dark ? 0x07FFFFFF : 0x09000000);
    float h = CS / 2.f, f = started && !over && !paused ? MIN((float)(u->now - stepped) / (float)a.tick_ms, 1.f) : 1; /* how far the way to the next field is done */
    #define PX(i) ((float)(ox + body[i].x * CS) + h)
    #define PY(i) ((float)(oy + body[i].y * CS) + h)
    g_note(&u->c, R(ox + food.x * CS, oy + food.y * CS, CS, CS), ":food", -1);
    for (int i = 0; i < len && g_readout; i++) g_note(&u->c, R(ox + body[i].x * CS, oy + body[i].y * CS, CS, CS), i ? ":body" : ":head", -1);
    float ax = (float)(ox + food.x * CS) + h, ay = (float)(oy + food.y * CS) + h + 1;
    g_disc(&u->c, ax - 2.6f, ay, 7, 0xFFFF453A); g_disc(&u->c, ax + 2.6f, ay, 7, 0xFFFF453A);
    g_line(&u->c, ax, ay - 5, ax + 1.5f, ay - 10, 2, 0xFF8B5A35); g_disc(&u->c, ax - 4, ay - 2.5f, 1.6f, 0x90FFFFFF);
    float lx = (float)(ox + tail.x * CS) + h, ly = (float)(oy + tail.y * CS) + h;
    for (int i = len - 1; i >= 0; i--) { /* from the tail to the head; both ends glide */
        float x = PX(i), y = PY(i);
        u32 c = RGB(mix(0x34C759, 0x0A84C6, i * 256 / MAX(len, 1)));
        float x2 = i ? PX(i - 1) : x, y2 = i ? PY(i - 1) : y;
        if (i == len - 1) { x = lx + (x - lx) * f; y = ly + (y - ly) * f; }
        if (i == 1) { x2 = x + (x2 - x) * f; y2 = y + (y2 - y) * f; }
        if (i) { for (int k = 0; k < 4; k++) g_line(&u->c, x + (x2 - x) * (float)k / 4, y + (y2 - y) * (float)k / 4, x + (x2 - x) * (float)(k + 1) / 4, y + (y2 - y) * (float)(k + 1) / 4, h * 1.45f, RGB(mix(0x34C759, 0x0A84C6, (i * 4 - k) * 64 / MAX(len, 1)))); continue; }
        x = PX(1) + (x - PX(1)) * f; y = PY(1) + (y - PY(1)) * f;
        g_disc(&u->c, x, y, h * .84f, c);
        for (int k = -1; k <= 1; k += 2) { float ex = x + (float)DX[dir] * 3 + (float)(DY[dir] * k) * 4.4f, ey = y + (float)DY[dir] * 3 + (float)(DX[dir] * k) * 4.4f; g_disc(&u->c, ex, ey, 2.8f, 0xFFFFFFFF); g_disc(&u->c, ex + (float)DX[dir], ey + (float)DY[dir], 1.5f, 0xFF1D1D1F); }
    }
    const char *m = over ? "Game Over" : paused ? "Paused" : !started ? "Snake" : NULL;
    if (m) {
        struct rect r = R(u->w / 2 - 150, oy + bh / 2 - 52, 300, 104);
        g_shadow(&u->c, r, 26, 26, 6, T.dark ? 120 : 50);
        g_glass(&u->c, r, 26, GLASS_PANEL, T.dark);
        g_text_fit(&u->c, F_LARGE, R(r.x, r.y + 16, r.w, 36), m, T.text, 0);
        snprintf(t, sizeof t, over ? "%d points. Space starts a new game." : paused ? "Space continues." : "Steer with the arrow keys.", score);
        g_text_fit(&u->c, F_UI, R(r.x, r.y + 58, r.w, 24), t, T.muted, 0);
    } else u->moving = true;
}
int main(void) {
    char v[16];
    if (config_get("snake_best", v, sizeof v)) best = atoi(v);
    a = (struct app){.title = "Snake", .icon = "snake", .w = GW * CS + 40, .h = TOOL_H + GH * CS + 20, .flags = WIN_FIXED, .frame = frame, .tick = step, .tick_ms = 130};
    a.min_w = a.w; a.min_h = a.h;
    start();
    return app_run(&a);
}
