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

#define ASSERT(c) do { if (!(c)) panic("assertion failed: %s (%s:%d)", #c, __FILE__, __LINE__); } while (0)
