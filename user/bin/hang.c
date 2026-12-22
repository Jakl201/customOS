/* hang: Test program. Opens a window and then stops answering ("hang window"), or just spins. */
#include <gui.h>

static void frame(struct ui *u) { static u64 t; if (!t) t = clock_ms(); if (clock_ms() - t > 300) for (;;) sleep_ms(1000); app_redraw(); (void)u; }
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "window")) { struct app a = {.title = "Hanging", .icon = "program", .w = 300, .h = 200, .frame = frame}; return app_run(&a); }
    for (;;) { }
}
