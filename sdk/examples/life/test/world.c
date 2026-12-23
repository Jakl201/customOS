/* A glider is the same after four steps, one place further down and to the right. */
#include <assert.h>
#include <string.h>
#include "world.h"

int main(void) {
    static const char *const glider[] = {".x.", "..x", "xxx"};
    struct world x;
    assert(!world_new(&x, 8, 8));
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) x.cell[i * 8 + j] = glider[i][j] == 'x';
    for (int i = 0; i < 4; i++) { assert(world_count(&x) == 5); world_step(&x); }
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) assert(x.cell[(i + 1) * 8 + j + 1] == (glider[i][j] == 'x'));
    world_free(&x);
    return 0;
}
