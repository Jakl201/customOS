/* @NAME@: keep the ball in the air. The arrow keys or the pointer move the bat. */
#include <gui.h>

#define W 480
#define H 360
#define BAT 90
static float x = W / 2, y = 120, vx = 0.16f, vy = 0.12f, bat = W / 2; /* speed: points in a millisecond */
static int score, best;
static bool playing;
static u64 last;

static void start(void) { x = W / 2; y = 120; vx = vx < 0 ? -0.16f : 0.16f; vy = 0.12f; score = 0; playing = true; }
static void move(float ms) {
    x += vx * ms; y += vy * ms;
    if (x < 12 || x > W - 12) { vx = -vx; x = CLAMP(x, 12.f, (float)W - 12); }
    if (y < TITLE_H + 12 && vy < 0) vy = -vy;
    if (y > H - 44 && y < H - 24 && vy > 0 && fabs((double)(x - bat)) < BAT / 2 + 8) { /* hit: a little faster every time, and to the side it was hit at */
        vy = -vy * 1.04f; vx += (x - bat) * 0.002f;
        best = MAX(best, ++score);
        sound_play(SND_POP);
    }
    if (y > H + 20) { playing = false; sound_play(SND_NOTE); }
}
static void frame(struct ui *u) {
    char s[64];
    float ms = last ? (float)MIN(u->now - last, 40) : 0;
    last = u->now;
    if (u->key == ' ' || u->ch == ' ' || u->pressed) { if (!playing) start(); }
    if (u->key == KEY_LEFT) bat -= 40;
    if (u->key == KEY_RIGHT) bat += 40;
    if (u->mx >= 0 && !u->key) bat += ((float)u->mx - bat) * 0.4f;
    bat = CLAMP(bat, (float)BAT / 2, (float)W - BAT / 2);
    if (playing) { move(ms); u->moving = true; } /* moving: another frame at once, instead of waiting for input */
    ui_titlebar(u, "@NAME@");
    snprintf(s, sizeof s, "%d      Best %d", score, best);
    g_text_fit(&u->c, F_BOLD, R(0, TITLE_H, W, 24), s, T.muted, 0);
    g_rrectf(&u->c, bat - BAT / 2, H - 32, BAT, 10, 5, T.accent);
    g_disc(&u->c, x, y, 10, 0xFFF2437F);
    if (!playing) g_text_fit(&u->c, F_TITLE, R(0, H / 2 - 16, W, 32), "Click or press Space", T.text, 0);
}

int main(void) {
    static struct app a = {.title = "@NAME@", .icon = "app:@ID@", .w = W, .h = H, .flags = WIN_FIXED, .frame = frame};
    return app_run(&a);
}
