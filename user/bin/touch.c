/* touch: Create empty files, or set the time of existing ones to now. */
#include <nova.h>

int main(int argc, char **argv) {
    int r = 0;
    if (argc < 2) die("usage: touch FILE...");
    for (int i = 1; i < argc; i++) {
        struct stat st;
        int e = stat(argv[i], &st);
        if (e == -ENOENT) { e = open(argv[i], O_WRONLY | O_CREAT); if (e >= 0) { close(e); e = 0; } }
        else if (!e && st.type == FT_FILE) e = (int)SC(truncate, argv[i], st.size); /* same size: only the time changes */
        if (e) { fdprintf(2, "touch: %s: %s\n", argv[i], strerror(e)); r = 1; }
    }
    return r;
}
