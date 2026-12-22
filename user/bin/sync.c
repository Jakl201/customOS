/* sync: Write all cached data to disk. */
#include <nova.h>

int main(void) { int e = sync(); if (e) die("sync: %s", strerror(e)); return 0; }
