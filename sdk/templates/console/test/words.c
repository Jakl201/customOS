/* `xdev test` compiles this together with everything in src except main.c. 0 means: all is well. */
#include <xev.h>
#include "words.h"

static int failed;
#define CHECK(what) do { if (!(what)) { printf("%s:%d: not true: %s\n", __FILE__, __LINE__, #what); failed++; } } while (0)

int main(void) {
    CHECK(count_words("") == 0);
    CHECK(count_words("one") == 1);
    CHECK(count_words("  two   words ") == 2);
    CHECK(count_words("tabs\tand\nlines too") == 4);
    return failed != 0;
}
