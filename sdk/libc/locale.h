/* There is one locale, "C": a point in numbers, texts in UTF-8. */
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define LC_ALL 0
#define LC_COLLATE 1
#define LC_CTYPE 2
#define LC_MONETARY 3
#define LC_NUMERIC 4
#define LC_TIME 5
#define LC_MESSAGES 6
#define LC_COLLATE_MASK (1 << LC_COLLATE)
#define LC_CTYPE_MASK (1 << LC_CTYPE)
#define LC_MONETARY_MASK (1 << LC_MONETARY)
#define LC_NUMERIC_MASK (1 << LC_NUMERIC)
#define LC_TIME_MASK (1 << LC_TIME)
#define LC_MESSAGES_MASK (1 << LC_MESSAGES)
#define LC_ALL_MASK 126
struct lconv {
    char *decimal_point, *thousands_sep, *grouping, *int_curr_symbol, *currency_symbol, *mon_decimal_point, *mon_thousands_sep, *mon_grouping, *positive_sign, *negative_sign;
    char int_frac_digits, frac_digits, p_cs_precedes, p_sep_by_space, n_cs_precedes, n_sep_by_space, p_sign_posn, n_sign_posn, int_p_cs_precedes, int_p_sep_by_space, int_n_cs_precedes, int_n_sep_by_space, int_p_sign_posn, int_n_sign_posn;
};
typedef struct xev_locale *locale_t;
#define LC_GLOBAL_LOCALE ((locale_t)-1)
char *setlocale(int category, const char *name); /* "", "C", "POSIX" and "C.UTF-8"; NULL for all others */
struct lconv *localeconv(void);
locale_t newlocale(int mask, const char *name, locale_t base), duplocale(locale_t l), uselocale(locale_t l); /* uselocale: for this thread; 0 only asks */
void freelocale(locale_t l);
#ifdef __cplusplus
}
#endif
