/* Shared memory, message ports and input event routing. */
#include <ipc.h>
#include <vfs.h>
#include <klog.h>
#include <irq.h>

/* ---- shared memory ---- */
static struct shm *shms;
static int next_shm = 1;

static struct shm *shm_find(int id) {
    for (struct shm *s = shms; s; s = s->next) if (s->id == id) return s;
    return NULL;
}
static void shm_free(struct shm *s) {
    for (struct shm **pp = &shms; *pp; pp = &(*pp)->next) if (*pp == s) { *pp = s->next; break; }
    for (size_t i = 0; i < s->count; i++) pmm_free(s->pages[i]);
    kfree(s);
}
void shm_put(struct shm *s) { if (--s->refs == 0) shm_free(s); }

int shm_create(size_t size) {
    size_t n = ALIGN_UP(size, PAGE_SIZE) >> 12;
    if (!n || n > 65536) return -EINVAL;
    struct shm *s = kzalloc(sizeof *s + n * sizeof(phys_t));
    if (!s) return -ENOMEM;
    for (; s->count < n; s->count++)
        if (!(s->pages[s->count] = pmm_alloc_zero())) {
            while (s->count) pmm_free(s->pages[--s->count]);
            kfree(s);
            return -ENOMEM;
        }
    s->refs = 1; /* the owner's handle */
    s->owner = current->proc->pid;
    s->id = next_shm++;
    s->next = shms;
    shms = s;
    return s->id;
}
i64 shm_map(int id, size_t need) { /* need: the size the caller is going to rely on */
    struct shm *s = shm_find(id);
    if (!s) return -ENOENT;
    if (need > s->count * PAGE_SIZE) return -EINVAL;
    bool ok = s->owner == current->proc->pid;
    for (int i = 0; i < SHM_GRANTS; i++) ok |= s->grants[i] == current->proc->pid;
    if (!ok) return -EACCES;
    u64 a = vm_map_pages(current->proc->vm, s->pages, s->count, VMA_R | VMA_W, s);
    if (!a) return -ENOMEM;
    s->refs++;
    return (i64)a;
}
int shm_grant(int id, int pid) {
    struct shm *s = shm_find(id);
    if (!s || s->owner != current->proc->pid) return -EACCES;
    for (int i = 0; i < SHM_GRANTS; i++) if (!s->grants[i]) { s->grants[i] = pid; return 0; }
    return -ENOSPC;
}
int shm_close(int id) {
    struct shm *s = shm_find(id);
    if (!s || s->owner != current->proc->pid) return -EACCES;
    s->owner = 0;
    shm_put(s);
    return 0;
}
void shm_proc_exit(int pid) {
    for (struct shm *s = shms, *n; s; s = n) {
        n = s->next;
        if (s->owner == pid) { s->owner = 0; shm_put(s); }
    }
}

/* ---- message ports ---- */
#define PORT_QUEUE 256
#define PORT_KEEP 64   /* places that programs cannot fill: a key, a click or the end of a program must not get lost when somebody is slow */
struct port {
    int id;
    u32 flags;
    char name[32];
    u32 head, tail;
    struct waitq q;
    struct port *next;
    struct msg ring[PORT_QUEUE];
};
static struct port *ports;
static int next_port = 1;

static int port_poll(struct file *f) { struct port *p = f->priv; return p->head != p->tail ? POLLIN : 0; }
static struct port *input_port;
static void port_release(struct file *f) {
    struct port *p = f->priv;
    u64 fl = irq_save();
    for (struct port **pp = &ports; *pp; pp = &(*pp)->next) if (*pp == p) { *pp = p->next; break; }
    if (input_port == p) input_port = NULL;
    irq_restore(fl);
    kfree(p);
}
static const struct file_ops port_ops = {.poll = port_poll, .release = port_release};

int port_find(const char *name) {
    for (struct port *p = ports; p; p = p->next) if (p->name[0] && !strcmp(p->name, name)) return p->id;
    return -ENOENT;
}
int port_create(const char *name, u32 flags, struct file **out) {
    if (name[0] && port_find(name) > 0) return -EEXIST;
    struct port *p = kzalloc(sizeof *p);
    struct file *f = p ? file_new(FT_PORT, O_RDWR, &port_ops, p) : NULL;
    if (!f) { kfree(p); return -ENOMEM; }
    p->flags = flags;
    strlcpy(p->name, name, sizeof p->name);
    p->id = next_port++;
    u64 fl = irq_save();
    p->next = ports;
    ports = p;
    irq_restore(fl);
    *out = f;
    return p->id;
}
static int port_push(struct port *p, const struct msg *m, u32 room) { /* irq-safe */
    u64 f = irq_save();
    int r = -EAGAIN;
    if (p->head - p->tail < room) {
        p->ring[p->head++ % PORT_QUEUE] = *m;
        r = 0;
        wq_wake_one(&p->q);
        poll_notify();
    }
    irq_restore(f);
    return r;
}
int port_send(int id, const struct msg *m) {
    for (struct port *p = ports; p; p = p->next) if (p->id == id) {
        struct msg c = *m;
        if (p->flags & PORT_SYSTEM && !is_system()) return -EPERM;
        if (p->flags & PORT_RIGHTS) c.type = (c.type & 0xFFFFFF) | current->proc->cred.deny << 24;
        return port_push(p, &c, PORT_QUEUE - PORT_KEEP);
    }
    return -ENOENT;
}
int port_recv(struct file *file, struct msg *m, u64 timeout) {
    if (file->type != FT_PORT) return -EINVAL;
    struct port *p = file->priv;
    u64 deadline = timeout == FOREVER ? FOREVER : now_ns() + timeout;
    u64 f = irq_save();
    int r = 0;
    while (p->head == p->tail && !(r = timeout ? wq_wait(&p->q, deadline) : -EAGAIN));
    if (!r) *m = p->ring[p->tail++ % PORT_QUEUE];
    irq_restore(f);
    return r;
}
void port_proc_exit(int pid) {
    struct msg m = {.type = MSG_PROC_EXIT};
    m.d[0] = pid;
    for (struct port *p = ports; p; p = p->next) if (p->flags & PORT_EXITS) port_push(p, &m, PORT_QUEUE);
}

/* ---- input ---- */
#include "keymaps.h"
static int mods, keymap, dead;
static u8 keydown[128];

int input_attach(struct file *f) {
    if (f->type != FT_PORT) return -EINVAL;
    input_port = f->priv;
    return 0;
}
bool input_attached(void) { return input_port != NULL; }
int input_set_keymap(int m) {
    int old = keymap;
    if (m >= 0 && m < KEYMAP_COUNT) keymap = m;
    return old;
}

static int translate(int code) {
    if (mods & (MOD_CTRL | MOD_ALT) && !(mods & MOD_ALTGR)) { /* shortcuts: plain character */
        return code < 0x60 ? keymaps[keymap][0][code] : 0;
    }
    switch (code) {
    case KEY_KPENTER: return '\n';
    case KEY_KPSLASH: return '/';
    }
    if (code >= 0x60) return 0;
    if (mods & MOD_ALTGR) return keymaps[keymap][2][code];
    int c = keymaps[keymap][0][code];
    bool letter = (c >= 'a' && c <= 'z') || (c >= 0xE0 && c < 0xFF);
    bool shift = (mods & MOD_SHIFT) != 0;
    if (letter && (mods & MOD_CAPS)) shift = !shift;
    return keymaps[keymap][shift][code];
}

/* Dead keys of the German layout: ^ ´ ` followed by a vowel. */
static int compose(int accent, int c) {
    static const u16 tab[][4] = {
        /* base, ^, ´, ` */
        {'a', 0xE2, 0xE1, 0xE0}, {'e', 0xEA, 0xE9, 0xE8}, {'i', 0xEE, 0xED, 0xEC}, {'o', 0xF4, 0xF3, 0xF2}, {'u', 0xFB, 0xFA, 0xF9},
        {'A', 0xC2, 0xC1, 0xC0}, {'E', 0xCA, 0xC9, 0xC8}, {'I', 0xCE, 0xCD, 0xCC}, {'O', 0xD4, 0xD3, 0xD2}, {'U', 0xDB, 0xDA, 0xD9},
    };
    int col = accent == '^' ? 1 : accent == 0xB4 ? 2 : 3;
    for (u32 i = 0; i < ARRAY_LEN(tab); i++) if (tab[i][0] == c) return tab[i][col];
    return c == ' ' ? (accent == 0xB4 ? '\'' : accent) : c;
}

void input_key(int code, bool down) {
    if (code <= 0 || code >= 128) return;
    int m = 0;
    switch (code) {
    case KEY_LSHIFT: case KEY_RSHIFT: m = MOD_SHIFT; break;
    case KEY_LCTRL: case KEY_RCTRL: m = MOD_CTRL; break;
    case KEY_LALT: m = MOD_ALT; break;
    case KEY_RALT: m = MOD_ALTGR; break;
    case KEY_LSUPER: case KEY_RSUPER: m = MOD_SUPER; break;
    case KEY_CAPS: if (down && !keydown[code]) mods ^= MOD_CAPS; break;
    }
    if (m) { if (down) mods |= m; else mods &= ~m; }
    keydown[code] = down;
    int ch = translate(code);
    if (ch & DEAD) {
        ch &= ~DEAD;
        if (down) { dead = ch; }
        ch = 0;
    } else if (dead && down && ch) {
        ch = compose(dead, ch);
        dead = 0;
    }
    if (!input_port) return;
    struct msg e = {.type = MSG_INPUT_KEY};
    e.d[0] = code; e.d[1] = down; e.d[2] = mods; e.d[3] = ch;
    port_push(input_port, &e, PORT_QUEUE);
}

static int repeating;
static u64 repeat_at;
void input_key_held(int code, bool down) {
    bool lone = code == KEY_LSHIFT || code == KEY_RSHIFT || code == KEY_LCTRL || code == KEY_RCTRL || code == KEY_LALT || code == KEY_RALT ||
                code == KEY_LSUPER || code == KEY_RSUPER || code == KEY_CAPS || code == KEY_NUM || code == KEY_SCROLL || code == KEY_MUTE;
    u64 f = irq_save();
    input_key(code, down);
    if (down) { repeating = lone ? 0 : code; repeat_at = now_ns() + 500000000; }
    else if (code == repeating) repeating = 0;
    irq_restore(f);
}
void input_tick(void) {
    if (!repeating || now_ns() < repeat_at) return;
    repeat_at = now_ns() + 32000000;
    input_key(repeating, true);
}
bool input_caps(void) { return mods & MOD_CAPS; }
static int keyboards, mice;
void input_present(int k, int m) { keyboards += k; mice += m; }
u32 input_kinds(void) { return (keyboards > 0 ? INPUT_KEYBOARD : 0) | (mice > 0 ? INPUT_MOUSE : 0); }

void input_mouse(const struct mouse_event *ev) {
    static int held;    /* the buttons of the newest event in the queue */
    static bool motion; /* it changed none of them */
    if (!input_port) return;
    /* Merge with a queued motion event so slow consumers never lag behind the pointer. A press or release keeps the place where it happened. */
    u64 f = irq_save();
    struct port *p = input_port;
    bool same = ev->buttons == held;
    if (same && motion && !ev->wheel && p->head != p->tail) {
        struct msg *l = &p->ring[(p->head - 1) % PORT_QUEUE];
        struct mouse_event *o = (void *)l->d;
        if (l->type == MSG_INPUT_MOUSE && !o->wheel && o->abs == ev->abs) {
            o->dx += ev->dx; o->dy += ev->dy; o->ax = ev->ax; o->ay = ev->ay;
            irq_restore(f);
            return;
        }
    }
    struct msg e = {.type = MSG_INPUT_MOUSE};
    memcpy(e.d, ev, sizeof *ev);
    ((struct mouse_event *)e.d)->ms = (u32)(now_ns() / 1000000); /* whoever reads it may be late */
    if (!port_push(p, &e, PORT_QUEUE)) { motion = same; held = ev->buttons; }
    irq_restore(f);
}
