/* notify: Show a notification on the desktop. notify TITLE [TEXT] */
#include <gui.h>

int main(int argc, char **argv) {
    char text[200] = "";
    if (argc < 2) die("usage: notify TITLE [TEXT]");
    if (port_find("desktop") <= 0) die("notify: the desktop is not running");
    for (int i = 2; i < argc; i++) { strlcat(text, argv[i], sizeof text); if (i + 1 < argc) strlcat(text, " ", sizeof text); }
    notify(argv[1], text);
    return 0;
}
