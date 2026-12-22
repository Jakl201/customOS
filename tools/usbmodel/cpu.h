/* Takes the place of kernel/include/cpu.h when the USB driver runs in tools/usbmodel instead of the kernel. */
#pragma once
#include <nova/types.h>
struct regs { u64 rsp; };
u32  mmio_read(const volatile void *p);
void mmio_write(volatile void *p, u32 v);
u64  irq_save(void);
void irq_restore(u64 f);
static inline void barrier(void) { __asm__ volatile("" ::: "memory"); }
static inline void mfence(void) { barrier(); }
