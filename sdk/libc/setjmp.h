#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned long jmp_buf[8];
typedef jmp_buf sigjmp_buf;
#ifdef __clang__
__attribute__((returns_twice))
#endif
int setjmp(jmp_buf b);
__attribute__((noreturn)) void longjmp(jmp_buf b, int v);
#define _setjmp(b) setjmp(b)
#define _longjmp(b, v) longjmp(b, v)
#define sigsetjmp(b, save) setjmp(b)
#define siglongjmp(b, v) longjmp(b, v)
#ifdef __cplusplus
}
#endif
