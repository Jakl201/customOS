#ifndef XEV_ASSERT
#define XEV_ASSERT
#ifdef __cplusplus
extern "C"
#endif
void __assert_fail(const char *what, const char *file, int line);
#endif
#ifndef __cplusplus
#define static_assert _Static_assert
#endif
#undef assert
#ifdef NDEBUG
#define assert(x) ((void)0)
#else
#define assert(x) ((x) ? (void)0 : __assert_fail(#x, __FILE__, __LINE__))
#endif
