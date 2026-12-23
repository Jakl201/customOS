/* What xcc cannot do and tools/xevcc.py therefore has to: variable-length arrays, <stdatomic.h>, inline assembly, vectors, complex numbers. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <emmintrin.h>
static atomic_int total;
static void *work(void *n) { for (int i = 0; i < *(int *)n; i++) atomic_fetch_add(&total, 1); return NULL; }
static int sum(int n) { int a[n], s = 0; for (int i = 0; i < n; i++) a[i] = i; for (int i = 0; i < n; i++) s += a[i]; return s; }
int main(void) {
    pthread_t t[4];
    int n = 20000, out[4];
    unsigned lo, hi;
    double _Complex z = 3 + 4i, w = z * z;
    for (int i = 0; i < 4; i++) pthread_create(&t[i], NULL, work, &n);
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    _mm_storeu_si128((__m128i *)out, _mm_add_epi32(_mm_set1_epi32(40), _mm_set_epi32(3, 2, 1, 0)));
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    printf("%d %d %d %g%+gi %s\n", atomic_load(&total), sum(100), out[2], __real__ w, __imag__ w, lo | hi ? "clock" : "no clock");
    return 0;
}
