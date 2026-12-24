#pragma once
#include <cpu.h>
#include <xevyron/boot.h>

typedef void (*irq_fn)(void *arg);

/* Allocate a CPU vector for a device; returns the vector or -1. */
#define VEC_KICK 0xF0          /* from other cores */
#define VEC_FLUSH 0xF1
int  irq_alloc(irq_fn fn, void *arg, const char *name);
/* Route a legacy ISA interrupt line to a freshly allocated vector. */
int  irq_isa(u8 line, irq_fn fn, void *arg, const char *name);
void irq_eoi(void);
u64  irq_count(int vec);
const char *irq_name(int vec);

void apic_init(void);
void apic_timer_start(u32 hz);
extern int timer_vector;
/* The same for the other cores */
void apic_init_cpu(void);
void apic_timer_start_cpu(void);
void apic_timer_mask(bool off);
void apic_send(u32 apic, u32 command);  /* a vector, or INIT, STARTUP and NMI with their bits */
extern u32 bsp_apic;                    /* the first core; devices interrupt this one */

/* Time */
void time_init(void);
u64  now_ns(void);             /* monotonic since boot */
i64  realtime(void);           /* unix seconds, UTC */
i64  realtime_ns(void);
int  realtime_set(i64 t);      /* until the next start; 0: ask the hardware clock again */
void udelay(u64 us);           /* busy wait */
u64  random_u64(void);
void random_bytes(void *out, size_t n);
void random_stir(u64 v);                        /* something that nobody outside can know exactly */

/* ACPI */
struct acpi_sdt { char sig[4]; u32 len; u8 rev, sum; char oem[6], oemtbl[8]; u32 oemrev, creator, crev; } PACKED;
void acpi_init(u64 rsdp);
bool acpi_has_battery(void);
extern int cpu_count;          /* present in the machine; cpus_online says how many are used */
extern u32 cpu_apic[];         /* their numbers */
u64  tsc_mhz(void);
struct acpi_sdt *acpi_find(const char *sig);
u16  acpi_pm_timer(u32 *mask); /* its port */
void acpi_tick(void);          /* 250 times a second */
void acpi_button_init(void);

/* The firmware, as far as it can still be called */
void efi_init(const struct boot_info *bi);
bool efi_failed(struct regs *r);               /* for the exception handler: true if it was the firmware's fault and the kernel goes on */
/* The computer starts from this partition from now on. Everything as the partition table says it, in sectors of the disk. */
int  efi_startup(const u8 guid[16], u32 part, u64 start, u64 sectors, bool first);
bool disk_partition(const u8 guid[16]);        /* is there one with this GUID? (disk.c) */
void iommu_off(void);
NORETURN void machine_shutdown(bool again); /* saves everything; again: and starts anew */
