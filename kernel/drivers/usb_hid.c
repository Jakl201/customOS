/* Keyboards and mice on USB. A device describes its reports itself: where in them the keys, buttons and axes are, how many
 * bits they have and what they mean. The description is read once, the reports arrive in the interrupt handler. */
#include <usb.h>
#include <ipc.h>
#include <klog.h>

enum { F_X, F_Y, F_WHEEL, F_BUTTONS, F_KEYS, F_LIST }; /* F_KEYS: one bit for each key; F_LIST: the numbers of the keys that are down */
struct field { u8 kind, report, bits; bool rel; u16 at, count; u32 usage; i32 min, max; u8 first, n; }; /* first, n: a list's part of range[] */
struct range { u32 lo, hi; };           /* usages: the page in the upper half, the number in the lower one */
struct report { u8 id; u16 in, out; u64 down[2]; };
struct usb_hid {
    struct usb_hid *next;
    struct usb_dev *dev;
    u8 number, nfields, nreports, nranges, leds, led_report;
    bool ids;                           /* the first byte of a report is its number */
    u16 led[2];                         /* where num lock and caps lock are in the report to the keyboard, counted from 1 */
    i32 buttons, ax, ay;
    struct field field[48];
    struct report report[16];
    struct range range[48];
};
static struct usb_hid *hids;

/* Appendix B of the HID specification: every keyboard and mouse that can be used before an operating system runs knows these. */
static const u8 boot_keyboard[] = {
    0x05, 1, 0x09, 6, 0xA1, 1, 0x05, 7, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0, 0x25, 1, 0x75, 1, 0x95, 8, 0x81, 2, 0x95, 1, 0x75, 8, 0x81, 1, 0x95, 5, 0x75, 1, 0x05, 8,
    0x19, 1, 0x29, 5, 0x91, 2, 0x95, 1, 0x75, 3, 0x91, 1, 0x95, 6, 0x75, 8, 0x15, 0, 0x25, 0x65, 0x05, 7, 0x19, 0, 0x29, 0x65, 0x81, 0, 0xC0};
static const u8 boot_mouse[] = {
    0x05, 1, 0x09, 2, 0xA1, 1, 0x09, 1, 0xA1, 0, 0x05, 9, 0x19, 1, 0x29, 3, 0x15, 0, 0x25, 1, 0x95, 3, 0x75, 1, 0x81, 2, 0x95, 1, 0x75, 5, 0x81, 1,
    0x05, 1, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x75, 8, 0x95, 2, 0x81, 6, 0xC0, 0xC0};

static int key_of(u32 usage) {
    static const u8 keys[] = { /* from usage 4 */
        KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z,
        KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_0, KEY_ENTER, KEY_ESC, KEY_BACKSPACE, KEY_TAB, KEY_SPACE, KEY_MINUS, KEY_EQUAL, KEY_LBRACKET, KEY_RBRACKET,
        KEY_BACKSLASH, KEY_BACKSLASH, KEY_SEMICOLON, KEY_QUOTE, KEY_GRAVE, KEY_COMMA, KEY_DOT, KEY_SLASH, KEY_CAPS, KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9,
        KEY_F10, KEY_F11, KEY_F12, 0 /* print screen */, KEY_SCROLL, 0 /* pause */, KEY_INSERT, KEY_HOME, KEY_PGUP, KEY_DELETE, KEY_END, KEY_PGDN, KEY_RIGHT, KEY_LEFT, KEY_DOWN, KEY_UP,
        KEY_NUM, KEY_KPSLASH, KEY_KPMUL, KEY_KPMINUS, KEY_KPPLUS, KEY_KPENTER, KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4, KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9, KEY_KP0, KEY_KPDOT,
        KEY_102ND, KEY_MENU};
    static const u8 mods[] = {KEY_LCTRL, KEY_LSHIFT, KEY_LALT, KEY_LSUPER, KEY_RCTRL, KEY_RSHIFT, KEY_RALT, KEY_RSUPER};
    u32 n = usage & 0xFFFF;
    if (usage >> 16 == 0x0C) return n == 0xE2 ? KEY_MUTE : n == 0xE9 ? KEY_VOLUP : n == 0xEA ? KEY_VOLDOWN : 0;
    if (usage >> 16 != 7) return 0;
    if (n >= 4 && n < 4 + sizeof keys) return keys[n - 4];
    if (n >= 0xE0 && n < 0xE8) return mods[n - 0xE0];
    return n == 0x7F ? KEY_MUTE : n == 0x80 ? KEY_VOLUP : n == 0x81 ? KEY_VOLDOWN : 0;
}
static bool is_modifier(int c) { return c == KEY_LCTRL || c == KEY_RCTRL || c == KEY_LSHIFT || c == KEY_RSHIFT || c == KEY_LALT || c == KEY_RALT || c == KEY_LSUPER || c == KEY_RSUPER; }

/* ---- the description ---- */
struct global { u32 page, id, bits, count, umax; i32 min, smax; };

static struct report *report_of(struct usb_hid *h, u32 id) {
    for (int i = 0; i < h->nreports; i++) if (h->report[i].id == id) return &h->report[i];
    if (h->nreports == ARRAY_LEN(h->report)) return NULL;
    struct report *r = &h->report[h->nreports++];
    r->id = (u8)id;
    r->in = r->out = id ? 8 : 0;
    return r;
}
static u32 nth(const struct range *r, u32 n, u32 i, bool last) { /* last: the last usage stands for all that follow */
    for (u32 k = 0; k < n; k++) { u32 c = r[k].hi - r[k].lo + 1; if (i < c) return r[k].lo + i; i -= c; }
    return last && n ? r[n - 1].hi : 0;
}
static void add_value(struct usb_hid *h, struct report *r, const struct global *g, u32 usage, u32 at, bool rel) {
    u32 n = usage & 0xFFFF;
    int kind = usage == 0x10030 ? F_X : usage == 0x10031 ? F_Y : usage == 0x10038 ? F_WHEEL : usage >> 16 == 9 && n >= 1 && n <= 3 ? F_BUTTONS : usage >> 16 == 7 || key_of(usage) ? F_KEYS : -1;
    struct field *l = h->nfields ? &h->field[h->nfields - 1] : NULL;
    if (kind < 0) return;
    if (l && l->kind == kind && kind >= F_BUTTONS && l->report == r->id && l->bits == g->bits && l->at + l->count * l->bits == (int)at && l->usage + l->count == usage) { l->count++; return; }
    if (h->nfields == ARRAY_LEN(h->field)) return;
    h->field[h->nfields++] = (struct field){.kind = (u8)kind, .report = r->id, .bits = (u8)g->bits, .rel = rel, .at = (u16)at, .count = 1, .usage = usage, .min = g->min, .max = g->min < 0 ? g->smax : (i32)g->umax};
}
static void add_list(struct usb_hid *h, struct report *r, const struct global *g, const struct range *use, u32 n) {
    u32 page = n ? use[0].lo >> 16 : 0;
    if ((page != 7 && page != 0x0C) || h->nfields == ARRAY_LEN(h->field) || h->nranges + n > ARRAY_LEN(h->range)) return;
    h->field[h->nfields++] = (struct field){.kind = F_LIST, .report = r->id, .bits = (u8)g->bits, .at = r->in, .count = (u16)g->count, .min = g->min, .first = h->nranges, .n = (u8)n};
    for (u32 i = 0; i < n; i++) h->range[h->nranges++] = use[i];
}
static bool parse(struct usb_hid *h, const u8 *d, u32 len) {
    struct global g = {0}, saved[4];
    struct range use[32] = {0};
    bool mine[16] = {false};            /* by depth: inside the part for a keyboard, a mouse or media keys */
    u32 n = 0, nsaved = 0, depth = 0, lo = 0, hi = 0, have = 0;
    for (u32 i = 0; i < len;) {
        u8 tag = d[i++];
        u32 size = (tag & 3) == 3 ? 4 : tag & 3, v = 0;
        if (tag == 0xFE) { i += i < len ? d[i] + 2u : 0; continue; }
        if (i + size > len) break;
        for (u32 k = 0; k < size; k++) v |= (u32)d[i + k] << 8 * k;
        i += size;
        i32 s = size == 1 ? (i8)v : size == 2 ? (i16)v : (i32)v;
        switch (tag & 0xFC) {
        case 0x04: g.page = v & 0xFFFF; break;
        case 0x14: g.min = s; break;
        case 0x24: g.smax = s; g.umax = v; break;
        case 0x74: g.bits = v; break;
        case 0x84: g.id = v & 0xFF; h->ids = true; break;
        case 0x94: g.count = v; break;
        case 0xA4: if (nsaved < 4) saved[nsaved++] = g; break;
        case 0xB4: if (nsaved) g = saved[--nsaved]; break;
        case 0x08: if (n < 32) use[n++] = (struct range){v, v}; break;
        case 0x18: lo = v; have |= 1; break;
        case 0x28: hi = v; have |= 2; break;
        }
        if (have == 3) { if (n < 32) use[n++] = (struct range){lo, MAX(lo, hi)}; have = 0; }
        if (tag & 0x0C) continue;       /* only main items follow */
        for (u32 k = 0; k < n; k++) if (!(use[k].lo >> 16)) { use[k].lo |= g.page << 16; use[k].hi |= g.page << 16; }
        u32 kind = tag & 0xFC;
        if (kind == 0xA0) {
            u32 u = n ? use[0].lo : 0;
            bool m = v == 1 ? u == 0x10001 || u == 0x10002 || u == 0x10006 || u == 0x10007 || u == 0xC0001 : mine[depth];
            if (depth < 15) depth++;
            mine[depth] = m;
        } else if (kind == 0xC0) { if (depth) depth--; }
        else if (kind == 0x80 || kind == 0x90) {
            struct report *r = report_of(h, g.id);
            if (!r || g.count > 4096 || g.bits > 4096 || g.count * g.bits > 32768) return false;
            u16 *at = kind == 0x80 ? &r->in : &r->out;
            if (*at + g.count * g.bits > 32768) return false;
            if (!(v & 1) && mine[depth] && g.bits && g.bits <= 32) {
                if (kind == 0x80 && !(v & 2)) add_list(h, r, &g, use, n);
                else for (u32 k = 0; k < g.count; k++) {
                    u32 u = nth(use, n, k, true), pos = *at + k * g.bits;
                    if (kind == 0x80) add_value(h, r, &g, u, pos, v >> 2 & 1);
                    else if (v & 2 && (u == 0x80001 || u == 0x80002)) { h->led[u & 2 ? 1 : 0] = (u16)(pos + 1); h->led_report = r->id; }
                }
            }
            *at = (u16)(*at + g.count * g.bits);
        }
        n = have = 0;
    }
    return h->nfields != 0;
}

/* ---- reports, in the interrupt handler ---- */
static i32 value(const u8 *d, u32 at, u32 bits, bool sign) {
    u64 v = 0;
    for (u32 i = at >> 3; i <= (at + bits - 1) >> 3; i++) v |= (u64)d[i] << 8 * (i - (at >> 3));
    v = v >> (at & 7) & ((1ull << bits) - 1);
    if (sign && v >> (bits - 1) & 1) v |= ~0ull << bits;
    return (i32)v;
}
static void set_keys(struct report *r, const u64 now[2]) { /* releases first, and modifiers before the keys they belong to */
    for (int pass = 0; pass < 3; pass++)
        for (int c = 1; c < 128; c++) {
            bool was = r->down[c >> 6] >> (c & 63) & 1, is = now[c >> 6] >> (c & 63) & 1;
            if (was != is && pass == (is_modifier(c) ? 1 : is ? 2 : 0)) input_key_held(c, is);
        }
    r->down[0] = now[0];
    r->down[1] = now[1];
}
static i32 all_buttons(void) { i32 b = 0; for (struct usb_hid *h = hids; h; h = h->next) b |= h->buttons; return b; }

static void hid_report(struct usb_ep *e, const u8 *d, u32 len) {
    struct usb_hid *h = e->arg;
    struct report *r = NULL;
    struct mouse_event m = {0};
    u64 now[2] = {0};
    i32 buttons = 0;
    bool keys = false, moved = false, pressed = false;
    if (!len) return;
    for (int i = 0; i < h->nreports; i++) if (h->report[i].id == (h->ids ? d[0] : 0)) r = &h->report[i];
    if (!r) return;
    for (int i = 0; i < h->nfields; i++) {
        const struct field *f = &h->field[i];
        if (f->report != r->id) continue;
        keys |= f->kind >= F_KEYS;
        pressed |= f->kind == F_BUTTONS;
        for (u32 k = 0, at = f->at; k < f->count && at + f->bits <= len * 8; k++, at += f->bits) {
            i32 v = value(d, at, f->bits, f->min < 0);
            if (f->kind == F_BUTTONS) buttons |= (v & 1) << ((f->usage & 0xFFFF) + k - 1);
            else if (f->kind >= F_KEYS) {
                u32 u = f->kind == F_KEYS ? v ? f->usage + k : 0 : v >= f->min ? nth(&h->range[f->first], f->n, (u32)(v - f->min), false) : 0;
                if (f->kind == F_LIST && u >= 0x70001 && u <= 0x70003) return; /* more keys at once than it can tell apart */
                int c = key_of(u);
                now[c >> 6] |= 1ull << (c & 63);
            } else if (f->kind == F_WHEEL) { m.wheel += v; moved |= v != 0; }
            else if (f->rel) { if (f->kind == F_X) m.dx += v; else m.dy += v; moved |= v != 0; }
            else if (f->max > f->min) {
                i32 a = (i32)((i64)(CLAMP(v, f->min, f->max) - f->min) * 32767 / ((i64)f->max - f->min)), *to = f->kind == F_X ? &h->ax : &h->ay;
                moved |= a != *to;
                *to = a;
                m.abs = 1;
            }
        }
    }
    if (keys) set_keys(r, now);
    if (moved || (pressed && buttons != h->buttons)) {
        if (pressed) h->buttons = buttons;
        if (m.abs) { m.ax = h->ax; m.ay = h->ay; }
        m.buttons = all_buttons();
        input_mouse(&m);
    }
    if (h->led[1] && h->leds != (input_caps() ? 3 : 1)) xhci_kick(e->dev->hc); /* the light has to follow */
}

/* ---- called by the thread of the controller ---- */
static u32 kinds(struct usb_hid *h) {
    u32 k = 0;
    for (int i = 0; i < h->nfields; i++) k |= h->field[i].kind <= F_Y ? HID_MOUSE : (h->field[i].kind == F_KEYS ? h->field[i].usage : h->field[i].kind == F_LIST ? h->range[h->field[i].first].lo : 0) >> 16 == 7 ? HID_KEYBOARD : 0;
    return k;
}
u32 hid_attach(struct usb_dev *d, struct usb_iface *i) {
    struct usb_hid *h = i->ep ? kzalloc(sizeof *h) : NULL;
    u32 len = MIN(i->report_len, PAGE_SIZE), most = 0;
    u8 *text = h && len ? kmalloc(len) : NULL;
    if (!h) return 0;
    bool boot = i->sub == 1 && (i->proto == 1 || i->proto == 2);
    usb_control(d, 0x21, 0x0A, 0, i->number, NULL, 0);                  /* SET_IDLE: only tell when something changes */
    int n = text ? usb_control(d, 0x81, 6, 0x2200, i->number, text, (u16)len) : 0;
    bool ok = n > 0 && parse(h, text, (u32)n) && (!boot || kinds(h) & (i->proto == 1 ? HID_KEYBOARD : HID_MOUSE));
    kfree(text);
    if (!ok && boot) {
        *h = (struct usb_hid){0};
        parse(h, i->proto == 1 ? boot_keyboard : boot_mouse, i->proto == 1 ? sizeof boot_keyboard : sizeof boot_mouse);
    }
    if (boot) usb_control(d, 0x21, 0x0B, ok, i->number, NULL, 0);       /* SET_PROTOCOL: 0 the simple reports, 1 its own */
    if (!h->nfields) { kfree(h); return 0; }
    h->dev = d;
    h->number = i->number;
    for (int k = 0; k < h->nreports; k++) most = MAX(most, (h->report[k].in + 7u) / 8);
    i->ep->len = MIN((most + i->ep->len - 1) / i->ep->len * i->ep->len, (u32)PAGE_SIZE); /* whole packets, or a longer one would be an error */
    i->ep->arg = h;
    i->ep->got = hid_report;
    u64 f = irq_save();
    h->next = hids;
    hids = h;
    irq_restore(f);
    u32 k = kinds(h);
    input_present(k & HID_KEYBOARD ? 1 : 0, k & HID_MOUSE ? 1 : 0);
    xhci_listen(i->ep);
    return k;
}
void hid_detach(struct usb_dev *d) { /* what is held down on it is let go */
    u64 f = irq_save();
    for (struct usb_hid **p = &hids, *h; (h = *p);) {
        if (h->dev != d) { p = &h->next; continue; }
        *p = h->next;
        for (int i = 0; i < d->neps; i++) if (d->ep[i].arg == h) d->ep[i].got = NULL;
        for (int i = 0; i < h->nreports; i++) set_keys(&h->report[i], (u64[2]){0, 0});
        if (h->buttons) input_mouse(&(struct mouse_event){.buttons = all_buttons()});
        u32 k = kinds(h);
        input_present(k & HID_KEYBOARD ? -1 : 0, k & HID_MOUSE ? -1 : 0);
        kfree(h);
    }
    irq_restore(f);
}
void hid_work(struct usb_dev *d) { /* the lights; num lock is always on, because the number pad always types digits */
    for (struct usb_hid *h = hids; h; h = h->next) {
        u8 want = input_caps() ? 3 : 1, b[64] = {0};
        struct report *r = h->dev == d && h->led[1] && h->leds != want ? report_of(h, h->led_report) : NULL;
        u32 n = r ? (r->out + 7u) / 8 : 0;
        if (!n || n > sizeof b) continue;
        if (h->ids) b[0] = h->led_report;
        for (int i = 0; i < 2; i++) if (h->led[i] && want >> i & 1) b[(h->led[i] - 1) >> 3] |= (u8)(1 << ((h->led[i] - 1) & 7));
        h->leds = want;
        usb_control(d, 0x21, 9, 0x200 | h->led_report, h->number, b, (u16)n); /* SET_REPORT; some keyboards only begin to work after it */
    }
}
