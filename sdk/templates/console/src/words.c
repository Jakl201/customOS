#include <xev.h>
#include "words.h"

int count_words(const char *s) {
    int n = 0;
    bool inside = false;
    for (; *s; s++) {
        if (isspace(*s)) inside = false;
        else if (!inside) { inside = true; n++; }
    }
    return n;
}
