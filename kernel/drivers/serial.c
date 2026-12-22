/* 16550 UART on COM1: kernel log output and the serial console. */
#include <dev.h>
#include <vfs.h>

#define COM1 0x3F8
static bool present;

void serial_init(void) {
    outb(COM1 + 1, 0);
    outb(COM1 + 3, 0x80);
    outb(COM1, 1);          /* 115200 baud */
    outb(COM1 + 1, 0);
    outb(COM1 + 3, 3);      /* 8n1 */
    outb(COM1 + 2, 0xC7);   /* FIFO on */
    outb(COM1 + 4, 0x0B);
    outb(COM1 + 7, 0x5A);   /* scratch register tells us whether a UART exists */
    present = inb(COM1 + 7) == 0x5A;
}
void serial_putc(char c) {
    if (!present) return;
    for (int i = 0; i < 100000 && !(inb(COM1 + 5) & 0x20); i++) cpu_relax();
    outb(COM1, (u8)c);
}
static void serial_irq(void *arg) {
    (void)arg;
    for (int i = 0; i < 256 && inb(COM1 + 5) & 1; i++) tty_console_input((char)inb(COM1));
}
void serial_enable_irq(void) {
    if (!present) return;
    irq_isa(4, serial_irq, NULL, "serial");
    outb(COM1 + 1, 1);
}
