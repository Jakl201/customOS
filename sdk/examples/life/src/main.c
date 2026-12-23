/* @NAME@: the Game of Life in the Terminal. The same source runs on every system with POSIX. */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "world.h"

static struct termios before;
static void restore(void) { tcsetattr(STDIN_FILENO, TCSANOW, &before); printf("\033[0m\033[?25h\n"); }
static void fill(struct world *x) { for (int i = 0; i < x->w * x->h; i++) x->cell[i] = rand() % 4 == 0; }

int main(void) {
    struct winsize s;
    struct termios raw;
    struct world x;
    int running = 1, steps = 0;
    if (tcgetattr(STDIN_FILENO, &before) || ioctl(STDOUT_FILENO, TIOCGWINSZ, &s)) { fprintf(stderr, "this needs a terminal\n"); return 1; }
    atexit(restore);
    raw = before;
    cfmakeraw(&raw);
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    if (world_new(&x, s.ws_col, (s.ws_row - 1) * 2)) return 1; /* two cells above each other in one character */
    srand((unsigned)time(NULL));
    fill(&x);
    printf("\033[2J\033[?25l");
    for (;;) {
        struct pollfd key = {STDIN_FILENO, POLLIN, 0};
        printf("\033[H");
        for (int i = 0; i < x.h; i += 2) {
            for (int j = 0; j < x.w; j++) { int up = x.cell[i * x.w + j], down = x.cell[(i + 1) * x.w + j]; fputs(up && down ? "\xE2\x96\x88" : up ? "\xE2\x96\x80" : down ? "\xE2\x96\x84" : " ", stdout); }
            printf("\r\n");
        }
        printf("\033[7m Step %d, %d alive   Space: %s   R: again   Q: quit \033[0m\033[K", steps, world_count(&x), running ? "pause" : "go on");
        fflush(stdout);
        if (poll(&key, 1, running ? 80 : -1) > 0) {
            char c;
            if (read(STDIN_FILENO, &c, 1) != 1 || c == 'q' || c == 'Q' || c == 3) break;
            if (c == ' ') running = !running;
            if (c == 'r' || c == 'R') { fill(&x); steps = 0; }
        }
        if (running) { world_step(&x); steps++; }
    }
    world_free(&x);
    return 0;
}
