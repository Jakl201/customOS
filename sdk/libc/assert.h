#ifndef XEV_ASSERT
#define XEV_ASSERT
void __assert_fail(const char *what, const char *file, int line);
#endif
#define static_assert _Static_assert
#undef assert
#ifdef NDEBUG
#define assert(x) ((void)0)
#else
#define assert(x) ((x) ? (void)0 : __assert_fail(#x, __FILE__, __LINE__))
#endif
