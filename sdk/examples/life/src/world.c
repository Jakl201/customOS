/* The rules. Nothing here knows about a screen, so that test/world.c can try it. */
#include <stdlib.h>
#include <string.h>
#include "world.h"

int world_new(struct world *x, int w, int h) { x->w = w; x->h = h; x->cell = calloc((size_t)w, (size_t)h); return x->cell ? 0 : -1; }
void world_free(struct world *x) { free(x->cell); x->cell = NULL; }
int world_count(const struct world *x) { int n = 0; for (int i = 0; i < x->w * x->h; i++) n += x->cell[i]; return n; }
void world_step(struct world *x) {
    unsigned char *next = malloc((size_t)(x->w * x->h));
    if (!next) return;
    for (int i = 0; i < x->h; i++) for (int j = 0; j < x->w; j++) {
        int n = 0;
        for (int a = -1; a <= 1; a++) for (int b = -1; b <= 1; b++)
            if (a || b) n += x->cell[(i + a + x->h) % x->h * x->w + (j + b + x->w) % x->w];
        next[i * x->w + j] = n == 3 || (n == 2 && x->cell[i * x->w + j]);
    }
    memcpy(x->cell, next, (size_t)(x->w * x->h));
    free(next);
}
