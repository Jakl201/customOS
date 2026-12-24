/* For atomic.cpp of libc++, not the file of Linux: sleep while *word is value, at most for a time; wake threads that sleep there. */
#pragma once
#include <time.h>
#include <xevyron/abi.h>
#define SYS_futex 0
#define FUTEX_WAIT_PRIVATE 0
#define FUTEX_WAKE_PRIVATE 1
static inline long syscall(int, const void *word, int what, int value, const struct timespec *t, int, int) {
    long r = what == FUTEX_WAIT_PRIVATE ? (long)SYS_futex_wait : (long)SYS_futex_wake;
    unsigned long ms = t ? (unsigned long)t->tv_sec * 1000 + (unsigned long)(t->tv_nsec + 999999) / 1000000 : 0;
    __asm__ volatile("syscall" : "+a"(r) : "D"(word), "S"((unsigned long)(unsigned)value), "d"(ms) : "rcx", "r11", "memory");
    return r;
}
