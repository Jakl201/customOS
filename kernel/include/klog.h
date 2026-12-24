#pragma once
#include <xevyron/types.h>
#include <string.h>

void klog(const char *fmt, ...) PRINTF(1, 2);
NORETURN void panic(const char *fmt, ...) PRINTF(1, 2);
void panic_regs(const char *what, const void *regs);
size_t klog_read(char *buf, size_t cap, u64 *from);
void klog_screen(bool on);  /* mirror the log to the boot framebuffer console */
void klog_show(void);       /* the same, and what has been written so far as well */
bool cmdline_get(const char *key, char *out, size_t cap); /* an option from boot.cfg, "key" or "key=value" */

/* The drive test (key D at the start): every step is on the screen before it is taken, so the last line says where a computer has stopped. */
extern bool drive_test;
void drive_step(const char *fmt, ...) PRINTF(1, 2);
#define STEP(...) do { if (drive_test) drive_step(__VA_ARGS__); } while (0)

#define ASSERT(c) do { if (!(c)) panic("assertion failed: %s (%s:%d)", #c, __FILE__, __LINE__); } while (0)
