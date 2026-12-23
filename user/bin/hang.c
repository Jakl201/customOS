/* hang: Test program. Opens a window and then stops answering ("hang window"), gives the desktop work for some milliseconds, twice if wanted ("hang desktop MS [MS]"), crashes at the first key ("hang crash", or as an application of its own), or just spins. */
#include <gui.h>

static void frame(struct ui *u) { static u64 t; if (!t) t = clock_ms(); if (clock_ms() - t > 300) for (;;) sleep_ms(1000); app_redraw(); (void)u; }
static void fall(struct ui *u) { ui_titlebar(u, "Fragile"); if (u->key) *(volatile int *)8 = 1; }
static int desktop(int argc, char **argv) {
    struct port p;
    struct msg m = {.type = GUI_READ}, r; /* writing down its texts takes the desktop longest */
    int d = port_find("desktop"), n = 0;
    if (d < 0 || port_open(&p, NULL, 0)) die("hang: no desktop");
    m.d[1] = p.id;
    u64 t = 0;
    for (int i = 0; i < 9; i++) port_send(d, &m);
    while (n < 9 && !port_recv(p.fd, &r, 5000)) if (!n++) t = clock_ns(); /* from the first answer to the last one: eight times */
    float one = MAX((float)(clock_ns() - t) / 8e6f, .01f);
    for (int i = 2; i < argc; i++) {
        int k = 0;
        for (n = (int)((float)atoi(argv[i]) / one) + 1; k < n && !port_send(d, &m); k++) { } /* all at once, as many as fit */
        printf("busy for %d ms\n", (int)((float)k * one));
        flush();
        if (i + 1 < argc) sleep_ms(120);
    }
    return 0;
}
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "window")) { struct app a = {.title = "Hanging", .icon = "program", .w = 300, .h = 200, .frame = frame}; return app_run(&a); }
    if (argc > 1 && !strcmp(argv[1], "--widget")) return 1; /* one that does not work */
    if (getenv("APP_ID") || (argc > 1 && !strcmp(argv[1], "crash"))) { struct app a = {.title = "Fragile", .icon = "program", .w = 300, .h = 200, .frame = fall}; return app_run(&a); }
    if (argc > 2 && !strcmp(argv[1], "desktop")) return desktop(argc, argv);
    for (;;) { }
}
