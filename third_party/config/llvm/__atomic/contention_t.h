/* For Xevyron OS, in front of the file of the same name of libc++: what threads wait for has 32 bits, as on Linux. */
#ifndef XEV_CONTENTION_T_H
#define XEV_CONTENTION_T_H
#include <__atomic/support.h>
#include <__config>
#include <cstdint>
#define __linux__ 1
#include_next <__atomic/contention_t.h>
#undef __linux__
#endif
