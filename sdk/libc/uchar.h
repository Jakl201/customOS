#pragma once
#include <wchar.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef __cplusplus
typedef unsigned short char16_t;
typedef unsigned char32_t;
#endif
size_t mbrtoc16(char16_t *c, const char *s, size_t n, mbstate_t *st), c16rtomb(char *s, char16_t c, mbstate_t *st), mbrtoc32(char32_t *c, const char *s, size_t n, mbstate_t *st), c32rtomb(char *s, char32_t c, mbstate_t *st);
#ifdef __cplusplus
}
#endif
