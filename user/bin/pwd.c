/* pwd: Print the working directory. */
#include <nova.h>

int main(void) { char b[PATH_MAX]; getcwd(b, sizeof b); printf("%s\n", b); return 0; }
