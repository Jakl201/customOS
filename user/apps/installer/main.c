/* Install to Disk. The user chooses a drive, reads what will be deleted, and confirms it with a word. Nothing is written before that. */
#include "installer.h"
#include <gui.h>

#define M 30                                /* margin at the sides */
#define ROW 54
#define WORD "ERASE"
enum { P_DRIVES, P_WARNING, P_WORK, P_DONE, P_FAILED, P_NOT };
static int page, chosen = -1, off, voff;
static struct drive list[16], fresh[16];
static int count, answer;                   /* how many there are; what the search said */
static bool looking, keep = true, first = true;
static char word[16];
static struct hwinfo hw;
static struct job job;
static struct thread looker, worker;

/* ---- finding drives: the first time this can take a few seconds ---- */
static void look(void *arg) { answer = drives_load(fresh, (int)ARRAY_LEN(fresh)); }
static void look_again(void) {
    if (looking) return;
    page = P_DRIVES;
    chosen = -1;
    count = off = 0;
    looking = thread_start(&looker, look, NULL) >= 0;
    if (!looking) answer = -ENOMEM;
}
static const char *unusable(const struct drive *d) { /* why nothing can be installed on it, NULL: it can */
    if (d->d.flags & DISK_SOURCE) return "Xevyron OS was started from this drive";
    if (d->d.bus == DISK_USB) return "Xevyron OS needs a built-in drive";
    if (d->d.flags & DISK_IN_USE || d->error == -EBUSY) return "In use";
    if (d->error) return "This drive cannot be read";
    if (d->d.sectors * 512 < MIN_DRIVE) return "Too small, Xevyron OS needs 1 GB";
    return NULL;
}
static const char *kind(const struct drive *d) { return d->d.bus == DISK_NVME ? "NVMe" : d->d.bus == DISK_USB ? "USB" : "SATA"; }
static void size_of(char *out, size_t cap, const struct drive *d) { format_size(out, cap, d->d.sectors * 512); }

/* ---- pieces ---- */
static struct rect inner(struct ui *u, int y, int h) { return R(M, y, u->w - 2 * M, h); }
static int text(struct ui *u, int font, int y, const char *s, u32 col) { return y + ui_text(u, font, inner(u, y, 0), s, col, true); }
static void middle(struct ui *u, int font, int y, const char *s, u32 col) { g_text_fit(&u->c, font, inner(u, y, font_get(font)->height + 4), s, col, 0); }
static int centred(struct ui *u, int font, int y, int w, const char *s, u32 col) { /* several lines, each in the middle */
    int lh = font_get(font)->height + 3;
    for (const char *p = s; *p; y += lh) {
        int n = 0, last = 0;
        while (p[n] && p[n] != '\n' && text_wn(font, p, n + 1) <= w) { if (p[n] == ' ') last = n; n++; }
        if (p[n] && p[n] != '\n' && last) n = last;
        g_text_n(&u->c, font, (u->w - text_wn(font, p, n)) / 2, y, p, n, col);
        p += n;
        while (*p == ' ') p++;
        if (*p == '\n') p++;
    }
    return y;
}
static bool foot(struct ui *u, int *right, const char *label, int kind_, bool on) { /* buttons in the lower right corner, from the right */
    int w = MAX(92, text_w(F_MED, label) + 34);
    *right -= w;
    bool hit = ui_button2(u, R(*right, u->h - 50, w, 32), label, kind_, on);
    *right -= 10;
    return hit;
}
static void spinner(struct ui *u, float x, float y, float r) {
    float a = (float)(u->now % 900) / 900 * 2 * (float)PI;
    struct paint p = solid(T.accent), back = solid(T.fill);
    path_new(0, 0, 1, 1); path_arc(x, y, r, 0, 2 * (float)PI); g_stroke(&u->c, r / 4, &back);
    path_new(0, 0, 1, 1); path_arc(x, y, r, a, a + 1.6f); g_stroke(&u->c, r / 4, &p);
    u->moving = true;
}
static void option(struct ui *u, int y, const char *label, const char *note, bool *v) {
    struct rect r = R(M + 16, y, u->w - 2 * M - 32, ROW);
    g_text_fit(&u->c, F_UI, R(r.x, y + 8, r.w - 60, 20), label, T.text, -1);
    g_text_fit(&u->c, F_SMALL, R(r.x, y + 28, r.w - 60, 17), note, T.muted, -1);
    ui_switch(u, r, v);
}

/* ---- pages ---- */
static void drives_page(struct ui *u) {
    char a[96], b[24];
    int y = TOOL_H + 6, end = u->h - 64, right = u->w - M;
    y = text(u, F_UI, y, "Xevyron OS runs from memory now. Installed on a drive of this computer, it starts without the USB stick or disc, and your files and settings stay when the computer is switched off.", T.muted) + 14;
    g_text(&u->c, F_BOLD, M + 4, y, "Which drive?", T.text);
    y += 26;
    int options = 2 * ROW, room = end - y - options - 48, want = MAX(count, 1) * ROW + 8, h = CLAMP(want, ROW + 8, MAX(room, ROW + 8));
    struct rect v = inner(u, y, h), old = u->c.clip;
    ui_card(u, v);
    if (looking) {
        spinner(u, (float)v.x + 38, (float)v.y + (float)h / 2, 9);
        g_text_fit(&u->c, F_UI, R(v.x + 62, v.y, v.w - 70, h), "Looking for drives…", T.muted, -1);
    } else if (!count) {
        g_text_fit(&u->c, F_UI, R(v.x + 16, v.y + 8, v.w - 32, 22), answer < 0 ? error_text(answer) : "No drive was found.", T.text, -1);
        g_text_fit(&u->c, F_SMALL, R(v.x + 16, v.y + 31, v.w - 32, 18), "Xevyron OS can use SATA and NVMe drives. USB drives are not supported.", T.muted, -1);
    }
    ui_scroll(u, v, want, &off);
    u->c.clip = r_and(old, r_inset(v, 1));
    for (int i = 0; i < count; i++) {
        struct rect r = R(v.x, v.y + 4 + i * ROW - off, v.w, ROW), in = R(r.x + 4, r.y, r.w - 8, ROW);
        const char *no = unusable(&list[i]);
        u32 c = no ? T.faint : T.text;
        if (r.y + ROW < v.y || r.y > v.y + v.h) continue;
        if (i == chosen) g_round(&u->c, in, 11, T.select); else if (!no && ui_hover(u, in)) g_round(&u->c, in, 11, T.card);
        icon_draw(&u->c, "drive", (float)r.x + 14, (float)r.y + 7, 40);
        size_of(b, sizeof b, &list[i]);
        g_text_fit(&u->c, F_MED, R(r.x + 66, r.y + 8, r.w - 190, 20), drive_name(&list[i]), c, -1);
        if (no) strlcpy(a, no, sizeof a); else drive_contents(a, sizeof a, &list[i]);
        g_text_fit(&u->c, F_SMALL, R(r.x + 66, r.y + 28, r.w - 130, 17), a, no ? T.faint : T.muted, -1);
        snprintf(a, sizeof a, "%s, %s", b, kind(&list[i]));
        g_text_fit(&u->c, F_UI, R(r.x + r.w - 170, r.y, 126, ROW), a, no ? T.faint : T.muted, 1);
        if (i == chosen) sym_draw(&u->c, "check", (float)(r.x + r.w) - 24, (float)r.y + ROW / 2.f, 18, T.text);
        if (!no && ui_click(u, in)) { chosen = i; u->again = true; }
    }
    u->c.clip = old;
    y += h + 14;
    ui_card(u, inner(u, y, options));
    option(u, y, "Copy my files and settings", "Also programs you have added. Off: Xevyron OS is installed as it was delivered.", &keep);
    g_fill(&u->c, R(M + 16, y + ROW, u->w - 2 * M - 32, 1), T.line);
    option(u, y + ROW, "Start Xevyron OS when the computer is switched on", "Other systems stay in the boot menu of the computer.", &first);

    int step = u->key == KEY_DOWN ? 1 : u->key == KEY_UP ? -1 : 0;
    for (int i = chosen < 0 ? (step > 0 ? 0 : count - 1) : chosen + step; step && i >= 0 && i < count; i += step) if (!unusable(&list[i])) { chosen = i; u->again = true; break; }
    if (chosen >= 0 && step) off = CLAMP(off, (chosen + 1) * ROW + 8 - h, chosen * ROW);
    if (foot(u, &right, "Continue…", BTN_PRIMARY, chosen >= 0) || (chosen >= 0 && u->key == KEY_ENTER)) { page = P_WARNING; word[0] = 0; voff = 0; u->focus = 0; u->again = true; }
    if (foot(u, &right, "Cancel", BTN_NORMAL, true)) app_quit();
}

static void begin(void) {
    job = (struct job){.target = list[chosen], .keep = keep, .first = first};
    write_file(BUSY_FILE, "", 0);
    page = P_WORK;
    if (thread_start(&worker, (void (*)(void *))install, &job) < 0) { unlink(BUSY_FILE); job.why = F_MEMORY; page = P_FAILED; }
}
static void warning_page(struct ui *u) {
    const struct drive *d = &list[chosen];
    char a[256], b[24];
    int y = TOOL_H + 4, x = M + 82, w = u->w - x - M, right = u->w - M, end = u->h - 64;
    icon_draw(&u->c, "warning", M, (float)y, 66);
    y += ui_text(u, F_TITLE, R(x, y, w, 0), "All data on this drive will be deleted!", T.danger, true) + 4;
    size_of(b, sizeof b, d);
    snprintf(a, sizeof a, "The installation erases the whole drive “%s” (%s, %s): all partitions, programs and files. They cannot be brought back.%s", drive_name(d), b, kind(d),
             d->raid ? " It belongs to a RAID volume, which is lost as a whole." : d->windows ? " Windows on this drive is lost as well." : "");
    y += ui_text(u, F_UI, R(x, y, w, 0), a, T.text, true) + 4;
    y += ui_text(u, F_UI, R(x, y, w, 0), "Other drives are not changed.", T.muted, true);
    y = MAX(y, TOOL_H + 74) + 14;

    g_text(&u->c, F_BOLD, M + 4, y, "This will be deleted", T.text);
    y += 26;
    int rows = d->count + (d->more > 0), h = CLAMP(MAX(rows, 1) * 30 + 10, 40, MAX(40, end - y - 92));
    struct rect v = inner(u, y, h), old = u->c.clip;
    ui_card(u, v);
    ui_scroll(u, v, rows * 30 + 10, &voff);
    u->c.clip = r_and(old, r_inset(v, 1));
    if (!rows) g_text_fit(&u->c, F_UI, R(v.x + 16, v.y, v.w - 32, h), d->used ? "Data that Xevyron OS does not recognise" : "Xevyron OS has found nothing on this drive.", T.muted, -1);
    for (int i = 0; i < rows; i++) {
        struct rect r = R(v.x + 16, v.y + 5 + i * 30 - voff, v.w - 32, 30);
        if (r.y + 30 < v.y || r.y > v.y + v.h) continue;
        if (i < d->count) drive_volume(a, sizeof a, &d->vol[i]); else snprintf(a, sizeof a, "and %d more", d->more);
        sym_draw(&u->c, "drive", (float)r.x + 9, (float)r.y + 15, 17, T.muted);
        g_text_fit(&u->c, F_UI, R(r.x + 28, r.y, r.w - 40, 30), a, T.text, -1);
    }
    u->c.clip = old;
    y += h + 16;

    if (!u->focus && !*word) ui_focus(u, word);
    int lw = text_w(F_UI, "To confirm, type " WORD " here:") + 14;
    g_text_fit(&u->c, F_UI, R(M + 4, y, lw, 32), "To confirm, type " WORD " here:", T.text, -1);
    ui_field(u, R(M + 4 + lw, y, 170, 32), word, sizeof word, "");
    bool sure = !strcasecmp(word, WORD); /* the Enter key does nothing here on purpose */
    if (foot(u, &right, "Erase and Install", BTN_DANGER, sure)) { begin(); u->focus = 0; u->again = true; return; }
    if (foot(u, &right, "Go Back", BTN_PRIMARY, true) || u->key == KEY_ESC) { page = P_DRIVES; word[0] = 0; u->focus = 0; u->again = true; }
}

static void work_page(struct ui *u) {
    static const char *const steps[STEPS] = {"Preparing", "Erasing the drive", "Copying Xevyron OS", "Checking the copy", "Setting up the start"};
    char a[160];
    int y = TOOL_H + 12, s = job.step, p = s == STEP_PLAN ? 0 : s == STEP_ERASE ? 2 : s == STEP_START ? 98 : 4 + job.percent * 94 / 100;
    icon_draw(&u->c, "installer", (float)u->w / 2 - 48, (float)y, 96);
    y += 108;
    middle(u, F_TITLE, y, "Installing Xevyron OS", T.text);
    y += 34;
    snprintf(a, sizeof a, "on “%s”", drive_name(&job.target));
    middle(u, F_UI, y, a, T.muted);
    y += 40;
    struct rect b = R(M + 40, y, u->w - 2 * M - 80, 8);
    g_round(&u->c, b, 4, T.fill);
    g_round(&u->c, R(b.x, b.y, MAX(8, b.w * p / 100), 8), 4, T.accent);
    y += 34;
    for (int i = 0; i < STEPS; i++, y += 28) {
        float cx = (float)b.x + 12, cy = (float)y + 13;
        if (i < s) sym_draw(&u->c, "check", cx, cy, 17, T.good); else if (i == s) spinner(u, cx, cy, 6.5f); else g_disc(&u->c, cx, cy, 2.6f, T.faint);
        g_text_fit(&u->c, i == s ? F_MED : F_UI, R(b.x + 32, y, b.w - 32, 26), steps[i], i > s ? T.faint : T.text, -1);
    }
    middle(u, F_UI, u->h - 48, "Do not switch the computer off.", T.muted);
}

static void done_page(struct ui *u) {
    char a[400];
    int y = TOOL_H + 26, right = u->w - M;
    icon_draw(&u->c, "tile:check:2DA84F", (float)u->w / 2 - 48, (float)y, 96);
    y += 112;
    middle(u, F_TITLE, y, "Xevyron OS is installed", T.text);
    y += 40;
    static const char menu[] = "To choose it, press F8, F11, F12 or Esc right after switching on, depending on the computer.";
    if (job.entry) snprintf(a, sizeof a, "Remove the USB stick or disc and restart the computer. It did not accept Xevyron OS on its list of systems, so it may start something else first. %s", menu);
    else if (!job.first) snprintf(a, sizeof a, "Remove the USB stick or disc and restart the computer. Xevyron OS is on its list of systems. %s", menu);
    else snprintf(a, sizeof a, "Remove the USB stick or disc and restart the computer. Xevyron OS then starts from “%s”.", drive_name(&job.target));
    y = centred(u, F_UI, y, u->w - 2 * M - 40, a, T.text) + 12;
    centred(u, F_UI, y, u->w - 2 * M - 40, job.keep ? "Your files and settings have been copied. What you change from now on is not copied any more and is lost with the restart." : "What you have saved in this session was not copied and is lost with the restart.", T.muted);
    if (foot(u, &right, "Restart", BTN_PRIMARY, true)) desktop_send(GUI_END, POWER_REBOOT, 0, 0);
    if (foot(u, &right, "Later", BTN_NORMAL, true)) app_quit();
}

static void failed_page(struct ui *u) {
    char a[PATH_MAX + 120];
    int y = TOOL_H + 26, right = u->w - M;
    const char *s = "Something went wrong inside the program.";
    switch (job.why) {
    case F_MEDIUM: s = "The copy of Xevyron OS in memory is damaged. Write XevyronOS.iso to the USB stick or disc again and start from it once more."; break;
    case F_MEMORY: s = "There is not enough free memory. Close other programs and try again."; break;
    case F_FILE: snprintf(a, sizeof a, "“%s” cannot be read.", job.detail); s = a; break;
    case F_SMALL: s = "There is not enough space on the drive for Xevyron OS and your files."; break;
    case F_MANY: s = "There are more files than fit on a Xevyron OS volume. Switch off “Copy my files and settings”, or delete some of them."; break;
    case F_GONE: s = "The drive is not there any more, or it is a different one now."; break;
    case F_BUSY: s = "The drive is in use."; break;
    case F_WRITE: s = "The drive reports an error when it is written to. It is protected or faulty."; break;
    case F_READ: s = "The drive reports an error when it is read. It is probably faulty."; break;
    case F_FORGETS: s = "The drive does not return what was written to it. It is faulty and should not be used any more."; break;
    case F_CHANGING: s = "Your files are being changed all the time. Close other programs and try again."; break;
    case F_INTERNAL: snprintf(a, sizeof a, "Something went wrong inside the program (%s).", *job.detail ? job.detail : "no details"); s = a; break;
    }
    icon_draw(&u->c, "warning", (float)u->w / 2 - 48, (float)y, 96);
    y += 112;
    middle(u, F_TITLE, y, "Xevyron OS was not installed", T.text);
    y += 40;
    y = centred(u, F_UI, y, u->w - 2 * M - 40, s, T.text) + 12;
    static const char *const state[] = {"Nothing has been changed on “%s”.", "“%s” could not be erased. What was on it may be damaged.", "“%s” has already been erased. What was on it is gone, and nothing can be started from it now."};
    snprintf(a, sizeof a, state[job.drive], drive_name(&job.target));
    centred(u, F_UI, y, u->w - 2 * M - 40, a, job.drive ? T.danger : T.muted);
    if (foot(u, &right, "Choose a Drive…", BTN_PRIMARY, true)) { look_again(); u->again = true; }
    if (foot(u, &right, "Close", BTN_NORMAL, true)) app_quit();
}

static void not_page(struct ui *u) {
    int y = TOOL_H + 26, right = u->w - M;
    bool bad = hw.live;
    icon_draw(&u->c, bad ? "warning" : "installer", (float)u->w / 2 - 48, (float)y, 96);
    y += 112;
    middle(u, F_TITLE, y, bad ? "This copy of Xevyron OS is damaged" : "Xevyron OS is already installed", T.text);
    centred(u, F_UI, y + 40, u->w - 2 * M - 40, bad ? "The USB stick or disc Xevyron OS was started from contains errors. It is not installed like this. Write XevyronOS.iso to it again and start from it once more."
                                                    : "This computer has started Xevyron OS from a drive. To put it on another computer, start that one from a USB stick or disc with Xevyron OS.", T.text);
    if (foot(u, &right, "Close", BTN_PRIMARY, true)) app_quit();
}

static bool may_close(void) {
    if (page == P_WORK) notify("Xevyron OS is being installed", "This window can be closed when that is finished.");
    return page != P_WORK;
}
static void frame(struct ui *u) {
    static void (*const pages[])(struct ui *) = {drives_page, warning_page, work_page, done_page, failed_page, not_page};
    ui_menu(u, "File");
    if (ui_command(u, "Close Window", "Ctrl+W", 0) && may_close()) app_quit();
    pages[page](u);
    ui_header(u, u->w, "Install to Disk", NULL);
}
static void tick(void) {
    if (looking && looker.done) {
        thread_join(&looker);
        looking = false;
        count = MAX(answer, 0);
        memcpy(list, fresh, sizeof list);
        app_redraw();
    }
    if (page != P_WORK) return;
    if (job.done) {
        thread_join(&worker);
        unlink(BUSY_FILE);
        page = job.why ? P_FAILED : P_DONE;
        if (!job.why) write_file(DONE_FILE, job.keep ? "all" : "", job.keep ? 3 : 0);
    }
    app_redraw();
}
int main(void) {
    static struct app a = {.title = "Install to Disk", .icon = "installer", .w = 620, .h = 570, .min_w = 560, .min_h = 480, .frame = frame, .tick = tick, .tick_ms = 60, .on_close = may_close};
    struct port one;
    if (port_open(&one, "installer", 0) == -EEXIST) { /* one is enough, and that shall be seen */
        struct msg m = {.type = GUI_SHOW};
        strlcpy(m.s + 4, a.icon, sizeof m.s - 4);
        return port_send(port_find("desktop"), &m) ? 1 : 0;
    }
    SC(hwinfo, &hw);
    if (hw.live == 1) look_again(); else page = P_NOT;
    return app_run(&a);
}
