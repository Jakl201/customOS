/* free: Memory usage. */
#include <nova.h>

int main(void) {
    struct sysinfo s;
    sysinfo(&s);
    printf("total %7lu KiB\nused  %7lu KiB\nfree  %7lu KiB\nkernel heap %lu KiB\n", s.mem_total >> 10, (s.mem_total - s.mem_free) >> 10, s.mem_free >> 10, s.kheap_bytes >> 10);
    return 0;
}
