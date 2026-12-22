#pragma once
#include <cpu.h>

typedef void (*irq_fn)(void *arg);

/* Allocate a CPU vector for a device; returns the vector or -1. */
int  irq_alloc(irq_fn fn, void *arg, const char *name);
/* Route a legacy ISA interrupt line to a freshly allocated vector. */
int  irq_isa(u8 line, irq_fn fn, void *arg, const char *name);
void irq_eoi(void);
u64  irq_count(int vec);
const char *irq_name(int vec);

void apic_init(void);
void apic_timer_start(u32 hz);
u32  apic_id(void);

/* Time */
void time_init(void);
u64  now_ns(void);             /* monotonic since boot */
i64  realtime(void);           /* unix seconds, UTC */
int  realtime_set(i64 t);      /* until the next start; 0: ask the hardware clock again */
void udelay(u64 us);           /* busy wait */
u64  random_u64(void);

/* ACPI */
struct acpi_sdt { char sig[4]; u32 len; u8 rev, sum; char oem[6], oemtbl[8]; u32 oemrev, creator, crev; } PACKED;
void acpi_init(u64 rsdp);
bool acpi_has_battery(void);
extern int cpu_count;          /* present in the machine; the kernel uses one */
u64  tsc_mhz(void);
struct acpi_sdt *acpi_find(const char *sig);
u16  acpi_pm_timer(u32 *mask); /* its port */
void acpi_tick(void);          /* 250 times a second */
void acpi_button_init(void);
void iommu_off(void);
NORETURN void machine_shutdown(bool again); /* saves everything; again: and starts anew */
