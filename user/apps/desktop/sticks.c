/* Sticks, cards and drives that are plugged in: they are mounted by themselves, and whatever cannot be read says why. */
#include "desktop.h"

static struct volumeinfo vol[16];       /* what there was at the last look */
static int nvol;
static u32 handled, changed, lost;      /* handled: volumes up to this number have had their turn */
static bool looked;
static struct { struct thread th; bool on, eject, force; int offset, err; struct volumeinfo v; } job;
static struct volumeinfo busy;          /* the question is about this one */

static const char *name_of(const struct volumeinfo *v) { return *v->path ? path_base(v->path) : *v->label ? v->label : *v->model ? v->model : "USB Drive"; }
static void work(void *arg) { /* its own thread: both can take a while */
    job.err = job.eject ? volume_eject(job.v.name, job.force) : (int)SC(volume, VOLUME_MOUNT, job.v.name, job.offset);
}
static void start(const struct volumeinfo *v, bool eject, bool force) {
    job.v = *v;
    job.eject = eject; job.force = force;
    job.offset = timezone_offset();
    job.on = true;
    if (thread_start(&job.th, work, NULL) < 0) { work(NULL); job.th.done = 2; }
}
static void unreadable(const struct volumeinfo *v) {
    char t[128], b[200];
    snprintf(t, sizeof t, *v->label ? "“%s” cannot be read" : "This drive cannot be read", v->label);
    if (v->flags & VOLUME_FAILED) strlcpy(b, "It is damaged. Repair it on the computer where it was used last.", sizeof b);
    else snprintf(b, sizeof b, "%s%s%s. Xevyron OS reads FAT32, FAT16, FAT12 and exFAT.", *v->kind ? "It uses " : "Its format is unknown", v->kind, *v->kind && !strcmp(v->kind, "BitLocker") ? " and is encrypted" : "");
    toast_from("drive.usb", t, b);
}
static void eject_anyway(void) { if (!job.on) start(&busy, true, true); }
static void finish(void) {
    char t[128];
    if (job.th.done == 1) thread_join(&job.th);
    job.on = false;
    if (job.eject && job.err == -EBUSY) {
        busy = job.v;
        snprintf(t, sizeof t, "“%s” is in use", name_of(&job.v));
        confirm("drive.usb", t, "Files on it are still open. What has not been saved is lost when it is ejected anyway.", "Eject Anyway", eject_anyway);
    } else if (job.eject) {
        snprintf(t, sizeof t, job.err ? "“%s” was not ejected" : "“%s” can be pulled out", name_of(&job.v));
        toast_from("drive.usb", t, job.err ? error_text(job.err) : "Everything has been written.");
    } else if (job.err == -EIO || job.err == -EINVAL) { job.v.flags |= VOLUME_FAILED; unreadable(&job.v); }
    else if (job.err && job.err != -ENODEV) { snprintf(t, sizeof t, "“%s” was not opened", name_of(&job.v)); toast_from("drive.usb", t, error_text(job.err)); }
    desk_reload();
}
void stick_eject(const char *path) {
    struct volumeinfo v;
    if (!job.on && !volume_find(path, &v)) start(&v, true, false);
}
static bool only_strange(const struct volumeinfo *l, int n, const char *disk) { /* nothing on this disk is known */
    for (int i = 0; i < n; i++) if (!strcmp(l[i].disk, disk) && (*l[i].kind || l[i].flags & VOLUME_READABLE)) return false;
    return true;
}
int sticks_tick(void) { /* -> ms until it wants to be called again */
    static u64 next;
    if (job.on && job.th.done) { finish(); next = 0; }
    if (job.on) return 50;
    if (guard_active()) return 1000;
    if (now < next) return (int)(next - now);
    next = now + 1000;
    u32 c = (u32)SC(volume, VOLUME_CHANGED), l = (u32)SC(volume, VOLUME_LOST);
    if (looked && c == changed && l == lost) return 1000;
    static struct volumeinfo v[16];
    int n = volumes_get(v, (int)ARRAY_LEN(v));
    if (n < 0) return 1000;
    if (looked && l != lost) for (int i = 0; i < nvol; i++) {
        bool there = false;
        for (int k = 0; k < n; k++) there |= v[k].number == vol[i].number;
        if (there || !(vol[i].flags & VOLUME_MINE)) continue;
        char t[128];
        snprintf(t, sizeof t, "“%s” was pulled out", name_of(&vol[i]));
        toast_from("warning", t, "Eject it first the next time. Otherwise files on it can be damaged.");
    }
    memcpy(vol, v, sizeof vol);
    nvol = n; changed = c; lost = l; looked = true;
    desk_reload();
    const struct volumeinfo *first = NULL;
    for (int i = 0; i < n; i++) if (v[i].number > handled && (!first || v[i].number < first->number)) first = &v[i];
    if (!first) return 1000;
    handled = first->number;
    looked = false;                     /* there may be more of them */
    next = 0;
    if (first->flags & (VOLUME_HIDDEN | VOLUME_MINE)) return 0;
    if (first->flags & VOLUME_FAILED || (!(first->flags & VOLUME_READABLE) && (*first->kind || only_strange(v, n, first->disk)))) unreadable(first);
    else if (first->flags & VOLUME_READABLE) start(first, false, false);
    return 0;
}
