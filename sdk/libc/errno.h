#pragma once
#include <xevyron/errno.h>
#ifdef __cplusplus
extern "C" {
#endif
int *__errno(void); /* each thread has its own */
#define errno (*__errno())
#define __ELASTERROR 255 /* for libc++: there are none above */
#ifdef __cplusplus
}
#endif
