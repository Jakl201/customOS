/* xcc: The C compiler. Translates C sources into a program. */
#include "xcc.h"

int main(int argc, char **argv) {
    const char *out = NULL, *files[256], *lib = LIBRARIES "/xev.lib", *sys = "/sys/sdk/include";
    char name[PATH_MAX];
    int n = 0;
    bool debug = true, quiet = true, check = false;
    u64 t0 = clock_ms();
    define("__XCC__=1"); define("__STDC__=1"); define("__STDC_VERSION__=201112L"); define("__x86_64__=1"); define("__xevyron__=1"); define("XEV_USER=1");
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        #define VALUE() (a[2] ? a + 2 : i + 1 < argc ? argv[++i] : (die("xcc: something is missing after %s", a), ""))
        if (*a != '-') { if (n == (int)ARRAY_LEN(files)) die("xcc: too many files"); files[n++] = a; }
        else if (!strncmp(a, "-o", 2)) out = VALUE();
        else if (!strncmp(a, "-I", 2)) include_dir(VALUE());
        else if (!strncmp(a, "-D", 2)) define(VALUE());
        else if (!strcmp(a, "-s")) debug = false;
        else if (!strcmp(a, "-v")) quiet = false;
        else if (!strcmp(a, "-c")) check = true;
        else if (!strncmp(a, "-l", 2) || !strncmp(a, "-L", 2) || !strncmp(a, "-O", 2) || !strncmp(a, "-W", 2) || !strcmp(a, "-g") || !strncmp(a, "-std=", 5) || !strcmp(a, "-pthread")) continue; /* Makefiles of others say this; libraries are found without it */
        else die("xcc: unknown option %s", a);
    }
    if (!n) die("usage: xcc [-o PROGRAM] [-I FOLDER] [-D NAME[=VALUE]] [-s] [-c] [-v] FILE.c...\n"
                "  -s without the information for the debugger   -c only look for mistakes   -v say how long it took");
    include_dir(sys);
    library_open(lib);
    for (int i = 0; i < n; i++) {
        struct source *s = source_open(files[i]);
        if (!s) die("xcc: %s cannot be read", files[i]);
        preprocess_begin();
        parse(preprocess(scan(s)));
    }
    if (check) { printf("No mistakes%s.\n", warnings ? ", but look at the warnings" : ""); return 0; }
    if (!out) { strlcpy(name, files[0], sizeof name); char *dot = strrchr(name, '.'); if (dot && !strchr(dot, '/')) *dot = 0; else strlcat(name, ".out", sizeof name); out = name; }
    int size = link_program(out, debug);
    if (!quiet) printf("%s: %d bytes in %lu ms\n", out, size, (unsigned long)(clock_ms() - t0));
    return 0;
}
