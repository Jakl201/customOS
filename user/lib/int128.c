/* What the compiler calls for whole numbers of 128 bits. */
#include <xev.h>
typedef unsigned __int128 u128;
typedef __int128 i128;
u128 __udivmodti4(u128 a, u128 b, u128 *rest) {
    u64 ah = (u64)(a >> 64), al = (u64)a, bh = (u64)(b >> 64), bl = (u64)b;
    if (a < b) { if (rest) *rest = a; return 0; }
    if (!bh) { /* the processor divides 128 by 64 bits, when the result has no more than 64 */
        u64 qh = ah / bl, r = ah % bl, ql;
        __asm__("divq %4" : "=a"(ql), "=d"(r) : "a"(al), "d"(r), "r"(bl) : "cc");
        if (rest) *rest = r;
        return (u128)qh << 64 | ql;
    }
    u64 q = 0;
    int n = __builtin_clzll(bh) - __builtin_clzll(ah);
    b <<= n;
    for (; n >= 0; n--, b >>= 1) { q <<= 1; if (a >= b) { a -= b; q |= 1; } }
    if (rest) *rest = a;
    return q;
}
u128 __udivti3(u128 a, u128 b) { return __udivmodti4(a, b, NULL); }
u128 __umodti3(u128 a, u128 b) { u128 r; __udivmodti4(a, b, &r); return r; }
i128 __divti3(i128 a, i128 b) { u128 q = __udivmodti4(a < 0 ? -(u128)a : (u128)a, b < 0 ? -(u128)b : (u128)b, NULL); return (i128)((a < 0) != (b < 0) ? -q : q); }
i128 __modti3(i128 a, i128 b) { u128 r; __udivmodti4(a < 0 ? -(u128)a : (u128)a, b < 0 ? -(u128)b : (u128)b, &r); return (i128)(a < 0 ? -r : r); }
i128 __muloti4(i128 a, i128 b, int *over) {
    i128 r = (i128)((u128)a * (u128)b), least = (i128)((u128)1 << 127);
    *over = a && ((a == -1 && b == least) || (b == -1 && a == least) || __divti3(r, a) != b);
    return r;
}
/* To floating point: the highest 64 bits, and one more bit that says whether something is below them, so that it is rounded once. */
static double to_double(u128 a) {
    if (!(a >> 64)) return (double)(u64)a;
    int n = 64 - __builtin_clzll((u64)(a >> 64));
    u64 top = (u64)(a >> n) | ((a & (((u128)1 << n) - 1)) != 0);
    union { u64 u; double d; } scale = {.u = (u64)(1023 + n) << 52};
    return (double)top * scale.d;
}
static float to_float(u128 a) {
    if (!(a >> 64)) return (float)(u64)a;
    int n = 64 - __builtin_clzll((u64)(a >> 64));
    u64 top = (u64)(a >> n) | ((a & (((u128)1 << n) - 1)) != 0);
    union { u32 u; float f; } scale = {.u = (u32)(127 + MIN(n, 64)) << 23};
    return (float)top * scale.f;
}
double __floatuntidf(u128 a) { return to_double(a); }
double __floattidf(i128 a) { return a < 0 ? -to_double(-(u128)a) : to_double((u128)a); }
float __floatuntisf(u128 a) { return to_float(a); }
float __floattisf(i128 a) { return a < 0 ? -to_float(-(u128)a) : to_float((u128)a); }
u128 __fixunsdfti(double d) {
    union { double d; u64 u; } v = {.d = d};
    int e = (int)(v.u >> 52 & 0x7FF) - 1023;
    u64 m = (v.u & ((1ull << 52) - 1)) | 1ull << 52;
    if (v.u >> 63 || e < 0) return 0;
    if (e >= 128) return ~(u128)0;
    return e < 52 ? (u128)(m >> (52 - e)) : (u128)m << (e - 52);
}
i128 __fixdfti(double d) { u128 most = ~(u128)0 >> 1, u = __fixunsdfti(d < 0 ? -d : d); return d < 0 ? u > most ? (i128)(most + 1) : -(i128)u : u > most ? (i128)most : (i128)u; }
u128 __fixunssfti(float f) { return __fixunsdfti(f); }
i128 __fixsfti(float f) { return __fixdfti(f); }
