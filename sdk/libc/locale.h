/* There is one locale, "C": a point in numbers, texts in UTF-8. */
#pragma once
enum { LC_ALL, LC_COLLATE, LC_CTYPE, LC_MONETARY, LC_NUMERIC, LC_TIME, LC_MESSAGES };
struct lconv { char *decimal_point, *thousands_sep, *grouping, *currency_symbol, *int_curr_symbol; };
char *setlocale(int category, const char *name); /* "", "C" and "POSIX"; NULL for all others */
struct lconv *localeconv(void);
