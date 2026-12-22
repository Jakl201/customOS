/* First process: sets up the console, applies the configuration, supervises the shell and the desktop. */
#include <nova.h>

static int start(const char *path) {
    char *argv[] = {(char *)path, NULL};
    int pid = spawn(path, argv, NULL, SPAWN_FOREGROUND);
    if (pid < 0) printf("init: cannot start %s: %s\n", path, strerror(pid));
    return pid;
}

int main(void) {
    int fd = open("/dev/console", O_RDWR);
    dup2(fd, 0); dup2(fd, 1); dup2(fd, 2);
    if (fd > 2) close(fd);
    char v[32], *cmd = (char *)read_file("/dev/cmdline", NULL);
    if (config_get("keymap", v, sizeof v)) SC(keymap, !strcmp(v, "de") ? KEYMAP_DE : KEYMAP_US);
    clock_apply();
    chdir("/home");
    struct stat st;
    bool gui = !(cmd && strstr(cmd, "nogui")) && !stat("/apps/desktop", &st);
    int shell = start("/bin/sh"), desk = gui ? start("/apps/desktop") : -1, crashes = 0;
    for (;;) {
        int status, pid = waitpid(-1, &status, 0);
        if (pid < 0) { sleep_ms(1000); continue; }
        if (pid == shell) shell = start("/bin/sh");
        else if (pid == desk) {
            printf("init: desktop exited with status %d\n", status);
            if (++crashes < 5) { sleep_ms(300); desk = start("/apps/desktop"); }
        }
    }
}
