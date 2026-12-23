/* For xcc. Other compilers bring their own. The layout is that of the System V ABI, so that lists can be handed to the library. */
#pragma once
typedef struct { unsigned gp, fp; char *stack, *saved; } va_list[1];
#define va_start(ap, last) __va_start(ap)
#define va_end(ap) ((void)0)
#define va_copy(to, from) ((void)(*(to) = *(from)))
#define va_arg(ap, type) (*(type *)__va_next(ap, __va_class(type), sizeof(type)))
static inline void *__va_next(va_list ap, int cls, unsigned long size) {
    unsigned n = (unsigned)((size + 7) / 8 * 8);
    char *p;
    if (cls == 0 && ap->gp + n <= 48) { p = ap->saved + ap->gp; ap->gp += n; return p; }
    if (cls == 1 && ap->fp + 16 <= 176) { p = ap->saved + ap->fp; ap->fp += 16; return p; }
    p = ap->stack;
    ap->stack += n;
    return p;
}
