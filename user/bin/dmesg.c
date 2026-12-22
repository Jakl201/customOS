/* dmesg: Show the kernel log. */
#include <nova.h>

int main(void) { char *b = malloc(65536); i64 n = SC(klog, b, 65536); if (n > 0) puts_n(b, (size_t)n); return 0; }
