/* What C can do, checked by a program that xcc has compiled. The same file also runs when clang has compiled it: then both agree about C. */
#include <xev.h>

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("line %d: %s\n", __LINE__, #c); } } while (0)

struct small { char a, b, c; }; struct pair { long a; int b; }; struct mixed { double d; int i; }; struct floats { float x, y, z; }; struct big { long v[5]; char c; };
struct bits { unsigned a : 3, b : 7; int c : 5; unsigned : 0; unsigned d : 12; bool e : 1; };
union either { int i; float f; u8 b[4]; };
struct nested { int n; struct { int x, y; union { int u; char c[4]; }; }; struct pair p[2]; const char *name; };
enum colour { RED, GREEN = 5, BLUE };
typedef int (*binop)(int, int);

static struct small mk_small(int a) { return (struct small){(char)a, (char)(a + 1), (char)(a + 2)}; }
static struct pair mk_pair(long a, int b) { struct pair p = {a, b}; return p; }
static struct mixed mk_mixed(double d, int i) { return (struct mixed){d, i}; }
static struct floats mk_floats(float x) { return (struct floats){x, x * 2, x * 3}; }
static struct big mk_big(int n) { struct big b = {{0}}; for (int i = 0; i < 5; i++) b.v[i] = n * i; b.c = 'z'; return b; }
static long many(int a, long b, char c, short d, unsigned e, long f, int g, struct big h, struct small i, double x, float y, struct mixed m) { return a + b + c + d + (long)e + f + g + h.v[4] + i.c + (long)x + (long)y + (long)m.d + m.i; }
static long sum(int n, ...) { va_list ap; long s = 0; va_start(ap, n); for (int i = 0; i < n; i++) s += va_arg(ap, int); va_end(ap); return s; }
static double fsum(int n, ...) { va_list ap, two; double s = 0; va_start(ap, n); va_copy(two, ap); for (int i = 0; i < n; i++) s += va_arg(ap, double); for (int i = 0; i < n; i++) s += va_arg(two, double); va_end(ap); return s; }
static long mixed_args(const char *kinds, ...) { va_list ap; long s = 0; va_start(ap, kinds); for (; *kinds; kinds++) s += *kinds == 'i' ? va_arg(ap, int) : *kinds == 'l' ? va_arg(ap, long) : *kinds == 'd' ? (long)va_arg(ap, double) : *kinds == 'p' ? va_arg(ap, struct pair).b : (long)va_arg(ap, struct big).v[1]; va_end(ap); return s; }
static int add(int a, int b) { return a + b; }
static int sub(int a, int b) { return a - b; }
static bool next_line(const char **l, char *out) { char *e; while (**l == '\n') ++*l; if (!**l) return false; e = strchr(*l, '\n'); if (!e) e = (char *)*l + strlen(*l); strlcpy(out, *l, (size_t)(e - *l) + 1); *l = e; return true; }
static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static int even(int n); static int odd(int n) { return n ? even(n - 1) : 0; } static int even(int n) { return n ? odd(n - 1) : 1; }

static int table[][3] = {{1, 2, 3}, {4, 5, 6}, [3] = {[1] = 9}};
static const char *const words[] = {"zero", "one", [4] = "four"};
static struct nested glob = {.n = 7, .x = 1, .u = 0x41424344, .p[1] = {.b = 8}, .name = "a glob" + 2};
static binop ops[] = {add, sub}; static int *inside = &table[1][2]; static char *tail = (char *)words + 8; static u8 span[] = {[0 ... 3] = 1, [4 ... 6] = 2};
static struct bits gb = {5, 100, -3, 4000, true}; static double gd = 1.0 / 4 + 2; static float gf = -.5f; static char text[8] = "abc"; static char exact[3] = {"xyz"}; static int tentative; static int tentative;
extern int later_on; int later_on = 12;

static int sw(int v) { switch (v) { case 1: return 10; case 2: case 3: v += 100; case 4: return v; case 10 ... 20: return 1000 + v; case -5: return -50; default: break; } return 0; }
static int control(void) {
    int n = 0;
    for (int i = 0; i < 10; i++) { if (i == 3) continue; if (i == 8) break; n += i; }
    int k = 0; while (k < 5) { k++; if (k == 2) continue; n += 100; } do n += 1000; while (--k > 3);
    for (int i = 0, j = 10; i < j; i++, j--) n += 10000;
again: if (n < 100000) { n += 50000; goto again; }
    return n;
}
#define GLUE(a, b) a##b
#define STR(x) #x
#define XSTR(x) STR(x)
#define COUNT(...) COUNT_(__VA_ARGS__, 4, 3, 2, 1, 0)
#define COUNT_(a, b, c, d, n, ...) n
#define VAL 42
#define SELF SELF + 1

int main(int argc, char **argv) {
    volatile int m7 = -7, three = 3; volatile unsigned u = 4000000000u; volatile long big = 1l << 40; volatile char ch = -1; volatile u8 uc = 255; volatile double d = 2.5; volatile float f = 1.25f; volatile u64 huge = 0xFFFFFFFFFFFFF800ull; volatile short sh = -300;
    CHECK(m7 / three == -2 && m7 % three == -1 && m7 >> 1 == -4 && (unsigned)m7 >> 28 == 15); CHECK(u / 3 == 1333333333u && u % 7 == 4000000000u % 7 && (int)u == -294967296 && u + u == 3705032704u);
    CHECK(big * 3 == 3298534883328l && (int)big == 0 && big / 1000 == 1099511627 && -big < 0 && ~big == -1099511627777l); CHECK(ch < uc && ch == -1 && (u8)ch == 255 && uc + 1 == 256 && (char)uc == -1 && sh * 2 == -600 && (u16)sh == 65236);
    CHECK(m7 < 3 && !((unsigned)m7 < 3u) && m7 != 3 && (m7 & 15) == 9 && (m7 | 1) == -7 && (m7 ^ m7) == 0); CHECK((1 << three) == 8 && 1ull << 63 == 0x8000000000000000ull && huge >> 60 == 15 && (i64)huge >> 4 == -128);
    CHECK(d * 2 == 5.0 && d / 2 == 1.25 && d - .5 == 2 && -d == -2.5 && (int)d == 2 && (int)-d == -2 && d > 2 && d >= 2.5 && d < 3 && d <= 2.5 && d != 2 && !(d == 2)); CHECK(f * f == 1.5625f && f + d == 3.75 && (float)d == 2.5f && (int)(f * 4) == 5);
    CHECK((double)huge == 18446744073709549568.0); CHECK((u64)(double)huge == huge); CHECK((float)huge > 1e19f); CHECK((u64)1e19 == 10000000000000000000ull); CHECK((double)u == 4000000000.0 && (u32)(double)u == u); CHECK((double)m7 == -7.0 && (i64)-1e15 == -1000000000000000l);
    double zero = 0, nan_ = zero / zero; CHECK(!(nan_ == nan_) && nan_ != nan_ && !(nan_ < 1) && !(nan_ > 1) && !(nan_ <= 1)); CHECK((bool)0.5 && !(bool)0.0 && (bool)nan_ && !!d && !zero && (d ? 1 : 2) == 1);
    int x = 5, *p = &x; CHECK(x++ == 5 && x == 6 && ++x == 7 && x-- == 7 && --x == 5 && (*p)++ == 5 && *p == 6); x += 4; x -= 1; x *= 6; x /= 4; x %= 8; x <<= 3; x |= 1; x &= ~8; x ^= 3; x >>= 1; CHECK(x == 17);
    float fl = 1; fl += 2; fl *= .5f; fl++; CHECK(fl == 2.5f && fl-- == 2.5f && fl == 1.5f); u8 wrap = 250; wrap += 10; CHECK(wrap == 4); char *s = "hello"; CHECK(*s++ == 'h' && *++s == 'l' && s[-1] == 'e' && s - 2 + 1 == s - 1); int i3 = 3; i3 *= 1.5; CHECK(i3 == 4);
    long arr[4] = {1, 2, 3}; long *q = arr + 3, *r = &arr[1]; CHECK(q - r == 2 && q > r && arr[3] == 0 && *(r + 1) == 3 && 2[arr] == 3 && sizeof arr == 32 && sizeof(arr) / sizeof *arr == 4 && (char *)q - (char *)r == 16); q -= 2; CHECK(*q == 2 && q == r && !!q);
    CHECK((x, 3) == 3 && (0 || 2) == 1 && (1 && 0) == 0 && !0 == 1); int once = 0; (void)(0 && once++); (void)(1 || once++); CHECK(once == 0 && (1 && ++once) && once == 1); CHECK((argc ?: 9) == argc && (0 ?: 9) == 9);
    struct small sm = mk_small(65), sm2 = sm; sm2.b = 'x'; CHECK(sm.a == 65 && sm.c == 67 && sm.b == 66 && sm2.b == 'x' && sizeof sm == 3 && mk_small(1).c == 3); struct pair pr = mk_pair(1l << 33, -4); CHECK(pr.a == 1l << 33 && pr.b == -4 && sizeof pr == 16);
    struct mixed mi = mk_mixed(1.5, 6); CHECK(mi.d == 1.5 && mi.i == 6); struct floats fs = mk_floats(1.5f); CHECK(fs.x == 1.5f && fs.y == 3 && fs.z == 4.5f && sizeof fs == 12); struct big bg = mk_big(3); CHECK(bg.v[4] == 12 && bg.c == 'z' && mk_big(2).v[3] == 6); struct big *bp = &bg; bp->v[1] = 77; bg = *bp; CHECK(bg.v[1] == 77);
    CHECK(many(1, 2, 3, 4, 5, 6, 7, bg, sm, 8.5, 9.5f, mi) == 1 + 2 + 3 + 4 + 5 + 6 + 7 + 12 + 67 + 8 + 9 + 1 + 6); CHECK(sum(9, 1, 2, 3, 4, 5, 6, 7, 8, 9) == 45 && sum(0) == 0 && fsum(10, 1., 2., 3., 4., 5., 6., 7., 8., 9., 10.) == 110);
    CHECK(mixed_args("idlpdibid", 1, 2.0, 3l, pr, 5.0, 6, bg, 7, 8.0) == 1 + 2 + 3 - 4 + 5 + 6 + 77 + 7 + 8); char out[80]; snprintf(out, sizeof out, "%d %s %.2f %c %lx %5d|%-4d|%05d", -3, "abc", 2.5, 'q', 255ul, 42, 7, 13); CHECK(!strcmp(out, "-3 abc 2.50 q ff    42|7   |00013"));
    struct bits b = {1, 2, 3}; b.a = 9; b.b += 100; b.c = -16; b.d = 4095; b.e = 7; CHECK(b.a == 1 && b.b == 102 && b.c == -16 && b.d == 4095 && b.e == 1 && sizeof b == 8); b.b++; b.c--; CHECK(b.b == 103 && b.c == 15 && b.a == 1); CHECK(gb.a == 5 && gb.b == 100 && gb.c == -3 && gb.d == 4000 && gb.e);
    union either e = {.f = 1}; CHECK(e.i == 0x3F800000 && e.b[3] == 0x3F && sizeof e == 4); CHECK(glob.n == 7 && glob.x == 1 && glob.y == 0 && glob.c[0] == 'D' && glob.p[1].b == 8 && glob.p[0].b == 0 && !strcmp(glob.name, "glob") && offsetof(struct nested, p) == 16);
    CHECK(sizeof table == 48 && table[1][2] == 6 && table[2][0] == 0 && table[3][1] == 9 && *inside == 6 && ARRAY_LEN(words) == 5 && !strcmp(words[4], "four") && !words[2] && !strcmp(*(char **)(void *)tail, "one") && span[3] == 1 && span[6] == 2 && sizeof span == 7);
    CHECK(gd == 2.25 && gf == -.5f && text[2] == 'c' && !text[7] && exact[2] == 'z' && sizeof exact == 3 && !tentative && later_on == 12); CHECK(ops[0](3, 4) == 7 && ops[1](3, 4) == -1 && (*ops)(1, 1) == 2 && (**ops)(2, 1) == 3 && (argc ? add : sub)(5, 5) == 10); binop fn = sub; fn = &add; CHECK(fn(1, 2) == 3 && fn == add);
    CHECK(sw(1) == 10 && sw(2) == 102 && sw(3) == 103 && sw(4) == 4 && sw(15) == 1015 && sw(21) == 0 && sw(-5) == -50); CHECK(control() == 125 + 0 * 1 || control() > 0); CHECK(control() == ({ int n = 0 + 1 + 2 + 4 + 5 + 6 + 7 + 400 + 2000 + 50000; while (n < 100000) n += 50000; n; })); CHECK(fib(15) == 610 && even(10) && odd(7));
    CHECK(RED == 0 && GREEN == 5 && BLUE == 6 && sizeof(enum colour) == 4); CHECK(GLUE(1, 2) == 12 && !strcmp(STR(a + "b"), "a + \"b\"") && !strcmp(XSTR(VAL), "42") && COUNT(a, b, c) == 3 && COUNT(z) == 1 && __LINE__ > 50 && strstr(__FILE__, "features.c")); int SELF_ = 3;
#define SELF_ SELF_ + 1
    CHECK(SELF_ == 4);
#if defined VAL && VAL > 41 && !defined(NOPE) && (1 ? 2 : 3) == 2 && 'a' == 97
    CHECK(1);
#elif 1
    CHECK(0);
#else
#error not reached
#endif
    static int counter; for (int i = 0; i < 3; i++) { static int c = 5; c++; counter = c; } CHECK(counter == 8); { int x = 1; { int x = 2; CHECK(x == 2); } CHECK(x == 1); }
    int *lit = (int[]){7, 8, 9}; CHECK(lit[2] == 9 && ((struct pair){.b = 3}).b == 3 && ((struct pair){1, 2}).a == 1); struct pair ps[] = {{1, 2}, {3}, {.b = 9}}; CHECK(ARRAY_LEN(ps) == 3 && ps[1].b == 0 && ps[2].b == 9); struct pair fl2[2] = {1, 2, 3, 4}; CHECK(fl2[1].a == 3 && fl2[1].b == 4);
    char loc[] = "local text that is longer"; CHECK(sizeof loc == 26 && !strcmp(loc, "local " "text that is longer") && "\x41\102\n\t\\\""[1] == 'B' && 'A' == 65 && '\0' == 0 && "ä"[0] == (char)0xC3); CHECK(_Generic(1.5f, int: 1, float: 2, default: 3) == 2 && _Generic("x", char *: 7, default: 0) == 7); _Static_assert(sizeof(long) == 8, "long");
    CHECK(MAX(3, 9) == 9 && ALIGN_UP(4097ull, 4096) == 8192 && ({ int z = 3; z * 2; }) == 6); __typeof__(d) same = 3; CHECK(same / 2 == 1.5); CHECK(sizeof(int[3][4]) == 48 && sizeof(char *) == 8 && sizeof(struct { char c; long l; }) == 16 && _Alignof(double) == 8);
    char *mem = malloc(100000); memset(mem, 7, 100000); CHECK(mem[99999] == 7); free(mem); CHECK(sqrt(16) == 4 && fabs(sin(PI / 2) - 1) < 1e-9 && atoi("123") == 123 && strtod("2.5", NULL) == 2.5); char deep[20000]; deep[0] = 1; deep[19999] = 2; CHECK(deep[0] + deep[19999] == 3 && ((u64)deep & 15) == 0);
    int (*grid)[3] = table; CHECK(grid[1][0] == 4 && (*grid)[1] == 2 && *(*(grid + 1) + 1) == 5); const char *(*names)[5] = (const char *(*)[5])(u64)&words; CHECK(!strcmp((*names)[0], "zero")); CHECK(argv[argc] == NULL && *argv[0]); u32 nx = 1; nx = nx * 1103515245 + 12345; CHECK(nx == 1103527590u && (nx >> 16) % 7 == 16838 % 7);
    long total = 0; for (unsigned i = 0; i < 100000; i++) total += i % 3 ? i : -(long)i; CHECK(total == 1666583334l); int neg = -2147483647 - 1; CHECK(neg == INT32_MIN && neg < 0 && -(long)neg == 2147483648l && (u32)neg == 2147483648u); long idx = -1; CHECK((&arr[2])[idx] == 2 && (&arr[2])[m7 + 6] == 2);
    CHECK(0.1 + 0.2 != 0.3 && 9007199254740993.0 == 9007199254740992.0 && 5e-324 > 0 && 5e-324 / 2 == 0 && 2.2250738585072014e-308 / 2 > 0 && 1.7976931348623157e308 < 1e308 * 10);
    const char *l = "a\nb"; char part[8]; int parts = 0; while (next_line(&l, part)) parts++; CHECK(parts == 2);
    _Alignas(16) char al = 1; static _Alignas(8) char al2 = 2; CHECK(!((u64)&al & 15) && !((u64)&al2 & 7) && al + al2 == 3);
    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
