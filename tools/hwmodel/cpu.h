/* Takes the place of kernel/include/cpu.h when a driver runs in tools/hwmodel instead of the kernel. */
#pragma once
#include <xevyron/types.h>
struct regs { u64 rsp; };
extern struct cpu_info { bool hypervisor; } cpu;
struct percpu;
struct thread;
struct thread *this_thread(void);
u32  mmio_read(const volatile void *p);
void mmio_write(volatile void *p, u32 v);
void mmio_write8(volatile void *p, u8 v);
u32  inl(u16 port);
void outl(u16 port, u32 v);
u64  irq_save(void);
void irq_restore(u64 f);
static inline void barrier(void) { __asm__ volatile("" ::: "memory"); }
static inline void mfence(void) { barrier(); }
