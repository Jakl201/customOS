#pragma once
#include <stddef.h>
struct world { int w, h; unsigned char *cell; }; /* the edges are connected with each other */
int world_new(struct world *x, int w, int h);    /* 0, or -1 without memory */
void world_free(struct world *x);
void world_step(struct world *x);
int world_count(const struct world *x);
