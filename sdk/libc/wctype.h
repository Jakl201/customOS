/* Classes of characters by the rules of Unicode. */
#pragma once
#include <locale.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef XEV_WINT
#define XEV_WINT
#ifdef __WINT_TYPE__ /* so that the compiler checks %lc */
typedef __WINT_TYPE__ wint_t;
#else
typedef int wint_t;
#endif
#endif
#ifndef WEOF
#define WEOF ((wint_t)-1)
#endif
typedef unsigned long wctype_t;
typedef const int *wctrans_t;
int iswalnum(wint_t c), iswalpha(wint_t c), iswblank(wint_t c), iswcntrl(wint_t c), iswdigit(wint_t c), iswgraph(wint_t c), iswlower(wint_t c), iswprint(wint_t c), iswpunct(wint_t c), iswspace(wint_t c), iswupper(wint_t c), iswxdigit(wint_t c);
wint_t towlower(wint_t c), towupper(wint_t c), towctrans(wint_t c, wctrans_t how);
wctype_t wctype(const char *name);
wctrans_t wctrans(const char *name);
int iswctype(wint_t c, wctype_t kind);
int iswalnum_l(wint_t c, locale_t l), iswalpha_l(wint_t c, locale_t l), iswblank_l(wint_t c, locale_t l), iswcntrl_l(wint_t c, locale_t l), iswdigit_l(wint_t c, locale_t l), iswgraph_l(wint_t c, locale_t l), iswlower_l(wint_t c, locale_t l), iswprint_l(wint_t c, locale_t l);
int iswpunct_l(wint_t c, locale_t l), iswspace_l(wint_t c, locale_t l), iswupper_l(wint_t c, locale_t l), iswxdigit_l(wint_t c, locale_t l), iswctype_l(wint_t c, wctype_t kind, locale_t l);
wint_t towlower_l(wint_t c, locale_t l), towupper_l(wint_t c, locale_t l);
#ifdef __cplusplus
}
#endif
