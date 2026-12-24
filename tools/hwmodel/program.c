/* What a program of Xevyron OS finds around itself when it runs in the model: system calls, which Python answers, and a heap whose blocks
 * end where a page begins that nobody may touch. */
#include <installer.h>

#if defined _WIN32 || defined __CYGWIN__
#define API __declspec(dllexport)
#else
#define API __attribute__((visibility("default")))
#endif
static struct {
    i64   (*call)(u64 n, u64 a, u64 b, u64 c, u64 d, u64 e);
    void *(*take)(u64 size);
    void  (*give)(void *p);
    u64   (*size)(void *p);
    void  (*play)(void);
} outside;
API void shim_setup(void *callbacks) { memcpy(&outside, callbacks, sizeof outside); }
API void shim_run(void) { outside.play(); }
API const u32 shim_calls[] = {SYS_open, SYS_close, SYS_read, SYS_write, SYS_seek, SYS_stat, SYS_fstat, SYS_readdir, SYS_clock, SYS_random, SYS_hwinfo, SYS_disk, 0};
API const u64 shim_sizes[] = {sizeof(struct drive), sizeof(struct job), sizeof(struct stat), sizeof(struct dirent), offsetof(struct hwinfo, live), sizeof(struct hwinfo), MIN_DRIVE};

i64 syscall(u64 n, u64 a, u64 b, u64 c, u64 d, u64 e) { return outside.call(n, a, b, c, d, e); }
void *malloc(size_t n) { return outside.take(n); }
void free(void *p) { if (p) outside.give(p); }
void *calloc(size_t n, size_t m) {
    size_t t;
    if (__builtin_mul_overflow(n, m, &t)) return NULL;
    void *p = malloc(t);
    if (p) memset(p, 0, t);
    return p;
}
void *realloc(void *p, size_t n) {
    void *q = malloc(n);
    if (q && p) { memcpy(q, p, MIN(n, outside.size(p))); free(p); }
    return q;
}
int main(int argc, char **argv) { return 0; }
bool tz_offset(const char *tz, i64 t, int *off, bool *summer, char name[16]) { return false; } /* the variable TZ is not used here */

/* Which ways through the program have been taken: the next step is told from the last two places. */
API u8 shim_ways[65536];
static u32 last;
__attribute__((no_sanitize("coverage", "undefined"))) void __sanitizer_cov_trace_pc(void) {
    u32 here = (u32)(((u64)__builtin_return_address(0) * 0x9E3779B97F4A7C15ull) >> 48);
    shim_ways[here ^ last] = 1;
    last = here >> 1;
}

API void shim_look(struct drive *d, int fd) { last = 0; drives_look(d, fd); }
API void shim_say(const struct drive *d, int i, char *out, u64 cap) { if (i < 0) drive_contents(out, cap, d); else drive_volume(out, cap, &d->vol[i]); }
API int  shim_load(struct drive *d, int max) { return drives_load(d, max); }
API void shim_install(struct job *j) { install(j); }
