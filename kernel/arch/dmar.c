/* DMA and interrupt remapping (Intel VT-d). Firmware may use it to protect itself from devices and leave it on until an
 * operating system takes over. The drivers here give devices physical addresses and plain interrupt messages, so both have
 * to be off before the first device is started. */
#include <irq.h>
#include <mm.h>
#include <klog.h>

enum { GCMD = 0x18, GSTS = 0x1C, PMEN = 0x64 };
#define DMA_ON (1u << 31)
#define IRQ_ON (1u << 25)
#define ONCE 0x69000000u                    /* commands that must not be repeated when the register is written */

static bool wait_clear(volatile u8 *r, u32 reg, u32 bit) {
    for (int i = 0; i < 100000; i++, udelay(1)) if (!(mmio_read(r + reg) & bit)) return true;
    return false;
}
void iommu_off(void) {
    struct acpi_sdt *t = acpi_find("DMAR");
    if (!t) return;
    for (u8 *p = (u8 *)t + 48, *end = (u8 *)t + t->len; p + 16 <= end && *(u16 *)(p + 2) >= 4; p += *(u16 *)(p + 2)) {
        volatile u8 *r = *(u16 *)p == 0 ? vmm_map_mmio(*(u64 *)(p + 8), PAGE_SIZE, PTE_UC) : NULL; /* type 0: a remapping unit */
        u32 was = r ? mmio_read(r + GSTS) : ~0u;
        bool ok = true, regions;
        if (was == ~0u) continue;
        for (u32 bit = DMA_ON; bit; bit = bit == DMA_ON ? IRQ_ON : 0) {  /* one change at a time */
            u32 now = mmio_read(r + GSTS);
            if (!(now & bit)) continue;
            mmio_write(r + GCMD, now & ~ONCE & ~bit);
            ok &= wait_clear(r, GSTS, bit);
        }
        if ((regions = mmio_read(r + PMEN) & 1)) { mmio_write(r + PMEN, 0); ok &= wait_clear(r, PMEN, 1); } /* memory no device may touch */
        if (was & (DMA_ON | IRQ_ON) || regions)
            klog("dmar: %s%s%s%s\n", ok ? "switched off:" : "does not switch off:", was & DMA_ON ? " DMA remapping" : "", was & IRQ_ON ? " interrupt remapping" : "", regions ? " protected memory" : "");
    }
}
