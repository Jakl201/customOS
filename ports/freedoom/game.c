/* Connects doomgeneric with the window: its thread, time, keys and the end of the game. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "doomgeneric.h"
#include "doomstat.h"
#include "i_system.h"
#include "m_config.h"
#include "port.h"

extern boolean menuactive, sendpause;
static char *args[8] = {"freedoom"};
static int nargs = 1;

bool game_typing(void) { return menuactive; }

uint32_t DG_GetTicksMs(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
void DG_SleepMs(uint32_t ms) { usleep(ms * 1000); }
void DG_SetWindowTitle(const char *s) { port_title(s); }
int DG_GetKey(int *pressed, unsigned char *key) { return port_key(pressed, key); }
/* doomgeneric has switched off reading and writing of its settings. These are the ones that can be changed in the menu. */
static char *const kept[] = {"sfx_volume", "music_volume", "show_messages", "screenblocks", "detaillevel", "mouse_sensitivity"};
static void settings_save(void) {
    FILE *f = fopen("settings.cfg", "w");
    for (size_t i = 0; f && i < sizeof kept / sizeof *kept; i++) fprintf(f, "%s %d\n", kept[i], M_GetIntVariable(kept[i]));
    if (f) fclose(f);
}
void settings_load(void) {
    I_AtExit(settings_save, true);                  /* registered late, so called early: D_Endoom ends the program */
    static const int most[] = {15, 15, 1, 11, 1, 9};
    char name[32], value[16];
    int v;
    FILE *f = fopen("settings.cfg", "r");
    while (f && fscanf(f, "%31s %d", name, &v) == 2) for (size_t i = 0; i < sizeof kept / sizeof *kept; i++) if (!strcmp(name, kept[i])) {
        snprintf(value, sizeof value, "%d", v < 0 ? 0 : v > most[i] ? most[i] : i == 3 && v < 3 ? 3 : v);
        M_SetVariable(kept[i], value);
    }
    if (f) fclose(f);
}
static void the_end(void) { exit(0); }
void DG_Init(void) { I_AtExit(the_end, false); } /* the first to be registered is called last: I_Quit itself returns in doomgeneric */
/* Pause while the window is not in front. The game carries out sendpause a step later, so wait until it has: twice would be not at all. */
static void pause_unfocused(void) {
    static bool ours, asked, goal;
    static uint32_t when;
    uint32_t now = DG_GetTicksMs();
    if (asked && paused != goal && now - when < 1000) return;
    asked = false;
    if (ours && !paused) ours = false;
    bool front = port_focused(), playing = usergame && gamestate == GS_LEVEL && !demoplayback && !menuactive;
    if (front ? !ours : !playing || paused) return;
    ours = true; asked = sendpause = true; goal = !front; when = now;
}
void DG_DrawFrame(void) {
    if (port_closing()) I_Quit();
    port_show(DG_ScreenBuffer);
    pause_unfocused();
}

/* I_Error() shows its message with a program called zenity, which it starts with system(). For i_system.c this is that function (see tools/packages.py). */
int port_system(const char *command) {
    static char text[600];
    const char *s = strstr(command, "--text=");
    if (!s) return 0;                               /* it asks whether the program is there */
    size_t n = 0;
    for (s += 7; *s && n < sizeof text - 1; s++) { if (*s == '"') continue; if (*s == '\\' && s[1]) s++; text[n++] = *s; }
    port_trouble(text);
    return 0;
}

static void add(char *s) { args[nargs++] = s; }
static void choose(const char *file) {              /* the game that comes with it, or the file the user has opened */
    static char own[512], save[512];
    const char *dir = getenv("APP_DIR"), *data = getenv("APP_DATA");
    unsigned char kind[12] = "";                    /* IWAD or PWAD, how many parts, where their list is */
    struct stat st;
    snprintf(own, sizeof own, "%s/freedoom1.wad", dir ? dir : ".");
    if (data && chdir(data)) data = NULL;           /* settings and saved games */
    if (!file) { add("-iwad"); add(own); return; }
    int fd = open(file, O_RDONLY);
    if (fd < 0 || read(fd, kind, 12) < 4 || fstat(fd, &st)) { snprintf(save, sizeof save, "“%s” cannot be read.", file); port_trouble(save); exit(1); }
    close(fd);
    if (memcmp(kind + 1, "WAD", 3) || (*kind != 'I' && *kind != 'P')) { snprintf(save, sizeof save, "“%s” is not a WAD file.", file); port_trouble(save); exit(1); }
    uint32_t parts = kind[4] | kind[5] << 8 | kind[6] << 16 | (uint32_t)kind[7] << 24, list = kind[8] | kind[9] << 8 | kind[10] << 16 | (uint32_t)kind[11] << 24;
    if (!parts || list < 12 || (uint64_t)list + (uint64_t)parts * 16 > (uint64_t)st.st_size) { snprintf(save, sizeof save, "“%s” is damaged or not complete.", file); port_trouble(save); exit(1); }
    const char *name = strrchr(file, '/') ? strrchr(file, '/') + 1 : file; /* saved games of another game do not fit */
    if (data) { snprintf(save, sizeof save, "%s/%s", data, name); if (!mkdir(save, 0755) || errno == EEXIST) chdir(save); }
    if (*kind == 'I') { add("-iwad"); add((char *)file); } else { add("-iwad"); add(own); add("-file"); add((char *)file); }
}
static void *play(void *file) {
    choose(file);
    doomgeneric_Create(nargs, args);
    for (;;) doomgeneric_Tick();
}
void game_start(int argc, char **argv) {
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 1 << 20);
    if (pthread_create(&t, &a, play, argc > 1 ? argv[1] : NULL)) { fprintf(stderr, "freedoom: there is not enough memory\n"); exit(1); }
}
