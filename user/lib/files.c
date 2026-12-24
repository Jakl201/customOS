/* What the applications know about files and programs: listings, icons, kinds, associations, pictures, the clipboard. */
#include <gui.h>

static int by_type_name(const void *a, const void *b) {
    const struct dirent *x = a, *y = b;
    if ((x->type == FT_DIR) != (y->type == FT_DIR)) return x->type == FT_DIR ? -1 : 1;
    return strcasecmp(x->name, y->name);
}
int dir_list(const char *path, struct dirent **out, bool hidden) {
    int fd = open(path, O_RDONLY | O_DIRECTORY), n = 0, cap = 0;
    struct dirent *l = NULL, d;
    if (fd < 0) { *out = NULL; return fd; }
    while (readdir(fd, &d) == 1) {
        if (!hidden && volume_part(path) == strlen(path) && (!strcasecmp(d.name, "System Volume Information") || !strcasecmp(d.name, "$RECYCLE.BIN"))) continue; /* Windows keeps things there */
        if (!strcmp(d.name, ".") || !strcmp(d.name, "..") || (d.name[0] == '.' && !hidden)) continue;
        if (n == cap) { struct dirent *g = realloc(l, sizeof *l * (size_t)(cap = cap ? cap * 2 : 32)); if (!g) break; l = g; }
        l[n++] = d;
    }
    close(fd);
    sort(l, (size_t)n, sizeof *l, by_type_name);
    *out = l;
    return n;
}

/* ---- kinds ---- */
static const struct { const char *ext, *icon, *kind; bool cinema; } kinds[] = {
    {"txt", "text", "Plain Text"}, {"md", "text", "Markdown Document"}, {"log", "text", "Log File"}, {"csv", "text", "Table"},
    {"c", "code", "C Source"}, {"h", "code", "C Header"}, {"asm", "code", "Assembly Source"}, {"py", "code", "Python Script"}, {"lua", "code", "Lua Script"}, {"sh", "code", "Shell Script"}, {"json", "code", "JSON Data"},
    {"html", "web", "Web Page"}, {"htm", "web", "Web Page"}, {"bmp", "picture", "Bitmap Image"}, {"png", "picture", "PNG Image"}, {"jpg", "picture", "JPEG Image"}, {"jpeg", "picture", "JPEG Image"}, {"wav", "tile:music:F2437F", "Sound"},
    {"xvapp", "tile:package:B07B45", "Application Package"}, {"xapp", "tile:package:B07B45", "Application Package"}, {"conf", "config", "Settings"}, {"cfg", "config", "Settings"}, {"list", "config", "Settings"}, {"nvf", "file", "Font"},
    {"mp4", "tile:play:E0457B", "MP4 Film", true}, {"m4v", "tile:play:E0457B", "MP4 Film", true}, {"mov", "tile:play:E0457B", "QuickTime Film", true}, {"mkv", "tile:play:E0457B", "Matroska Film", true}, {"webm", "tile:play:E0457B", "WebM Film", true}, {"avi", "tile:play:E0457B", "AVI Film", true}, {"mpg", "tile:play:E0457B", "MPEG Film", true}, {"mpeg", "tile:play:E0457B", "MPEG Film", true}, {"vob", "tile:play:E0457B", "DVD Film", true}, {"m2ts", "tile:play:E0457B", "Blu-ray Film", true}, {"mts", "tile:play:E0457B", "AVCHD Film", true}, {"flv", "tile:play:E0457B", "Flash Film", true}, {"wmv", "tile:play:E0457B", "Windows Media Film", true}, {"ogv", "tile:play:E0457B", "Ogg Film", true}, {"3gp", "tile:play:E0457B", "3GP Film", true},
    {"mp3", "tile:music:F2437F", "MP3 Music", true}, {"m4a", "tile:music:F2437F", "MP4 Music", true}, {"m4b", "tile:music:F2437F", "Audiobook", true}, {"mka", "tile:music:F2437F", "Matroska Music", true}, {"aac", "tile:music:F2437F", "AAC Music", true}, {"ogg", "tile:music:F2437F", "Ogg Music", true}, {"oga", "tile:music:F2437F", "Ogg Music", true}, {"opus", "tile:music:F2437F", "Opus Music", true}, {"flac", "tile:music:F2437F", "FLAC Music", true}, {"wma", "tile:music:F2437F", "Windows Media Music", true}, {"aiff", "tile:music:F2437F", "AIFF Sound", true}, {"aif", "tile:music:F2437F", "AIFF Sound", true}, {"ape", "tile:music:F2437F", "APE Music", true}, {"wv", "tile:music:F2437F", "WavPack Music", true}, {"ac3", "tile:music:F2437F", "Dolby Digital Sound", true}, {"dts", "tile:music:F2437F", "DTS Sound", true},
};
#define CINEMA "/sys/packages/Cinema.xvapp"
static int kind_of(const char *path) {
    const char *e = strrchr(path_base(path), '.');
    for (int i = 0; e && i < (int)ARRAY_LEN(kinds); i++) if (!strcasecmp(e + 1, kinds[i].ext)) return i;
    return -1;
}
static bool app_folder(const char *p) { return (!strncmp(p, "/apps/", 6) || !strncmp(p, USER_APPS "/", sizeof USER_APPS)) && app_find(p); }
const char *file_icon(const char *p, u32 type) {
    static const struct { const char *path, *icon; } known[] = {
        {"/", "drive"}, {"/home", "folder.house"}, {"/home/Desktop", "folder.desktop"}, {"/home/Documents", "folder.doc"}, {"/home/Downloads", "folder.download"},
        {"/home/Pictures", "folder.photo"}, {"/home/Music", "folder.music"}, {"/apps", "folder.apps"}, {USER_APPS, "folder.apps"}, {"/bin", "folder.terminal"}, {"/sys", "folder.gear"}, {"/etc", "folder.gear"}, {"/home/.Trash", "trash"},
    };
    if (type == FT_DIR && app_folder(p)) return app_find(p)->icon;
    if (volume_part(p) && !p[volume_part(p)]) return "drive.usb";
    if (type == FT_DIR) { for (int i = 0; i < (int)ARRAY_LEN(known); i++) if (!strcmp(p, known[i].path)) return known[i].icon; return "folder"; }
    if (!strncmp(p, "/apps/", 6)) { const struct appinfo *a = app_find(p); return a ? a->icon : "program"; }
    if (!strncmp(p, "/bin/", 5)) return "program";
    if (type != FT_FILE) return "config";
    int k = kind_of(p);
    return k < 0 ? "file" : kinds[k].icon;
}
const char *file_kind(const char *p, u32 type) {
    if (type == FT_DIR) return app_folder(p) ? "Application" : !strcmp(p, "/") || volume_part(p) == strlen(p) ? "Volume" : "Folder";
    if (type == FT_CHAR) return "Device";
    if (type != FT_FILE) return "Special File";
    if (!strncmp(p, "/apps/", 6)) return "Application";
    if (!strncmp(p, "/bin/", 5)) return "Command";
    int k = kind_of(p);
    return k < 0 ? "Document" : kinds[k].kind;
}
void file_label(const char *p, char *o, size_t cap) {
    const struct appinfo *a = !strncmp(p, "/apps/", 6) || app_folder(p) ? app_find(p) : NULL;
    strlcpy(o, !strcmp(p, "/") ? "Xevyron OS" : !strcmp(p, "/home") ? "Home" : !strcmp(p, "/apps") ? "Applications" : !strcmp(p, "/volumes") ? "Volumes" : !strcmp(p, "/home/.Trash") ? "Trash" : a ? a->name : path_base(p), cap);
}
void open_path(const char *p) {
    struct stat st;
    const char *icon = file_icon(p, stat(p, &st) ? FT_FILE : st.type);
    const struct appinfo *a = app_find(p);
    if (a) app_open(a->exec, NULL);
    else if (!stat(p, &st) && st.type == FT_DIR) app_open("/apps/files", p);
    else if (!strncmp(p, "/apps/", 6) && !strchr(p + 6, '/')) app_open(p, NULL);
    else if (!strncmp(p, "/bin/", 5)) app_open("/apps/terminal", p);
    else if (xapp_file(p)) app_open("/apps/package", p);
    else if ((kind_of(p) < 0 || kinds[kind_of(p)].cinema) && (a = app_for(p, 0))) app_open(a->exec, p);
    else if (kind_of(p) >= 0 && kinds[kind_of(p)].cinema && !stat(CINEMA, &st)) app_open("/apps/package", CINEMA); /* what plays it is there and only has to be installed */
    else app_open(!strcmp(icon, "picture") ? "/apps/paint" : !strcmp(icon, "web") ? "/apps/browser" : strstr(icon, "music") ? "/apps/player" : "/apps/editor", p);
}

/* ---- clipboard ---- */
#define CLIP "/tmp/.clipboard"
void clip_set(const char *s, size_t n) { unlink(CLIP ".files"); write_file(CLIP, s, n); }
char *clip_get(void) { return (char *)read_file(CLIP, NULL); }
void clip_set_files(const char *paths, bool cut) { /* also as text, for the terminal and the editor */
    size_t n = strlen(paths);
    char *t = malloc(n + 6);
    clip_set(paths, n);
    if (t) write_file(CLIP ".files", t, (size_t)snprintf(t, n + 6, "%s\n%s", cut ? "cut" : "all", paths));
    free(t);
}
bool clip_has_files(void) { struct stat st; return !stat(CLIP ".files", &st); }
char *clip_get_files(bool *cut) {
    char *t = (char *)read_file(CLIP ".files", NULL);
    if (!t || strlen(t) < 5) { free(t); return NULL; }
    if (cut) *cut = !strncmp(t, "cut", 3);
    memmove(t, t + 4, strlen(t + 4) + 1);
    return t;
}
bool next_path(const char **l, char *out, size_t cap) {
    const char *p = *l;
    while (*p == '\n') p++;
    if (!*p) return false;
    size_t n = 0;
    while (p[n] && p[n] != '\n') n++;
    strlcpy(out, p, MIN(cap, n + 1));
    *l = p + n;
    return true;
}
void date_label(char *out, size_t cap, i64 t) {
    static const char *const mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static int off = -1;
    if (off == -1) off = timezone_offset();
    i64 day = (t + off) / 86400, today = (time_now() + off) / 86400;
    struct date m;
    time_split(t + off, &m);
    if (t <= 0) strlcpy(out, "–", cap);
    else if (day == today || day == today - 1) snprintf(out, cap, "%s at %02d:%02d", day == today ? "Today" : "Yesterday", m.hour, m.min);
    else snprintf(out, cap, "%d %s %d at %02d:%02d", m.day, mon[m.mon - 1], m.year, m.hour, m.min);
}

/* ---- pictures (24/32-bit uncompressed BMP) ---- */
bool bmp_decode(const u8 *d, size_t n, struct canvas *c) {
    bool ok = false;
    if (n > 54 && d[0] == 'B' && d[1] == 'M') {
        u32 off; i32 w, h; u16 bpp; u32 comp;
        memcpy(&off, d + 10, 4); memcpy(&w, d + 18, 4); memcpy(&h, d + 22, 4); memcpy(&bpp, d + 28, 2); memcpy(&comp, d + 30, 4);
        bool flip = h > 0;
        if (h < 0) h = -h;
        u64 row = ((u64)w * bpp / 8 + 3) & ~3ull;
        if (w > 0 && h > 0 && w <= 8192 && h <= 8192 && (bpp == 24 || bpp == 32) && (comp == 0 || comp == 3) && off + row * (u64)h <= n) {
            *c = canvas_new(w, h);
            for (int y = 0; y < h && c->px; y++) {
                const u8 *s = d + off + row * (u64)(flip ? h - 1 - y : y);
                for (int x = 0; x < w; x++, s += bpp / 8) c->px[y * w + x] = RGB((u32)(s[0] | s[1] << 8 | s[2] << 16));
            }
            ok = c->px != NULL;
        }
    }
    return ok;
}
bool bmp_load(const char *path, struct canvas *c) {
    size_t n;
    u8 *d = read_file(path, &n);
    bool ok = d && bmp_decode(d, n, c);
    free(d);
    return ok;
}
int bmp_save(const char *path, const struct canvas *c) {
    u32 row = ((u32)c->w * 3 + 3) & ~3u, size = 54 + row * (u32)c->h, v;
    u8 *d = calloc(size, 1);
    if (!d) return -ENOMEM;
    d[0] = 'B'; d[1] = 'M';
    memcpy(d + 2, &size, 4); d[10] = 54; d[14] = 40;
    memcpy(d + 18, &c->w, 4); memcpy(d + 22, &c->h, 4);
    d[26] = 1; d[28] = 24;
    v = size - 54; memcpy(d + 34, &v, 4);
    for (int y = 0; y < c->h; y++) {
        u8 *o = d + 54 + row * (u32)(c->h - 1 - y);
        const u32 *s = c->px + y * c->stride;
        for (int x = 0; x < c->w; x++) { *o++ = (u8)s[x]; *o++ = (u8)(s[x] >> 8); *o++ = (u8)(s[x] >> 16); }
    }
    int e = write_file(path, d, size);
    free(d);
    return e;
}
