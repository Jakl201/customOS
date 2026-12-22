/* keymap: Show or change the keyboard layout until the next restart. keymap [us|de] */
#include <nova.h>

int main(int argc, char **argv) {
    static const char *const n[] = {"us", "de"};
    int cur = (int)SC(keymap, -1);
    if (argc < 2) { printf("%s\n", n[cur]); return 0; }
    for (int i = 0; i < KEYMAP_COUNT; i++) if (!strcmp(argv[1], n[i])) { SC(keymap, i); return 0; }
    die("usage: keymap [us|de]");
}
