#pragma once
#include <xevyron/errno.h>
int *__errno(void); /* each thread has its own */
#define errno (*__errno())
