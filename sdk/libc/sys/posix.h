/* Included by all headers that <xev.h> cannot be combined with. */
#pragma once
#ifdef XEV_H
#ifndef XEV_RAW
#error "a source file includes either <xev.h> or headers such as <unistd.h> and <sys/stat.h>: they give the same names other meanings"
#endif
#endif
#define XEV_POSIX
#include <sys/types.h>
