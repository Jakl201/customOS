/* disks: The drives of this computer and what is on them. */
#include <drives.h>

int main(void) {
    static struct drive d[16];
    int n = drives_load(d, (int)ARRAY_LEN(d));
    if (n < 0) die("disks: %s", strerror(n));
    if (!n) puts_n("No drives were found.\n", 22);
    for (int i = 0; i < n; i++) {
        char size[24], what[80];
        format_size(size, sizeof size, d[i].d.sectors * 512);
        drive_contents(what, sizeof what, &d[i]);
        printf("%s  %s, %s, %s%s%s\n", d[i].d.name, drive_name(&d[i]), size, d[i].d.bus == DISK_NVME ? "NVMe" : d[i].d.bus == DISK_USB ? "USB" : "SATA", d[i].d.flags & DISK_IN_USE ? ", in use" : "", d[i].d.flags & DISK_SOURCE ? ", this system was started from it" : "");
        printf("    %s\n", what);
        for (int k = 0; k < d[i].count; k++) { drive_volume(what, sizeof what, &d[i].vol[k]); printf("    %d: %s\n", k + 1, what); }
    }
    return 0;
}
