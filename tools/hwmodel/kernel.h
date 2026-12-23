/* What kernel.c offers to the parts that belong to one driver. */
#pragma once
#include <dev.h>
#include <sched.h>
#include <klog.h>
#include <xevyron/errno.h>

#ifdef _WIN32
#define API __declspec(dllexport)
#else
#define API __attribute__((visibility("default")))
#endif
#define REGS 0x500000000000ull              /* where the registers of the device seem to be */
#define SCATTERED 0x600000000000ull         /* and buffers whose pages lie anywhere */

struct model { /* everything the hardware does is decided in Python */
    u32 (*read)(u64 off);
    void (*write)(u64 off, u32 v);
    void (*step)(u64 until);                /* let time pass until the next event of the model, at most until then */
    void (*log)(const char *text);
    void (*wrong)(const char *what);
};
extern struct model model;
extern API u64 shim_now;
extern API int shim_msi;
extern irq_fn handler;
extern void *handler_arg;
extern u64 (*others)(void);                 /* other threads, while the driver's own one sleeps; returns when they want to run again */
void drive(void);                           /* the thread that the driver has started */
