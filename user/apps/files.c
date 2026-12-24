/* Finder: folders as icons or as a list, search, Recents, Trash, drag and drop, previews and the information window. */
#include <gui.h>
#include <picture.h>

#define SIDE 188
#define LEFT (SIDE_INSET + SIDE + 8)    /* the content starts here */
#define RECENTS "recents:"
#define GRID_H 118
#define LIST_H 26

struct item { char *path, *label; u32 type; u64 size; i64 mtime; bool sel; };
static struct item *it;
static int n, room, cur = -1, anchor = -1; /* keyboard position and the fixed end of a range */
static char cwd[PATH_MAX] = "/home", hist[32][PATH_MAX], title[96];
static int nh, hi, off, sort_by;
static bool list_view, no_bar, hidden, reverse, searching;
static char query[64];
static u64 seen;                        /* fingerprint of the folder as shown */
static struct statfs vol;
static struct volumeinfo stick[16];     /* what is plugged in and mounted */
static int nstick;
static enum { D_NONE, D_ERROR, D_DELETE, D_EMPTY, D_GOTO, D_TRASHED, D_BUSY } dlg;
static char *doomed;                    /* what D_DELETE asks about */
static char msg[PATH_MAX + 128], input[PATH_MAX];
static bool dlg_first;
static int naming = -1, look = -1;
static char name_buf[NAME_MAX + 1];
static bool name_first;
static char dropped[DRAG_MAX];
static struct rect V;                   /* where the items are visible */
static int cols = 1, cw = 112;

/* ---- places ---- */
static const struct { const char *sym, *name, *path; } fav[] = {
    {"clock", "Recents", RECENTS}, {"apps", "Applications", "/apps"}, {"desktop", "Desktop", "/home/Desktop"}, {"doc", "Documents", "/home/Documents"}, {"download", "Downloads", "/home/Downloads"},
    {"photo", "Pictures", "/home/Pictures"}, {"music", "Music", "/home/Music"}, {"house", "Home", "/home"}, {NULL, "Locations", NULL}, {"drive", "Xevyron OS", "/"}, {"trash", "Trash", TRASH},
};
static bool in_trash(void) { return !strcmp(cwd, TRASH); }
static bool in_recents(void) { return !strcmp(cwd, RECENTS); }
static void label_for(const char *p, char *o, size_t cap) { if (!strcmp(p, RECENTS)) strlcpy(o, "Recents", cap); else file_label(p, o, cap); }
static void parent(const char *p, char *o) { strlcpy(o, p, PATH_MAX); char *s = strrchr(o, '/'); if (s) s[s == o] = 0; }
static bool system_item(const char *p) { /* needed by Xevyron OS: only the terminal changes these */
    static const char *const top[] = {"/apps/", "/bin/", "/sys/", "/dev/"};
    for (int i = 0; i < 4; i++) if (!strncmp(p, top[i], strlen(top[i]))) return true;
    return !strchr(p + 1, '/') || (volume_part(p) && !p[volume_part(p)]);
}
static bool apart(const char *a, const char *b) { size_t x = volume_part(a); return x != volume_part(b) || strncmp(a, b, x); } /* they are on different disks */

/* Applications shows two folders as one: those for all users in /apps, and those of this user in USER_APPS. */
static bool in_apps(void) { return !strcmp(cwd, "/apps"); }
static bool own_app(const char *p) { return !strncmp(p, USER_APPS "/", sizeof USER_APPS); }
static bool internal(const char *p) { return !hidden && (!strncmp(p, "/apps/", 6) || (in_apps() && own_app(p))) && !app_find(p); } /* parts of the system that nobody starts by hand */

/* ---- items ---- */
static void drop_items(struct item *l, int k) { for (int i = 0; i < k; i++) { free(l[i].path); free(l[i].label); } free(l); }
static void add(const char *path, const struct dirent *d) {
    if (n == room) { struct item *g = realloc(it, sizeof *it * (size_t)(room = room ? room * 2 : 64)); if (!g) die("no memory"); it = g; }
    char l[NAME_MAX + 1];
    label_for(path, l, sizeof l);
    it[n++] = (struct item){strdup(path), strdup(l), d->type, d->size, d->mtime, false};
}
static int compare(const void *a, const void *b) {
    const struct item *x = a, *y = b;
    int r = 0, by = in_recents() && !*query ? 1 : sort_by;
    if (!by && !in_apps() && (x->type == FT_DIR) != (y->type == FT_DIR)) return x->type == FT_DIR ? -1 : 1;
    if (by == 1) r = x->mtime < y->mtime ? 1 : x->mtime > y->mtime ? -1 : 0;
    if (by == 2) r = (x->type == FT_DIR) != (y->type == FT_DIR) ? (x->type == FT_DIR ? 1 : -1) : x->size < y->size ? 1 : x->size > y->size ? -1 : 0;
    if (by == 3) r = strcasecmp(file_kind(x->path, x->type), file_kind(y->path, y->type));
    if (!r) r = strcasecmp(x->label, y->label);
    return reverse ? -r : r;
}
static void arrange(void) { sort(it, (size_t)n, sizeof *it, compare); }
static u64 fingerprint(const struct dirent *l, int k) {
    u64 h = 1469598103934665603ull;
    for (int i = 0; i < k; i++) { for (const char *p = l[i].name; *p; p++) h = (h ^ (u8)*p) * 1099511628211ull; h = (h ^ l[i].size ^ (u64)l[i].mtime << 20 ^ l[i].type) * 1099511628211ull; }
    return h;
}
static int read_folder(struct dirent **ls, struct dirent **own, int *nown, u64 *print) { /* what is in cwd; own: the applications of this user, if they belong there */
    int k = dir_list(cwd, ls, hidden);
    *own = NULL;
    *nown = in_apps() ? MAX(dir_list(USER_APPS, own, hidden), 0) : 0; /* the folder is made with the first one */
    *print = fingerprint(*ls, MAX(k, 0)) ^ fingerprint(*own, *nown) << 1;
    return k;
}
static bool plain_folder(int i) { return it[i].type == FT_DIR && !app_find(it[i].path); } /* and not an application */
static int nsel(void) { int k = 0; for (int i = 0; i < n; i++) k += it[i].sel; return k; }
static int first(void) { for (int i = 0; i < n; i++) if (it[i].sel) return i; return -1; }
static void select_only(int i) { for (int k = 0; k < n; k++) it[k].sel = k == i; cur = anchor = i; }
static void reveal(int i) {
    if (i < 0) return;
    int h = list_view ? LIST_H : GRID_H, y = (list_view ? i : i / cols) * h;
    if (y < off) off = y;
    if (y + h + 12 > off + V.h) off = y + h + 12 - V.h;
}
static char *chosen(int lead) { /* paths of the selection, one per line; `lead` comes first */
    size_t k = 1;
    for (int i = 0; i < n; i++) if (it[i].sel) k += strlen(it[i].path) + 1;
    char *o = calloc(k, 1);
    for (int i = -1; o && i < n; i++) {
        int j = i < 0 ? lead : i;
        if (j < 0 || !it[j].sel || (i >= 0 && i == lead)) continue;
        if (*o) strlcat(o, "\n", k);
        strlcat(o, it[j].path, k);
    }
    return o ? o : strdup("");
}

/* ---- searching: folder by folder, a few milliseconds in every frame ---- */
static struct { char **dir; int nd, room; bool on; } walk;
static void push(const char *p) {
    if (walk.nd == walk.room) { char **g = realloc(walk.dir, sizeof *g * (size_t)(walk.room = walk.room ? walk.room * 2 : 32)); if (!g) return; walk.dir = g; }
    walk.dir[walk.nd++] = strdup(p);
}
static void walk_start(void) {
    while (walk.nd) free(walk.dir[--walk.nd]);
    drop_items(it, n);
    it = NULL; n = room = 0; cur = anchor = -1; off = 0;
    push(in_recents() ? "/home" : cwd);
    if (in_apps()) push(USER_APPS);
    walk.on = true;
}
static bool matches(const char *label) {
    size_t q = strlen(query);
    for (const char *p = label; *p; p++) if (!strncasecmp(p, query, q)) return true;
    return !q;
}
static void walk_step(void) {
    u64 end = clock_ns() + 6000000;
    while (walk.nd && n < 3000 && clock_ns() < end) {
        char *dir = walk.dir[--walk.nd], p[PATH_MAX], l[NAME_MAX + 1];
        struct dirent *ls;
        int k = dir_list(dir, &ls, hidden);
        for (int i = 0; i < k; i++) {
            path_join(p, sizeof p, dir, ls[i].name);
            if (ls[i].type == FT_DIR) push(p);
            if (!strncmp(p, TRASH "/.from", sizeof TRASH + 5) || internal(p)) continue;
            label_for(p, l, sizeof l);
            if (matches(l) && (!in_recents() || ls[i].type == FT_FILE)) add(p, &ls[i]);
        }
        free(ls);
        free(dir);
    }
    arrange();
    if (walk.nd && n < 3000) return;
    while (walk.nd) free(walk.dir[--walk.nd]);
    walk.on = false;
    if (in_recents() && !*query) while (n > 40) { n--; free(it[n].path); free(it[n].label); }
}
static void refresh(void) { /* reads the folder again; what is selected stays selected */
    struct item *old = it;
    int k = n, lead = -1;
    char keep[PATH_MAX] = "";
    if (cur >= 0 && cur < n) strlcpy(keep, it[cur].path, sizeof keep);
    label_for(cwd, title, sizeof title);
    app_title(title);
    SC(statfs, in_recents() ? "/home" : cwd, &vol);
    naming = -1;
    if (*query || in_recents()) { walk_start(); return; }
    walk.on = false;
    it = NULL; n = room = 0;
    struct dirent *ls, *own;
    int nown, c = read_folder(&ls, &own, &nown, &seen);
    if (in_apps()) apps_forget(); /* one that has just been installed is known at once */
    if (c < 0 && strcmp(cwd, TRASH)) { snprintf(msg, sizeof msg, "“%s” cannot be opened. %s", title, error_text(c)); dlg = D_ERROR; }
    for (int i = 0; i < c; i++) {
        char p[PATH_MAX];
        path_join(p, sizeof p, cwd, ls[i].name);
        if (strcmp(p, TRASH "/.from") && !internal(p)) add(p, &ls[i]);
    }
    for (int i = 0; i < nown; i++) {
        char p[PATH_MAX];
        path_join(p, sizeof p, USER_APPS, own[i].name);
        if (!internal(p)) add(p, &own[i]);
    }
    free(ls); free(own);
    arrange();
    for (int j = 0; j < k; j++) if (old[j].sel) for (int i = 0; i < n; i++) if (!strcmp(it[i].path, old[j].path)) { it[i].sel = true; break; }
    for (int i = 0; i < n; i++) if (!strcmp(it[i].path, keep)) lead = i;
    cur = anchor = lead;
    look = -1;
    drop_items(old, k);
}
static void go(const char *p, bool record) {
    char t[PATH_MAX];
    struct stat st;
    strlcpy(t, p, sizeof t);
    if (strcmp(t, RECENTS)) {
        if (!strncmp(t, "/home/", 6) && strlen(t) < 20 && stat(t, &st)) mkdir(t); /* the standard folders always exist */
        int e = stat(t, &st);
        if (e || st.type != FT_DIR) { snprintf(msg, sizeof msg, "“%s” cannot be opened. %s", t, error_text(e ? e : ENOTDIR)); dlg = D_ERROR; return; }
    }
    strlcpy(cwd, t, sizeof cwd);
    if (record) {
        if (hi < nh - 1) nh = hi + 1;
        if (nh == (int)ARRAY_LEN(hist)) { memmove(hist, hist + 1, sizeof hist - sizeof *hist); nh--; }
        strlcpy(hist[nh++], cwd, PATH_MAX);
        hi = nh - 1;
    }
    off = 0;
    query[0] = 0;
    searching = false;
    for (int i = 0; i < n; i++) it[i].sel = false;
    refresh();
}
static void go_up(void) {
    char from[PATH_MAX], p[PATH_MAX];
    if (cwd[0] != '/' || !cwd[1]) return;
    strlcpy(from, cwd, sizeof from);
    parent(cwd, p);
    go(p, true);
    for (int i = 0; i < n; i++) if (!strcmp(it[i].path, from)) { select_only(i); reveal(i); }
}
static void open_item(int i) {
    if (plain_folder(i)) { char p[PATH_MAX]; strlcpy(p, it[i].path, sizeof p); go(p, true); }
    else if (in_trash()) dlg = D_TRASHED;
    else open_path(it[i].path);
}
static void open_chosen(void) {
    int k = nsel(), i = first();
    if (k == 1) open_item(i);
    else for (; i >= 0 && i < n; i++) if (it[i].sel) { if (plain_folder(i)) spawn_simple("/apps/files", it[i].path); else open_path(it[i].path); }
}

/* ---- file operations run in a thread of their own, so the window stays alive ---- */
enum { J_COPY, J_MOVE, J_TRASH, J_RESTORE, J_DELETE, J_EMPTY, J_BACK, J_EJECT };
static struct { struct thread t; bool on, force; int kind, err; char *list, *made, *from, dest[PATH_MAX]; const char *undo; u64 since; } job;
static struct { int kind; const char *label; char *list, *from; } undo;
static void line_add(char **l, const char *s) {
    size_t a = *l ? strlen(*l) : 0, b = strlen(s);
    char *g = realloc(*l, a + b + 2);
    if (!g) return;
    memcpy(g + a, s, b); g[a + b] = '\n'; g[a + b + 1] = 0;
    *l = g;
}
static void work(void *arg) {
    const char *l = job.list, *b = job.from;
    char p[PATH_MAX], to[PATH_MAX], dir[PATH_MAX];
    char *from = NULL;
    if (job.kind == J_EMPTY) { job.err = trash_empty(); if (!job.err) sound_play(SND_TRASH); return; }
    if (job.kind == J_EJECT) { job.err = volume_eject(job.dest, job.force); return; }
    while (!job.err && next_path(&l, p, sizeof p)) {
        to[0] = 0;
        switch (job.kind) {
        case J_COPY: unique_path(to, sizeof to, job.dest, path_base(p)); if ((job.err = copy_tree(p, to))) remove_tree(to); break; /* rather nothing than half of it */
        case J_MOVE:
            parent(p, dir);
            if (!strcmp(dir, job.dest) || (!strcmp(dir, USER_APPS) && !strcmp(job.dest, "/apps"))) continue; /* it is there already */
            if (system_item(p)) { job.err = -EPERM; continue; }
            unique_path(to, sizeof to, job.dest, path_base(p));
            job.err = move_tree(p, to);
            break;
        case J_TRASH: job.err = system_item(p) ? -EPERM : trash_put(p); path_join(to, sizeof to, TRASH, trash_name); break;
        case J_RESTORE: job.err = trash_restore(path_base(p), to, sizeof to); break;
        case J_DELETE:
            job.err = system_item(p) ? -EPERM : remove_tree(p);
            if (volume_part(p)) break;
            path_join(dir, sizeof dir, TRASH "/.from", path_base(p));
            unlink(dir);
            break;
        case J_BACK: if (next_path(&b, to, sizeof to)) { struct stat st; job.err = !stat(to, &st) ? -EEXIST : move_tree(p, to); } break;
        }
        if (!job.err && *to) { line_add(&job.made, to); line_add(&from, p); }
    }
    free(job.from);
    job.from = from;
}
static void start(int kind, const char *list, const char *dest, const char *undo_label) {
    if (job.on) return;
    free(job.list); free(job.made);
    if (kind != J_BACK) { free(job.from); job.from = NULL; }
    job.list = strdup(list); job.made = NULL; job.err = 0; job.kind = kind; job.undo = undo_label; job.since = clock_ms();
    strlcpy(job.dest, dest ? dest : "", sizeof job.dest);
    job.on = true;
    if (thread_start(&job.t, work, NULL) < 0) { work(NULL); job.t.done = 2; } /* no memory for a thread */
}
static void home_again(void) { if (volume_part(cwd)) go("/home", false); }
static void ejected(void) {
    char t[NAME_MAX + 32];
    if (job.err == -EBUSY) { dlg = D_BUSY; return; }
    if (job.err) { snprintf(msg, sizeof msg, "“%s” was not ejected. %s", path_base(job.dest), error_text(job.err)); dlg = D_ERROR; return; }
    snprintf(t, sizeof t, "“%s” can be pulled out", path_base(job.dest));
    notify(t, "Everything has been written.");
    if (!apart(cwd, job.dest)) home_again();
}
static void eject(const char *path, bool force) {
    char p[PATH_MAX];
    strlcpy(p, path, sizeof p);
    p[volume_part(p)] = 0;
    job.force = force;
    if (*p) start(J_EJECT, "", p, NULL);
}
static bool contains(const char *list, const char *dir) { /* one of these folders is dir, or it is inside of one */
    char p[PATH_MAX];
    while (next_path(&list, p, sizeof p)) { size_t l = strlen(p); if (!strncmp(p, dir, l) && (!dir[l] || dir[l] == '/')) return true; }
    return false;
}
static void ask_delete(char *list) { free(doomed); doomed = list; dlg = D_DELETE; }
static void finish(void) {
    static const char *const what[] = {"copied", "moved", "moved to the Trash", "put back", "deleted", "deleted", "moved back", "ejected"};
    char p[PATH_MAX];
    const char *l = job.made;
    if (job.t.done == 1) thread_join(&job.t);
    job.on = false;
    if (job.kind == J_EJECT) { ejected(); return; }
    if (job.err) {
        if (volume_part(job.dest) && job.err == -EINVAL && !contains(job.list, job.dest)) strlcpy(msg, "One of the names contains a character that is not possible on this drive, for example : or ?.", sizeof msg);
        else if (volume_part(job.dest) && job.err == -EFBIG) strlcpy(msg, "The format of this drive only allows files of up to 4 GB.", sizeof msg);
        else if (job.err == -EPERM) strlcpy(msg, "This item belongs to the system. Xevyron OS needs it to work, so it stays where it is.", sizeof msg);
        else snprintf(msg, sizeof msg, "Not everything could be %s. %s", what[job.kind], job.err == -EINVAL ? "A folder cannot be put into itself." : error_text(job.err));
        dlg = D_ERROR;
    }
    if (job.undo && job.made) {
        free(undo.list); free(undo.from);
        undo.label = job.undo; undo.kind = job.kind;
        l = undo.list = job.made; undo.from = job.from;
        job.made = job.from = NULL;
    }
    for (int i = 0; i < n; i++) it[i].sel = false;
    cur = -1;
    refresh();
    while (l && next_path(&l, p, sizeof p)) for (int i = 0; i < n; i++) if (!strcmp(it[i].path, p)) { it[i].sel = true; cur = anchor = i; }
    reveal(cur);
}
static void undo_last(void) {
    if (!undo.label || job.on) return;
    int k = undo.kind;
    if (k == J_COPY && volume_part(undo.list)) { ask_delete(strdup(undo.list)); undo.label = NULL; return; }
    if (k == J_MOVE || k == J_BACK) { free(job.from); job.from = undo.from; undo.from = NULL; }
    start(k == J_COPY ? J_TRASH : k == J_TRASH ? J_RESTORE : J_BACK, undo.list, NULL, NULL);
    undo.label = NULL;
}
static void trash(const char *list) { if (volume_part(list)) ask_delete(strdup(list)); else start(J_TRASH, list, NULL, "Undo Move to Trash"); }
static void trash_chosen(void) { if (nsel()) { char *l = chosen(-1); trash(l); free(l); } }
static void copy_chosen(bool cut) { if (nsel()) { char *l = chosen(-1); clip_set_files(l, cut); free(l); } }
static void paste(void) {
    bool cut;
    char *l = clip_get_files(&cut);
    if (!l || cwd[0] != '/') { free(l); return; }
    start(cut ? J_MOVE : J_COPY, l, cwd, cut ? "Undo Move" : "Undo Copy");
    if (cut) clip_set(l, strlen(l)); /* a second paste would find nothing */
    free(l);
}
static void duplicate(void) { char *l = chosen(-1), d[PATH_MAX]; parent(l, d); char *nl = strchr(d, '\n'); if (nl) *nl = 0; if (*l) start(J_COPY, l, cwd[0] == '/' ? cwd : d, "Undo Duplicate"); free(l); }
static void start_naming(int i) {
    if (i < 0) return;
    if (system_item(it[i].path)) { strlcpy(msg, "This item belongs to the system and keeps its name.", sizeof msg); dlg = D_ERROR; return; }
    if (own_app(it[i].path) && app_find(it[i].path)) { strlcpy(msg, "An application keeps its name. Its folder has to be called like the application itself.", sizeof msg); dlg = D_ERROR; return; }
    select_only(i);
    naming = i;
    strlcpy(name_buf, path_base(it[i].path), sizeof name_buf);
    name_first = true;
    reveal(i);
}
static void remember(int kind, const char *label, const char *now, const char *before) {
    free(undo.list); free(undo.from);
    undo.list = undo.from = NULL;
    line_add(&undo.list, now); line_add(&undo.from, before);
    undo.kind = kind; undo.label = label;
}
static void end_naming(void) {
    char to[PATH_MAX], old[PATH_MAX], dir[PATH_MAX];
    int i = naming;
    struct stat st;
    naming = -1;
    if (i < 0 || !*name_buf || !strcmp(name_buf, path_base(it[i].path))) return;
    strlcpy(old, it[i].path, sizeof old);
    parent(old, dir);
    path_join(to, sizeof to, dir, name_buf);
    int e = strchr(name_buf, '/') ? -EINVAL : !stat(to, &st) ? -EEXIST : rename(old, to);
    if (e) { snprintf(msg, sizeof msg, e == -EEXIST ? "The name “%s” is already taken." : "“%s” is not a possible name.", name_buf); dlg = D_ERROR; return; }
    remember(J_MOVE, "Undo Rename", to, old);
    free(it[i].path);
    it[i].path = strdup(to); /* keeps the selection while the folder is read again */
    refresh();
    reveal(cur);
}
static void create(bool folder) {
    char p[PATH_MAX];
    if (cwd[0] != '/') return;
    unique_path(p, sizeof p, cwd, folder ? "New Folder" : "New Text File.txt");
    int e = folder ? mkdir(p) : open(p, O_WRONLY | O_CREAT | O_EXCL);
    if (e < 0) { snprintf(msg, sizeof msg, "“%s” could not be created. %s", path_base(p), error_text(e)); dlg = D_ERROR; return; }
    if (!folder) close(e);
    remember(J_COPY, folder ? "Undo New Folder" : "Undo New File", p, "");
    query[0] = 0;
    refresh();
    for (int i = 0; i < n; i++) if (!strcmp(it[i].path, p)) start_naming(i);
}
static void info_for(const char *p) { char a[PATH_MAX + 8]; snprintf(a, sizeof a, "info:%s", p); spawn_simple("/apps/files", a); }

/* ---- small pictures ---- */
static struct thumb { char *path; i64 mtime; u64 used; struct canvas c; } thumbs[48];
static const struct item *want;
static const struct canvas *thumb(const struct item *i, u64 now) {
    for (int k = 0; k < (int)ARRAY_LEN(thumbs); k++) if (thumbs[k].path && thumbs[k].mtime == i->mtime && !strcmp(thumbs[k].path, i->path)) { thumbs[k].used = now; return thumbs[k].c.px ? &thumbs[k].c : NULL; }
    if (!want && i->size < 64 << 20) want = i;
    return NULL;
}
static void thumb_load(u64 now) { /* one per frame */
    struct thumb *t = thumbs;
    struct canvas full = {0};
    for (int k = 0; k < (int)ARRAY_LEN(thumbs); k++) if (thumbs[k].used < t->used) t = &thumbs[k];
    free(t->path);
    canvas_free(&t->c);
    *t = (struct thumb){strdup(want->path), want->mtime, now, {0}};
    if (picture_small(want->path, 128, &full)) {
        float k = 64.f / (float)MAX(full.w, full.h);
        t->c = canvas_scaled(&full, k < 1 ? (int)((float)full.w * k + .5f) : full.w, k < 1 ? (int)((float)full.h * k + .5f) : full.h);
        canvas_free(&full);
    }
}

/* ---- drawing items ---- */
static struct rect cell(int i) {
    return list_view ? R(V.x + 8, V.y + 4 + i * LIST_H - off, V.w - 20, LIST_H) : R(V.x + 8 + i % cols * cw, V.y + 4 + i / cols * GRID_H - off, cw, GRID_H);
}
static bool on_item(int i, int x, int y) {
    struct rect c = cell(i);
    if (list_view) return r_has(c, x, y);
    return r_has(R(c.x + (cw - 72) / 2, c.y, 72, 74), x, y) || r_has(R(c.x + 8, c.y + 74, cw - 16, 34), x, y);
}
static void name_field(struct ui *u, struct rect r) {
    g_round(&u->c, r, 6, T.bg);
    for (int i = 0; i < 3; i++) g_round_border(&u->c, r_inset(r, -i), 6 + i, ALPHA(T.accent, 230 - i * 70));
    if (name_first) { ui_focus(u, name_buf); char *d = strrchr(name_buf, '.'); ui_select(0, d && d != name_buf ? (int)(d - name_buf) : (int)strlen(name_buf)); name_first = false; }
    int e = ui_line(u, R(r.x + 6, r.y, r.w - 12, r.h), F_UI, name_buf, sizeof name_buf, "");
    if (u->key == KEY_ESC) { naming = -1; u->focus = 0; u->key = 0; u->again = true; }
    else if (e == 2 || u->focus != (u64)name_buf || (u->pressed && !ui_hover(u, r))) { u->focus = 0; end_naming(); u->again = true; }
}
static int split(const char *s, int w) { /* bytes of s in the first line */
    int k = 0, last = 0;
    while (s[k]) {
        int e = k + 1;
        while (((u8)s[e] & 0xC0) == 0x80) e++;
        if (text_wn(F_UI, s, e) > w) return last ? last : MAX(k, 1);
        k = e;
        if (s[k - 1] == ' ' || s[k - 1] == '-' || s[k - 1] == '_') last = k;
    }
    return k;
}
static void draw_grid(struct ui *u, int i, bool sel) {
    struct rect c = cell(i);
    float x = (float)(c.x + (cw - 64) / 2), y = (float)c.y + 6;
    if (sel) g_round(&u->c, R((int)x - 5, c.y + 1, 74, 74), 12, T.fill);
    const char *ic = file_icon(it[i].path, it[i].type);
    const struct canvas *t = strcmp(ic, "picture") ? NULL : thumb(&it[i], u->now);
    if (t) {
        struct rect p = R(c.x + (cw - t->w) / 2, c.y + 6 + (64 - t->h) / 2, t->w, t->h);
        g_shadow(&u->c, p, 4, 7, 2, 80);
        g_over_round(&u->c, p, 4, p.x, p.y, t, R(0, 0, t->w, t->h), 255);
        g_round_border(&u->c, p, 4, 0x28000000);
    } else icon_draw(&u->c, ic, x, y, 64);
    if (i == naming) { name_field(u, R(c.x + 2, c.y + 76, cw - 4, 24)); return; }
    const char *s = it[i].label;
    int w = cw - 18, k = split(s, w);
    for (int ln = 0; ln < 2 && *s; ln++) {
        char b[NAME_MAX + 1];
        strlcpy(b, s, ln || !s[k] ? sizeof b : (size_t)k + 1);
        size_t l = strlen(b);
        while (l && b[l - 1] == ' ') b[--l] = 0;
        int tw = MIN(text_w(F_UI, b), w);
        struct rect r = R(c.x + (cw - tw) / 2 - 6, c.y + 78 + ln * 17, tw + 12, 18);
        if (sel) g_round(&u->c, r, 6, u->focused ? T.accent : T.fill);
        g_text_fit(&u->c, F_UI, R(r.x + 5, r.y, r.w - 8, r.h), b, sel && u->focused ? T.on_accent : T.text, -1);
        s += k;
        k = (int)strlen(s);
    }
}
static int columns(int w[4]) { /* name, date, size, kind */
    w[1] = V.w > 470 ? 152 : 0; w[2] = 76; w[3] = V.w > 600 ? 130 : 0;
    return w[0] = V.w - 38 - w[1] - w[2] - w[3];
}
static void draw_row(struct ui *u, int i, bool sel) {
    struct rect c = cell(i);
    int w[4], x = c.x + 8;
    columns(w);
    if (sel) g_round(&u->c, c, 7, u->focused ? T.accent : T.fill);
    else if (i % 2) g_round(&u->c, c, 7, T.card);
    u32 t = sel && u->focused ? T.on_accent : T.text, m = sel && u->focused ? 0xD0FFFFFF : T.muted;
    icon_draw(&u->c, file_icon(it[i].path, it[i].type), (float)x, (float)c.y + 3, 20);
    if (i == naming) name_field(u, R(x + 24, c.y + 1, w[0] - 34, LIST_H - 2)); else g_text_fit(&u->c, F_UI, R(x + 28, c.y, w[0] - 40, LIST_H), it[i].label, t, -1);
    x += w[0];
    char b[48];
    if (w[1]) { date_label(b, sizeof b, it[i].mtime); g_text_fit(&u->c, F_UI, R(x, c.y, w[1] - 8, LIST_H), b, m, -1); }
    x += w[1];
    if (it[i].type == FT_FILE) format_size(b, sizeof b, it[i].size); else strlcpy(b, "–", sizeof b);
    g_text_fit(&u->c, F_UI, R(x, c.y, w[2] - 14, LIST_H), b, m, 1);
    x += w[2];
    if (w[3]) g_text_fit(&u->c, F_UI, R(x, c.y, w[3] - 6, LIST_H), file_kind(it[i].path, it[i].type), m, -1);
}

/* ---- menus ---- */
static const char *const sorts[] = {"Name", "Date Modified", "Size", "Kind"};
static void store_view(void) { char v[8]; snprintf(v, sizeof v, "%d%d%d%d%d", list_view, sort_by, reverse, no_bar, hidden); config_set("finder", v); }
static void sort_items(struct ui *u) {
    for (int i = 0; i < 4; i++) if (ui_command(u, sorts[i], NULL, sort_by == i ? CMD_ON : 0)) { reverse = sort_by == i && !reverse; sort_by = i; arrange(); store_view(); }
}
static void with_items(struct ui *u) {
    static const struct { const char *app, *kind; } a[] = {{"editor", NULL}, {"browser", "web"}, {"paint", "picture"}, {"terminal", "program"}};
    int i = first();
    ui_submenu(u, "Open With");
    for (int k = 0; k < 4; k++) {
        const struct appinfo *ai = app_find(a[k].app);
        bool ok = i >= 0 && it[i].type != FT_DIR && (!a[k].kind || !strcmp(file_icon(it[i].path, it[i].type), a[k].kind));
        if (ai && ui_command(u, ai->name, NULL, ok ? 0 : CMD_OFF)) app_open(ai->exec, it[i].path);
    }
    const struct appinfo *more;
    for (int k = 0; i >= 0 && it[i].type != FT_DIR && (more = app_for(it[i].path, k)); k++) if (ui_command(u, more->name, NULL, 0)) app_open(more->exec, it[i].path);
    ui_submenu_end(u);
}
static void item_commands(struct ui *u, bool popup) { /* shared by the File menu and the context menu */
    int k = nsel(), i = first(), one = k == 1 ? 0 : CMD_OFF, any = k ? 0 : CMD_OFF, busy = job.on || !k ? CMD_OFF : 0;
    if (in_trash()) {
        if (ui_command(u, "Put Back", NULL, busy)) { char *l = chosen(-1); start(J_RESTORE, l, NULL, NULL); free(l); }
        if (ui_command(u, "Delete Immediately…", popup ? NULL : "Delete", busy)) ask_delete(chosen(-1));
        ui_separator(u);
        if (ui_command(u, "Get Info", popup ? NULL : "Ctrl+I", any)) info_for(it[i].path);
        if (ui_command(u, "Empty Trash…", NULL, n && !job.on ? 0 : CMD_OFF)) dlg = D_EMPTY;
        return;
    }
    if (ui_command(u, "Open", popup ? NULL : "Enter", any)) open_chosen();
    if (popup && k == 1 && it[i].type == FT_DIR) { if (ui_command(u, "Open in New Window", NULL, 0)) spawn_simple("/apps/files", it[i].path); }
    else with_items(u);
    if (*query || in_recents()) if (ui_command(u, "Show in Folder", NULL, one)) { char p[PATH_MAX], d[PATH_MAX]; strlcpy(p, it[i].path, sizeof p); parent(p, d); go(d, true); for (int j = 0; j < n; j++) if (!strcmp(it[j].path, p)) { select_only(j); reveal(j); } return; }
    if (ui_command(u, "Quick Look", popup ? NULL : "Space", one)) look = i;
    ui_separator(u);
    if (ui_command(u, "Get Info", popup ? NULL : "Ctrl+I", any)) for (int j = 0; j < n; j++) if (it[j].sel) info_for(it[j].path);
    if (ui_command(u, "Rename", popup ? NULL : "F2", one)) start_naming(i);
    if (ui_command(u, "Duplicate", popup ? NULL : "Ctrl+D", busy)) duplicate();
    if (popup) {
        if (ui_command(u, "Copy", NULL, any)) copy_chosen(false);
        if (ui_command(u, "Copy Path", NULL, one)) clip_set(it[i].path, strlen(it[i].path));
    }
    ui_separator(u);
    if (k == 1 && volume_part(it[i].path) && !it[i].path[volume_part(it[i].path)]) { if (ui_command(u, "Eject", NULL, busy)) eject(it[i].path, false); }
    else if (ui_command(u, k && volume_part(it[i].path) ? "Delete Immediately…" : "Move to Trash", popup ? NULL : "Delete", busy)) trash_chosen();
}
static void menus(struct ui *u) {
    bool files = clip_has_files(), dir = cwd[0] == '/' && !in_trash();
    ui_menu(u, "File");
    if (ui_command(u, "New Finder Window", "Ctrl+N", 0)) spawn_simple("/apps/files", cwd[0] == '/' ? cwd : NULL);
    if (ui_command(u, "New Folder", "Ctrl+Shift+N", dir ? 0 : CMD_OFF)) create(true);
    if (ui_command(u, "New Text File", NULL, dir ? 0 : CMD_OFF)) create(false);
    ui_separator(u);
    item_commands(u, false);
    ui_separator(u);
    if (volume_part(cwd)) {
        char t[NAME_MAX + 16], root[PATH_MAX];
        strlcpy(root, cwd, sizeof root);
        root[volume_part(cwd)] = 0;
        snprintf(t, sizeof t, "Eject “%s”", path_base(root));
        if (ui_command(u, t, "Ctrl+E", job.on ? CMD_OFF : 0)) eject(root, false);
    }
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    if (u->focus) ui_edit_menu(u);
    else {
        ui_menu(u, "Edit");
        if (ui_command(u, undo.label ? undo.label : "Undo", "Ctrl+Z", undo.label && !job.on ? 0 : CMD_OFF)) undo_last();
        ui_separator(u);
        int any = nsel() ? 0 : CMD_OFF;
        if (ui_command(u, "Cut", "Ctrl+X", any)) copy_chosen(true);
        if (ui_command(u, "Copy", "Ctrl+C", any)) copy_chosen(false);
        if (ui_command(u, "Paste", "Ctrl+V", files && dir && !job.on ? 0 : CMD_OFF)) paste();
        ui_separator(u);
        if (ui_command(u, "Select All", "Ctrl+A", n ? 0 : CMD_OFF)) for (int i = 0; i < n; i++) it[i].sel = true;
        if (ui_command(u, "Find", "Ctrl+F", 0)) { searching = true; ui_focus(u, query); }
    }
    ui_menu(u, "View");
    if (ui_command(u, "as Icons", "Ctrl+1", list_view ? 0 : CMD_ON)) { list_view = false; off = 0; store_view(); }
    if (ui_command(u, "as List", "Ctrl+2", list_view ? CMD_ON : 0)) { list_view = true; off = 0; store_view(); }
    ui_separator(u);
    ui_submenu(u, "Sort By");
    sort_items(u);
    ui_submenu_end(u);
    ui_separator(u);
    if (ui_command(u, "Show Path Bar", NULL, no_bar ? 0 : CMD_ON)) { no_bar = !no_bar; store_view(); }
    if (ui_command(u, "Show Hidden Files", "Ctrl+H", hidden ? CMD_ON : 0)) { hidden = !hidden; store_view(); refresh(); }
    ui_menu(u, "Go");
    if (ui_command(u, "Back", "Alt+Left", hi > 0 ? 0 : CMD_OFF)) go(hist[--hi], false);
    if (ui_command(u, "Forward", "Alt+Right", hi < nh - 1 ? 0 : CMD_OFF)) go(hist[++hi], false);
    if (ui_command(u, "Enclosing Folder", "Alt+Up", dir && cwd[1] ? 0 : CMD_OFF)) go_up();
    ui_separator(u);
    for (int i = 0; i < (int)ARRAY_LEN(fav); i++) { if (!fav[i].sym) ui_separator(u); else if (ui_command(u, fav[i].name, NULL, 0)) go(fav[i].path, true); }
    for (int i = 0; i < nstick; i++) if (ui_command(u, path_base(stick[i].path), NULL, 0)) go(stick[i].path, true);
    ui_separator(u);
    if (ui_command(u, "Go to Folder…", "Ctrl+L", 0)) { strlcpy(input, cwd[0] == '/' ? cwd : "/home", sizeof input); dlg = D_GOTO; dlg_first = true; }
    if (ui_popup(u, "item")) { item_commands(u, true); ui_popup_end(u); }
    if (ui_popup(u, "folder")) {
        if (in_trash()) { if (ui_command(u, "Empty Trash…", NULL, n && !job.on ? 0 : CMD_OFF)) dlg = D_EMPTY; }
        else {
            if (ui_command(u, "New Folder", NULL, dir ? 0 : CMD_OFF)) create(true);
            if (ui_command(u, "New Text File", NULL, dir ? 0 : CMD_OFF)) create(false);
            ui_separator(u);
            if (ui_command(u, "Paste", NULL, files && dir && !job.on ? 0 : CMD_OFF)) paste();
            if (ui_command(u, "Open Terminal Here", NULL, dir ? 0 : CMD_OFF)) { chdir(cwd); spawn_simple("/apps/terminal", NULL); }
        }
        ui_separator(u);
        ui_submenu(u, "Sort By");
        sort_items(u);
        ui_submenu_end(u);
        if (ui_command(u, "Get Info", NULL, cwd[0] == '/' ? 0 : CMD_OFF)) info_for(cwd);
        ui_popup_end(u);
    }
    if (ui_popup(u, "sort")) { sort_items(u); ui_popup_end(u); }
}

/* ---- input ---- */
static void drop_on(struct ui *u, const char *dest, bool away) {
    bool copy = u->mods & MOD_CTRL || apart(dropped, dest); /* what is on another drive stays there */
    if (away) trash(dropped);
    else if (dest[0] == '/') start(copy ? J_COPY : J_MOVE, dropped, dest, copy ? "Undo Copy" : "Undo Move");
    dropped[0] = 0;
    u->again = true;
}
static void pointer(struct ui *u) {
    static int pressed = -1, bx, by;
    static bool was, band, toggle; /* toggle: a click with Ctrl takes the item out of the selection, unless it becomes a drag */
    int hit = -1;
    bool in = ui_hover(u, V) && u->mx < u->w - 14;
    if (naming >= 0) return;
    for (int i = 0; in && i < n && hit < 0; i++) if (on_item(i, u->mx, u->my)) hit = i;
    if (*dropped && in) { drop_on(u, hit >= 0 && plain_folder(hit) ? it[hit].path : cwd, in_trash() || (hit >= 0 && !strcmp(it[hit].path, TRASH))); return; }
    if (u->carry && hit >= 0 && plain_folder(hit)) { struct rect c = cell(hit); g_round_border(&u->c, list_view ? c : R(c.x + (cw - 76) / 2, c.y, 76, 76), 12, T.accent); g_round(&u->c, list_view ? c : R(c.x + (cw - 76) / 2, c.y, 76, 76), 12, T.select); }
    if (in && u->right) { u->focus = 0; if (hit >= 0 && !it[hit].sel) select_only(hit); else if (hit < 0) select_only(-1); ui_popup_open(u, hit >= 0 ? "item" : "folder"); return; }
    if (in && u->pressed) {
        bool ctrl = u->mods & MOD_CTRL, shift = u->mods & MOD_SHIFT;
        u->focus = 0;
        u->active = ui_id(V);
        pressed = hit;
        if (hit < 0) { if (!ctrl && !shift) select_only(-1); band = true; bx = u->mx; by = u->my - V.y + off; }
        else if (u->dbl) { pressed = -1; select_only(hit); open_item(hit); u->again = true; return; }
        else {
            was = it[hit].sel;
            toggle = ctrl && was;
            if (shift && anchor >= 0) { for (int i = 0; i < n; i++) it[i].sel = i >= MIN(anchor, hit) && i <= MAX(anchor, hit); cur = hit; }
            else if (ctrl) { it[hit].sel = true; cur = anchor = hit; }
            else if (!was) select_only(hit);
        }
        u->again = true;
    }
    if (pressed >= 0 && u->down && u->active == ui_id(V) && ABS(u->mx - u->press_x) + ABS(u->my - u->press_y) > 7) {
        char *l = chosen(pressed);
        l[MIN(strlen(l), (size_t)DRAG_MAX - 1)] = 0;
        pressed = -1;
        app_drag_file(l);
        free(l);
    }
    if (band && u->down && u->active == ui_id(V)) {
        int y = u->my - V.y + off, x = u->mx;
        struct rect b = R(MIN(bx, x), MIN(by, y) + V.y - off, ABS(x - bx) + 1, ABS(y - by) + 1);
        for (int i = 0; i < n; i++) {
            struct rect c = cell(i);
            bool s = !r_empty(r_and(list_view ? c : R(c.x + (cw - 64) / 2, c.y + 4, 64, 88), b)) && ABS(x - bx) + ABS(y - by) > 4;
            if (s || !(u->mods & (MOD_CTRL | MOD_SHIFT))) it[i].sel = s;
        }
        g_fill(&u->c, b, ALPHA(T.accent, 34));
        g_round_border(&u->c, b, 2, ALPHA(T.accent, 150));
        if (u->my < V.y || u->my > V.y + V.h) { off += u->my < V.y ? -14 : 14; u->moving = true; }
    }
    if (u->released) {
        if (pressed >= 0 && toggle && hit == pressed) it[hit].sel = false;
        else if (pressed >= 0 && was && hit == pressed && !(u->mods & (MOD_CTRL | MOD_SHIFT))) select_only(hit);
        if (band || pressed >= 0) u->again = true;
        pressed = -1;
        band = false;
    }
}
static void keyboard(struct ui *u) {
    static char typed[32];
    static u64 last;
    int step = 0, at = cur < 0 ? first() : cur;
    if (!u->key || u->focus) return;
    switch (u->key) {
    case KEY_LEFT: step = list_view ? 0 : -1; break;
    case KEY_RIGHT: step = list_view ? 0 : 1; break;
    case KEY_UP: step = list_view ? -1 : -cols; break;
    case KEY_DOWN: step = list_view ? 1 : cols; break;
    case KEY_PGUP: step = -MAX(1, V.h / (list_view ? LIST_H : GRID_H) * cols); break;
    case KEY_PGDN: step = MAX(1, V.h / (list_view ? LIST_H : GRID_H) * cols); break;
    case KEY_HOME: step = -n; break;
    case KEY_END: step = n; break;
    case KEY_BACKSPACE: go_up(); u->again = true; return;
    case KEY_ESC: select_only(-1); u->again = true; return;
    default:
        if (u->ch <= 32 || u->mods & (MOD_CTRL | MOD_ALT)) return;
        if (u->now - last > 900) typed[0] = 0;
        last = u->now;
        size_t l = strlen(typed);
        if (l < sizeof typed - 5) typed[l + (size_t)utf8_put(typed + l, (u32)u->ch)] = 0;
        for (int i = 0; i < n; i++) if (!strncasecmp(it[i].label, typed, strlen(typed))) { select_only(i); reveal(i); break; }
        u->again = true;
        return;
    }
    if (!n || !step) return;
    int to = at < 0 ? 0 : at + step;
    if (cols > 1 && step == -cols && to < 0) to = at;
    if (cols > 1 && step == cols && to >= n && at / cols == (n - 1) / cols) to = at;
    to = CLAMP(to, 0, n - 1);
    if (u->mods & MOD_SHIFT && anchor >= 0) { for (int i = 0; i < n; i++) it[i].sel = i >= MIN(anchor, to) && i <= MAX(anchor, to); cur = to; } else select_only(to);
    reveal(to);
    u->again = true;
}

/* ---- parts of the window ---- */
static void sidebar(struct ui *u) {
    static int soff;
    struct rect s = ui_sidebar(u, SIDE), old = u->c.clip;
    int h = 24 + nstick * 30;
    for (int i = 0; i < (int)ARRAY_LEN(fav); i++) h += fav[i].sym ? 30 : 32;
    ui_scroll(u, R(s.x, s.y, s.w + 8, s.h), h, &soff);
    u->c.clip = r_and(old, s);
    int y = s.y - soff;
    ui_heading(u, s.x + 10, y + 3, "Favourites");
    y += 22;
    for (int i = 0; i < (int)ARRAY_LEN(fav); i++) {
        if (!fav[i].sym) { ui_heading(u, s.x + 10, y + 12, fav[i].name); y += 32; continue; }
        struct rect r = R(s.x, y, s.w, 29);
        bool target = strcmp(fav[i].path, RECENTS) && ui_hover(u, r);
        if (u->carry && target) g_round(&u->c, r, 8, T.select);
        if (ui_side_item(u, r, fav[i].sym, fav[i].name, !strcmp(cwd, fav[i].path))) { go(fav[i].path, true); u->again = true; }
        if (*dropped && target) { if (!strncmp(fav[i].path, "/home/", 6)) mkdir(fav[i].path); drop_on(u, fav[i].path, !strcmp(fav[i].path, TRASH)); }
        y += 30;
        if (strcmp(fav[i].path, "/")) continue;
        for (int k = 0; k < nstick; k++, y += 30) {
            const char *p = stick[k].path;
            r = R(s.x, y, s.w, 29);
            target = ui_hover(u, r);
            if (!strcmp(cwd, p)) g_round(&u->c, r, 8, T.fill);
            if (u->carry && target) g_round(&u->c, r, 8, T.select);
            if (ui_tool(u, R(r.x + r.w - 30, y, 29, 29), "eject", false, !job.on)) { eject(p, false); u->again = true; }
            if (ui_side_item(u, R(r.x, y, r.w - 30, 29), "usb", path_base(p), false)) { go(p, true); u->again = true; }
            if (*dropped && target) drop_on(u, p, false);
        }
    }
    u->c.clip = old;
}
static void toolbar(struct ui *u) {
    int x = LEFT + 6, y = 11, w = u->w - LEFT;
    ui_toolbar(u, R(LEFT - 8, 0, u->w - LEFT + 8, TOOL_H + 6));
    ui_capsule(u, R(x, y, 72, 34));
    if (ui_tool(u, R(x, y, 36, 34), "chevron.left", false, hi > 0)) { go(hist[--hi], false); u->again = true; }
    if (ui_tool(u, R(x + 36, y, 36, 34), "chevron.right", false, hi < nh - 1)) { go(hist[++hi], false); u->again = true; }
    int open = CLAMP(w - 330, 130, 210), sw = (int)ui_anim(u, 0x5EA7C4, (float)(searching ? open : 34), 180), r = u->w - 12 - sw;
    if (searching) {
        int e = ui_search(u, R(r, y, sw, 34), query, sizeof query, "Search");
        if (e == 1) { if (*query) walk_start(); else refresh(); u->again = true; }
        if (u->key == KEY_ESC && u->focus == (u64)query) { query[0] = 0; searching = false; u->focus = 0; u->key = 0; refresh(); u->again = true; }
        if (!u->focus && !*query) searching = false;
    } else {
        ui_capsule(u, R(r, y, sw, 34));
        if (ui_tool(u, R(r + sw - 34, y, 34, 34), "search", false, true)) { searching = true; ui_focus(u, query); u->again = true; }
    }
    r -= 82;
    ui_capsule(u, R(r, y, 72, 34));
    if (ui_tool(u, R(r, y, 36, 34), "sort", false, true)) ui_popup_open(u, "sort");
    if (ui_tool(u, R(r + 36, y, 36, 34), "ellipsis.circle", false, true)) ui_popup_open(u, nsel() ? "item" : "folder");
    r -= 82;
    ui_capsule(u, R(r, y, 72, 34));
    if (ui_tool(u, R(r, y, 36, 34), "grid", !list_view, true) && list_view) { list_view = false; off = 0; store_view(); u->again = true; }
    if (ui_tool(u, R(r + 36, y, 36, 34), "list", list_view, true) && !list_view) { list_view = true; off = 0; store_view(); u->again = true; }
    char t[140];
    if (*query) snprintf(t, sizeof t, "Searching “%s”", in_recents() ? "Home" : title); else strlcpy(t, title, sizeof t);
    g_text_fit(&u->c, F_TITLE, R(x + 86, y, r - x - 96, 34), t, u->focused ? T.text : T.muted, -1);
}
static void list_header(struct ui *u) {
    int w[4], x = V.x + 16, y = TOOL_H;
    columns(w);
    g_fill(&u->c, R(V.x, y, V.w, 27), T.bg);
    for (int i = 0; i < 4; i++) {
        if (!w[i]) continue;
        struct rect r = R(x, y, w[i] - (i == 2 ? 14 : 6), 26);
        bool on = sort_by == i;
        g_text_fit(&u->c, F_SMALLB, r, sorts[i], on ? T.text : T.muted, i == 2 ? 1 : -1);
        if (on) sym_draw(&u->c, reverse ? "chevron.down" : "chevron.up", i == 2 ? (float)(r.x + r.w - text_w(F_SMALLB, sorts[i]) - 11) : (float)(r.x + text_w(F_SMALLB, sorts[i]) + 11), (float)y + 13, 11, T.muted);
        if (ui_click(u, r)) { reverse = on && !reverse; sort_by = i; arrange(); store_view(); u->again = true; }
        x += w[i];
    }
    g_fill(&u->c, R(V.x + 8, y + 26, V.w - 20, 1), T.line);
}
static void bottom_bar(struct ui *u, struct rect r) {
    char s[160], a[24], part[PATH_MAX], l[96];
    int k = nsel(), x = r.x + 12, i = first();
    g_fill(&u->c, r, T.bg);
    g_fill(&u->c, R(r.x + 8, r.y, r.w - 20, 1), T.line);
    format_size(a, sizeof a, vol.free_blocks * vol.block_size);
    if (k) { u64 b = 0; for (int j = 0; j < n; j++) if (it[j].sel && it[j].type == FT_FILE) b += it[j].size; format_size(a, sizeof a, b); snprintf(s, sizeof s, b ? "%d of %d selected, %s" : "%d of %d selected", k, n, a); }
    else snprintf(s, sizeof s, walk.on ? "Searching…" : "%d item%s, %s available", n, n == 1 ? "" : "s", a);
    int sw = text_w(F_SMALL, s);
    g_text_fit(&u->c, F_SMALL, R(r.x + r.w - sw - 18, r.y, sw + 4, r.h), s, T.muted, -1);
    const char *p = k == 1 && (*query || in_recents()) ? it[i].path : cwd;
    if (p[0] != '/') return;
    int end = r.x + r.w - sw - 34;
    const char *q = p;
    for (int part_no = 0;; part_no++) { /* every part of the path can be clicked */
        if (part_no) q = strchr(q + 1, '/');
        strlcpy(part, part_no ? p : "/", part_no && q ? MIN(sizeof part, (size_t)(q - p) + 1) : sizeof part);
        label_for(part, l, sizeof l);
        int lw = MIN(text_w(F_SMALL, l), 150) + 22;
        if (x + lw > end) break;
        struct rect b = R(x, r.y + 4, lw, r.h - 7);
        struct stat st;
        icon_draw(&u->c, file_icon(part, stat(part, &st) ? FT_DIR : st.type), (float)x, (float)r.y + 7, 16);
        g_text_fit(&u->c, F_SMALL, R(x + 20, r.y, lw - 18, r.h), l, ui_hover(u, b) ? T.text : T.muted, -1);
        if (ui_click(u, b) && strcmp(part, cwd)) { if (!stat(part, &st) && st.type == FT_DIR) go(part, true); u->again = true; return; }
        x += lw;
        if (!q || !p[1]) break;
        sym_draw(&u->c, "chevron.right", (float)x + 7, (float)r.y + (float)r.h / 2, 10, T.faint);
        x += 15;
    }
}
static void progress(struct ui *u) {
    static const char *const doing[] = {"Copying", "Moving", "Moving to Trash", "Putting back", "Deleting", "Emptying Trash", "Undoing", "Ejecting"};
    if (!job.on || u->now - job.since < 250) return;
    struct rect r = R(LEFT + (u->w - LEFT - 260) / 2, u->h - 96, 260, 46);
    g_shadow(&u->c, r, 23, 20, 5, 90);
    g_glass(&u->c, r, 23, GLASS_MENU, T.dark);
    char t[64];
    snprintf(t, sizeof t, "%s…", doing[job.kind]);
    g_text_fit(&u->c, F_MED, R(r.x + 20, r.y + 5, 220, 20), t, T.text, -1);
    struct rect b = R(r.x + 20, r.y + 30, r.w - 40, 5), old = u->c.clip;
    g_round(&u->c, b, 2, T.fill);
    u->c.clip = r_and(old, b);
    g_round(&u->c, R(b.x - 70 + (int)(u->now / 4 % (u64)(b.w + 70)), b.y, 70, 5), 2, T.accent);
    u->c.clip = old;
}
static void quick_look(struct ui *u) {
    static char shown[PATH_MAX], *text;
    static struct canvas pic;
    const struct item *i = &it[look];
    const char *ic = file_icon(i->path, i->type);
    if (strcmp(shown, i->path)) {
        free(text); text = NULL;
        canvas_free(&pic);
        strlcpy(shown, i->path, sizeof shown);
        struct canvas full;
        if (!strcmp(ic, "picture") && picture_small(i->path, MAX(u->w, u->h), &full)) {
            float k = MIN((float)(u->w - 120) / (float)full.w, (float)(u->h - 150) / (float)full.h);
            if (k < 1) { pic = canvas_scaled(&full, (int)((float)full.w * k), (int)((float)full.h * k)); canvas_free(&full); } else pic = full;
        } else if (i->type == FT_FILE && strcmp(ic, "program") && strncmp(i->path, "/apps/", 6) && i->size < 1 << 20) {
            text = (char *)read_file(i->path, NULL);
            if (text && strlen(text) < MIN(i->size, 64ul)) { free(text); text = NULL; } /* not text */
            if (text && strlen(text) > 6000) text[6000] = 0;
        }
    }
    int w = pic.px ? MAX(pic.w + 32, 300) : text ? MIN(620, u->w - 60) : 400, h = pic.px ? pic.h + 72 : text ? u->h - 90 : 200;
    struct rect r = ui_sheet(u, w, h), old = u->c.clip;
    g_text_fit(&u->c, F_BOLD, R(r.x + 50, r.y + 6, r.w - 100, 36), i->label, T.text, 0);
    bool done = ui_tool(u, R(r.x + 8, r.y + 7, 34, 34), "xmark", false, true);
    if (pic.px) g_over_round(&u->c, R(r.x + (r.w - pic.w) / 2, r.y + 48, pic.w, pic.h), 10, r.x + (r.w - pic.w) / 2, r.y + 48, &pic, R(0, 0, pic.w, pic.h), 255);
    else if (text) {
        struct rect p = R(r.x + 14, r.y + 46, r.w - 28, r.h - 60);
        g_round(&u->c, p, 12, T.dark ? 0x50000000 : 0xE0FFFFFF);
        u->c.clip = r_and(old, r_inset(p, 10));
        ui_text(u, strcmp(ic, "code") ? F_UI : F_MONO, r_inset(p, 14), text, T.text, true);
        u->c.clip = old;
    } else {
        char s[32], d[40];
        icon_draw(&u->c, ic, (float)r.x + 28, (float)r.y + 56, 112);
        format_size(s, sizeof s, i->size); date_label(d, sizeof d, i->mtime);
        g_text_fit(&u->c, F_TITLE, R(r.x + 160, r.y + 66, r.w - 180, 26), i->label, T.text, -1);
        g_text_fit(&u->c, F_UI, R(r.x + 160, r.y + 94, r.w - 180, 20), file_kind(i->path, i->type), T.muted, -1);
        if (i->type == FT_FILE) g_text_fit(&u->c, F_UI, R(r.x + 160, r.y + 114, r.w - 180, 20), s, T.muted, -1);
        g_text_fit(&u->c, F_UI, R(r.x + 160, r.y + (i->type == FT_FILE ? 134 : 114), r.w - 180, 20), d, T.muted, -1);
    }
    int step = u->key == KEY_LEFT || u->key == KEY_UP ? -1 : u->key == KEY_RIGHT || u->key == KEY_DOWN ? 1 : 0;
    if (step && look + step >= 0 && look + step < n) { look += step; select_only(look); reveal(look); u->again = true; }
    if (u->key == KEY_ESC || u->key == KEY_SPACE || (u->pressed && !r_has(r, u->mx, u->my))) done = true;
    if (u->key == KEY_ENTER) { int k = look; done = true; ui_sheet_end(u, true); look = -1; shown[0] = 0; open_item(k); return; }
    ui_sheet_end(u, done);
    if (done) { look = -1; shown[0] = 0; }
}
static void dialogs(struct ui *u) {
    static const char *const ok[] = {"OK"}, *const del[] = {"Delete", "Cancel"}, *const empty[] = {"Empty Trash", "Cancel"}, *const go_[] = {"Go", "Cancel"}, *const back[] = {"Put Back", "Cancel"}, *const anyway[] = {"Eject Anyway", "Cancel"};
    int r = -1;
    switch (dlg) {
    case D_ERROR: r = ui_dialog(u, "files", "That did not work", msg, ok, 1); break;
    case D_DELETE:
        r = ui_dialog(u, "trash.full", strchr(doomed, '\n') ? "Delete these items for good?" : "Delete this item for good?", volume_part(doomed) ? "What is on sticks and cards does not go to the Trash. It cannot be recovered afterwards." : "It cannot be recovered afterwards.", del, 2);
        if (!r) start(J_DELETE, doomed, NULL, NULL);
        break;
    case D_EMPTY:
        r = ui_dialog(u, "trash.full", "Empty the Trash?", "Everything in it is deleted for good. This cannot be undone.", empty, 2);
        if (!r) { start(J_EMPTY, "", NULL, NULL); undo.label = NULL; }
        break;
    case D_TRASHED:
        r = ui_dialog(u, "trash.full", "This item is in the Trash", "Put it back to where it was to open it.", back, 2);
        if (!r) { char *l = chosen(-1); start(J_RESTORE, l, NULL, NULL); free(l); }
        break;
    case D_BUSY:
        snprintf(msg, sizeof msg, "“%s” is in use", path_base(job.dest));
        r = ui_dialog(u, "drive.usb", msg, "Files on it are still open. What has not been saved is lost when it is ejected anyway.", anyway, 2);
        if (!r) eject(job.dest, true);
        break;
    case D_GOTO:
        r = ui_prompt(u, "Go to the folder:", input, sizeof input, go_, dlg_first);
        dlg_first = false;
        if (!r) { dlg = D_NONE; go(input, true); return; }
        break;
    default: return;
    }
    if (r >= 0) { dlg = D_NONE; u->again = true; }
}

static bool sticks(void) { /* have some come or gone? */
    static i64 seen_ = -1;
    i64 c = SC(volume, VOLUME_CHANGED);
    if (c == seen_) return false;
    seen_ = c;
    nstick = MAX(volumes_mine(stick, (int)ARRAY_LEN(stick)), 0);
    return true;
}
static void frame(struct ui *u) {
    static bool loaded;
    if (!loaded) { loaded = true; sticks(); refresh(); }
    if (job.on && job.t.done) finish();
    if (walk.on) walk_step();
    if (job.on || walk.on) u->moving = true;
    int foot = no_bar ? 0 : 30, top = TOOL_H + (list_view ? 27 : 0), bar = in_trash() && !*query ? 44 : 0;
    V = R(LEFT, top + bar, u->w - LEFT, u->h - top - bar - foot);
    cols = list_view ? 1 : MAX(1, (V.w - 16) / 108);
    cw = (V.w - 16) / cols;
    menus(u);
    ui_scroll(u, V, (list_view ? n * LIST_H : (n + cols - 1) / cols * GRID_H) + 14, &off);
    keyboard(u);
    off = CLAMP(off, 0, MAX(0, (list_view ? n * LIST_H : (n + cols - 1) / cols * GRID_H) + 14 - V.h));
    struct rect old = u->c.clip;
    u->c.clip = R(LEFT, 0, V.w, u->h - foot);
    want = NULL;
    for (int i = 0; i < n; i++) { struct rect c = cell(i); if (c.y + c.h > 0 && c.y < V.y + V.h) { if (list_view) draw_row(u, i, it[i].sel); else draw_grid(u, i, it[i].sel); } }
    if (!n && !walk.on) {
        sym_draw(&u->c, *query ? "search" : in_trash() ? "trash" : "folder", (float)V.x + (float)V.w / 2, (float)V.y + (float)V.h / 2 - 26, 44, T.faint);
        g_text_fit(&u->c, F_UI, R(V.x, V.y + V.h / 2 + 6, V.w, 24), *query ? "No results" : in_trash() ? "The Trash is empty" : "This folder is empty", T.muted, 0);
    }
    pointer(u);
    u->c.clip = old;
    if (want) { thumb_load(u->now); u->moving = true; }
    toolbar(u);
    if (list_view) list_header(u);
    if (bar) {
        g_fill(&u->c, R(V.x, top, V.w, bar), T.bg);
        g_text_fit(&u->c, F_UI, R(V.x + 16, top, V.w - 130, bar), "Items stay here until you empty the Trash.", T.muted, -1);
        if (ui_button2(u, R(u->w - 104, top + 8, 88, 28), "Empty…", BTN_NORMAL, n && !job.on)) dlg = D_EMPTY;
        g_fill(&u->c, R(V.x + 8, top + bar - 1, V.w - 20, 1), T.line);
    }
    if (foot) bottom_bar(u, R(LEFT, u->h - foot, u->w - LEFT, foot));
    sidebar(u);
    progress(u);
    if (look >= 0 && look < n && !dlg) quick_look(u);
    dialogs(u);
    dropped[0] = 0;
}
static void tick(void) { /* notice changes made by other programs */
    struct dirent *ls, *own;
    struct stat st;
    u64 now;
    if (sticks()) app_redraw();
    if (!job.on && volume_part(cwd)) { /* its drive may be gone */
        char p[PATH_MAX];
        strlcpy(p, cwd, sizeof p);
        p[volume_part(p)] = 0;
        if (stat(p, &st)) { naming = -1; home_again(); app_redraw(); return; }
    }
    if (job.on || walk.on || naming >= 0 || dlg || *query || cwd[0] != '/') return;
    int nown, k = read_folder(&ls, &own, &nown, &now);
    if (k < 0) { free(own); char p[PATH_MAX]; if (cwd[1] && strcmp(cwd, TRASH)) { parent(cwd, p); go(p, false); app_redraw(); } return; } /* the folder is gone */
    if (now != seen) { refresh(); app_redraw(); }
    free(ls); free(own);
}
static void take(const char *paths) { strlcpy(dropped, paths, sizeof dropped); }

/* ---- information window ---- */
static struct { char path[PATH_MAX], label[NAME_MAX + 1]; struct stat st; volatile u64 bytes; volatile u32 files, dirs; volatile bool done, stop; struct thread t; } inf;
static void measure(const char *p) {
    struct dirent *ls;
    int k = dir_list(p, &ls, true);
    char q[PATH_MAX];
    for (int i = 0; i < k && !inf.stop; i++) {
        if (ls[i].type != FT_DIR) { inf.files++; inf.bytes += ls[i].size; continue; }
        inf.dirs++;
        path_join(q, sizeof q, p, ls[i].name);
        measure(q);
    }
    free(ls);
}
static void measure_all(void *arg) { measure(inf.path); inf.done = true; }
static void info_line(struct ui *u, int *y, const char *k, const char *v) {
    g_text_fit(&u->c, F_UI, R(18, *y, 76, 20), k, T.muted, 1);
    int h = ui_text(u, F_UI, R(102, *y + 2, u->w - 120, 0), v, T.text, true);
    *y += MAX(h, 18) + 4;
}
static void info_frame(struct ui *u) {
    char t[128], a[32], d[PATH_MAX];
    int y = 128;
    ui_menu(u, "File");
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    ui_titlebar(u, "Info");
    icon_draw(&u->c, file_icon(inf.path, inf.st.type), 20, 46, 64);
    g_text_fit(&u->c, F_TITLE, R(98, 54, u->w - 116, 24), inf.label, T.text, -1);
    bool dir = inf.st.type == FT_DIR;
    format_size(a, sizeof a, dir ? inf.bytes : inf.st.size);
    g_text_fit(&u->c, F_UI, R(98, 78, u->w - 116, 20), a, T.muted, -1);
    g_fill(&u->c, R(18, 120, u->w - 36, 1), T.line);
    y = 132;
    info_line(u, &y, "Kind:", file_kind(inf.path, inf.st.type));
    if (dir) snprintf(t, sizeof t, "%s for %u file%s and %u folder%s%s", a, inf.files, inf.files == 1 ? "" : "s", inf.dirs, inf.dirs == 1 ? "" : "s", inf.done ? "" : " …");
    else snprintf(t, sizeof t, "%s (%lu bytes)", a, (unsigned long)inf.st.size);
    info_line(u, &y, "Size:", t);
    parent(inf.path, d);
    if (strcmp(inf.path, "/")) info_line(u, &y, "Where:", d);
    date_label(t, sizeof t, inf.st.ctime); info_line(u, &y, "Created:", t);
    date_label(t, sizeof t, inf.st.mtime); info_line(u, &y, "Modified:", t);
    if (!strcmp(inf.path, "/") || (volume_part(inf.path) && !inf.path[volume_part(inf.path)])) {
        SC(statfs, inf.path, &vol);
        format_size(a, sizeof a, vol.blocks * vol.block_size); snprintf(t, sizeof t, "%s, %s", a, vol.type); info_line(u, &y, "Capacity:", t);
        format_size(a, sizeof a, vol.free_blocks * vol.block_size); info_line(u, &y, "Available:", a);
    }
    if (ui_button(u, R(u->w - 104, u->h - 46, 86, 30), "Open")) { open_path(inf.path); app_quit(); }
    if (u->key == KEY_ESC) app_quit();
    if (!inf.done) u->moving = true;
}

/* ---- widget: what was changed last ---- */
static struct latest { char path[PATH_MAX]; u32 type; i64 time; } latest[4];
static int nlatest;
static void look_through(const char *dir, int depth) {
    struct dirent *l;
    struct stat st;
    int count = dir_list(dir, &l, false);
    for (int i = 0; i < count; i++) {
        struct latest f = {.type = l[i].type};
        path_join(f.path, sizeof f.path, dir, l[i].name);
        if (l[i].type == FT_DIR) { if (depth < 3 && strcmp(f.path, USER_APPS)) look_through(f.path, depth + 1); continue; }
        if (l[i].type != FT_FILE || stat(f.path, &st)) continue;
        f.time = st.mtime;
        for (int k = 0; k < 4; k++) if (k >= nlatest || latest[k].time < f.time) { memmove(latest + k + 1, latest + k, sizeof *latest * (size_t)(3 - k)); latest[k] = f; nlatest = MIN(nlatest + 1, 4); break; }
    }
    if (count >= 0) free(l);
}
static void latest_tick(void) { nlatest = 0; look_through("/home", 0); app_redraw(); }
static void latest_widget(struct ui *u) {
    static bool looked;
    if (!looked) { looked = true; latest_tick(); }
    widget_ground(u, 0);
    g_text_fit(&u->c, F_BOLD, R(18, 12, 200, 20), "Recent Files", T.text, -1);
    for (int i = 0; i < nlatest; i++) {
        struct rect r = R(10, 36 + i * 28, u->w - 20, 28);
        char t[48];
        if (ui_hover(u, r)) g_round(&u->c, r, 9, T.hover);
        icon_draw(&u->c, file_icon(latest[i].path, latest[i].type), (float)r.x + 8, (float)r.y + 4, 20);
        g_text_fit(&u->c, F_UI, R(r.x + 36, r.y, r.w - 166, 28), path_base(latest[i].path), T.text, -1);
        date_label(t, sizeof t, latest[i].time);
        g_text_fit(&u->c, F_SMALL, R(r.x + r.w - 128, r.y, 120, 28), t, T.muted, 1);
        if (ui_click(u, r)) open_path(latest[i].path);
    }
    if (!nlatest) g_text_fit(&u->c, F_UI, R(0, 40, u->w, 90), "No files yet", T.muted, 0);
}

int main(int argc, char **argv) {
    icon_picture = picture_load;
    static const struct widget widgets[] = {{"recent", latest_widget, latest_tick, 5000}};
    int shown = widget_run(widgets, 1, argc, argv);
    if (shown >= 0) return shown;
    const char *arg = argc > 1 ? argv[1] : "/home";
    char v[8];
    if (!strncmp(arg, "info:", 5)) {
        strlcpy(inf.path, arg + 5, sizeof inf.path);
        if (stat(inf.path, &inf.st)) return 1;
        label_for(inf.path, inf.label, sizeof inf.label);
        char t[NAME_MAX + 16];
        snprintf(t, sizeof t, "%s Info", inf.label);
        if (inf.st.type != FT_DIR || thread_start(&inf.t, measure_all, NULL) < 0) inf.done = true;
        struct app a = {.title = t, .icon = "files", .w = 330, .h = 360, .flags = WIN_FIXED, .frame = info_frame};
        int r = app_run(&a);
        inf.stop = true;
        return r;
    }
    if (config_get("finder", v, sizeof v) && strlen(v) == 5) { list_view = v[0] == '1'; sort_by = CLAMP(v[1] - '0', 0, 3); reverse = v[2] == '1'; no_bar = v[3] == '1'; hidden = v[4] == '1'; }
    struct app a = {.title = "Finder", .icon = "files", .w = 920, .h = 560, .min_w = 600, .min_h = 340, .frame = frame, .tick = tick, .tick_ms = 1000, .on_drop = take};
    app_prepare(&a);
    struct stat st;
    if (strcmp(arg, RECENTS) && (stat(arg, &st) || st.type != FT_DIR)) { if (!strcmp(arg, TRASH)) mkdir(TRASH); else if (!stat(arg, &st)) { parent(arg, cwd); arg = cwd; } else arg = "/home"; }
    if (arg != cwd) strlcpy(cwd, arg, sizeof cwd);
    strlcpy(hist[nh++], cwd, PATH_MAX);
    int r = app_run(&a);
    if (job.on) thread_join(&job.t); /* do not leave a copy half done */
    return r;
}
