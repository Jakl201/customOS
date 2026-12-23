/* The picture on the screen while the system starts: the logo and a slim progress bar on black.
 * The boot loader draws it, the kernel moves the bar on, and the desktop fades in from the same black. */
#pragma once
#include <xevyron/types.h>
#include <font8x16.h>

struct splash { u32 *fb; u32 width, height, stride; bool rgbx; };  /* stride in pixels */

static inline u32 splash_px(const struct splash *s, u32 rgb) { return s->rgbx ? (rgb & 0xFF00) | (rgb >> 16 & 0xFF) | (rgb & 0xFF) << 16 : rgb; }
static inline u32 splash_mix(u32 bg, u32 fg, u32 a) {
    u32 c = 0;
    for (int k = 0; k < 24; k += 8) c |= (((fg >> k & 255) * a + (bg >> k & 255) * (255 - a)) / 255) << k;
    return c;
}
static inline void splash_logo(const struct splash *s) {
    for (u32 y = 0; y < s->height; y++) for (u32 x = 0; x < s->width; x++) s->fb[y * s->stride + x] = 0;
    u32 lx = (s->width - LOGO_W) / 2, ly = s->height * 2 / 5 - LOGO_H / 2;
    for (u32 y = 0; y < LOGO_H; y++)
        for (u32 x = 0; x < LOGO_W; x++) if (logo[y * LOGO_W + x]) s->fb[(ly + y) * s->stride + lx + x] = splash_px(s, splash_mix(0, 0xF5F7FA, logo[y * LOGO_W + x]));
}
static inline void splash_bar(const struct splash *s, u32 percent) {
    u32 w = 220, left = (s->width - w) / 2, top = s->height * 2 / 3, on = w * percent / 100;
    for (u32 y = 0; y < 5; y++) { /* the outer rows are shorter: round ends */
        u32 in = y == 0 || y == 4 ? 2 : y == 1 || y == 3 ? 1 : 0;
        for (u32 x = in; x < w - in; x++) s->fb[(top + y) * s->stride + left + x] = splash_px(s, x < on ? 0xF5F7FA : 0x3A3C42);
    }
}
