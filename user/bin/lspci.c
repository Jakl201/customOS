/* lspci: PCI devices and their drivers. */
#include <nova.h>

int main(void) {
    static struct pciinfo p[64];
    int n = (int)SC(pcilist, p, 64);
    for (int i = 0; i < n; i++) printf("%02x:%02x.%x %04x:%04x class %02x%02x%02x  %s\n", p[i].bus, p[i].dev, p[i].fn, p[i].vendor, p[i].device, p[i].cls, p[i].sub, p[i].prog, p[i].driver[0] ? p[i].driver : "-");
    return 0;
}
