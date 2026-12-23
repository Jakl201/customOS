/* sync: Write all cached data to disk. */
#include <xev.h>

int main(void) { int e = sync(); if (e) die("sync: %s", strerror(e)); return 0; }
