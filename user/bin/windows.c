/* windows: List the open windows, topmost first; with -l what the active one shows, with -f how fast the desktop draws. windows [-l [ID] | -f] */
#include <gui.h>

int main(int argc, char **argv) {
    struct port p;
    struct msg m = {.type = GUI_LIST}, w[64];
    int d = port_find("desktop"), n = 0, id = argc > 2 ? atoi(argv[2]) : -1, x = 0, y = 0;
    bool look = argc > 1 && !strcmp(argv[1], "-l");
    bool frames = argc > 1 && !strcmp(argv[1], "-f");
    if (argc > 1 && !look && !frames) die("usage: windows [-l [ID] | -f]   ID 0 is the menu bar, the Dock and the desktop, which also names the widgets");
    if (d < 0) die("windows: the desktop is not running");
    port_open(&p, NULL, 0);
    m.d[0] = p.id;
    if (frames) {
        m.type = GUI_FRAMES;
        port_send(d, &m);
        if (port_recv(p.fd, &m, 3000)) die("windows: no answer");
        printf("%d frames in %.1f s, %.1f ms each, longest %.1f ms\n", m.d[0], m.d[3] / 1000., m.d[1] / 1000., m.d[2] / 1000.);
        return 0;
    }
    while (port_send(d, &m) == -EAGAIN) sleep_ms(5); /* it has a lot to do */
    while (n < 64 && !port_recv(p.fd, &w[n], 2000) && w[n].type == GUI_WINDOW && w[n].d[0]) n++;
    if (!look) {
        for (int i = 0; i < n; i++)
            printf("%d pid=%d %d,%d %dx%d %s%s%s%s%s%s \"%s\"\n", w[i].d[0], w[i].d[1], w[i].d[2], w[i].d[3], w[i].d[4], w[i].d[5], w[i].d[6] & WS_FOCUS ? "focused" : "-",
                w[i].d[6] & WS_MIN ? " minimized" : "", w[i].d[6] & WS_MAX ? " maximized" : "", w[i].d[6] & WS_SNAP ? " snapped" : "", w[i].d[6] & WS_MOVES ? " moving" : "", w[i].d[6] & WS_FULL ? " full" : "", w[i].s + 28);
        return 0;
    }
    int k = -1;
    for (int i = 0; i < n; i++) if (id < 0 ? w[i].d[6] & WS_FOCUS : w[i].d[0] == id) k = i;
    if (id < 0 && k < 0) die("windows: there is no active window"); /* any other number may be that of a widget, which is not in the list */
    if (k >= 0) { id = w[k].d[0]; x = w[k].d[2]; y = w[k].d[3]; }
    unlink(READ_FILE); /* the program that answers may belong to another user */
    int fd = open(READ_FILE, O_WRONLY | O_CREAT);
    if (fd >= 0) close(fd);
    chmod(READ_FILE, 0666);
    m = (struct msg){.type = GUI_READ};
    m.d[0] = id; m.d[1] = p.id;
    port_send(d, &m);
    if (port_recv(p.fd, &m, 3000)) die("windows: no answer");
    char *t = (char *)read_file(READ_FILE, NULL);
    for (char *l = t, *e; l && *l; l = e) { /* positions on the screen instead of in the window */
        if (!(e = strchr(l, '\n'))) break;
        *e++ = 0;
        char *s = l;
        int px = atoi(s), py = atoi((s = strchr(s, ' ') + 1));
        printf("%d %d%s\n", px + x, py + y, strchr(s, ' '));
    }
    return 0;
}
