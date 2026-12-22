/* i8042 controller with a PS/2 keyboard (scan code set 1 via translation) and wheel mouse. */
#include <dev.h>
#include <ipc.h>
#include <klog.h>

static bool wait_in(void)  { for (int i = 0; i < 20000; i++) { if (!(inb(0x64) & 2)) return true; udelay(5); } return false; }
static bool wait_out(void) { for (int i = 0; i < 20000; i++) { if (inb(0x64) & 1) return true; udelay(5); } return false; }
static void cmd(u8 c) { wait_in(); outb(0x64, c); }
static void data(u8 c) { wait_in(); outb(0x60, c); }
static int rd(void) { return wait_out() ? inb(0x60) : -1; }
static int mouse_cmd(u8 c) { cmd(0xD4); data(c); return rd(); }

static void key_byte(u8 b) {
    static bool ext;
    static int skip;
    if (skip) { skip--; return; }
    if (b == 0xE0) { ext = true; return; }
    if (b == 0xE1) { skip = 2; return; } /* pause key: E1 1D 45 E1 9D C5 */
    bool down = !(b & 0x80);
    int c = b & 0x7F;
    if (ext) {
        ext = false;
        switch (c) {
        case 0x1C: c = KEY_KPENTER; break; case 0x1D: c = KEY_RCTRL; break;
        case 0x35: c = KEY_KPSLASH; break; case 0x38: c = KEY_RALT; break;
        case 0x47: c = KEY_HOME; break;    case 0x48: c = KEY_UP; break;
        case 0x49: c = KEY_PGUP; break;    case 0x4B: c = KEY_LEFT; break;
        case 0x4D: c = KEY_RIGHT; break;   case 0x4F: c = KEY_END; break;
        case 0x50: c = KEY_DOWN; break;    case 0x51: c = KEY_PGDN; break;
        case 0x52: c = KEY_INSERT; break;  case 0x53: c = KEY_DELETE; break;
        case 0x5B: c = KEY_LSUPER; break;  case 0x5C: c = KEY_RSUPER; break;
        case 0x5D: c = KEY_MENU; break;    case 0x20: c = KEY_MUTE; break;
        case 0x2E: c = KEY_VOLDOWN; break; case 0x30: c = KEY_VOLUP; break;
        default: return; /* fake shifts */
        }
    } else if (c > KEY_F12) return;
    input_key(c, down);
}

static int mouse_size = 3;
static void mouse_byte(u8 b) {
    static u8 pkt[4];
    static int n;
    static u64 last;
    u64 t = now_ns();
    if (n && t - last > 100000000) n = 0; /* lost sync */
    last = t;
    if (!n && !(b & 8)) return;
    pkt[n++] = b;
    if (n < mouse_size) return;
    n = 0;
    if (pkt[0] & 0xC0) return; /* overflow */
    struct mouse_event e = {0};
    e.dx = pkt[1] - ((pkt[0] << 4) & 0x100);
    e.dy = -(pkt[2] - ((pkt[0] << 3) & 0x100));
    e.wheel = mouse_size == 4 ? -(i8)pkt[3] : 0; /* the mouse counts downwards */
    e.buttons = pkt[0] & 7;
    input_mouse(&e);
}

static void ps2_irq(void *arg) {
    (void)arg;
    u8 st;
    for (int i = 0; i < 32 && ((st = inb(0x64)) & 1) && st != 0xFF; i++) {
        u8 b = inb(0x60);
        if (st & 0x20) mouse_byte(b); else key_byte(b);
    }
}

void ps2_init(void) {
    int cfg = -1;
    if (inb(0x64) != 0xFF) { /* newer computers have none, then all bits are set */
        cmd(0xAD);
        cmd(0xA7);
        for (int i = 0; i < 64 && inb(0x64) & 1; i++) { inb(0x60); udelay(20); }
        cmd(0x20);
        cfg = rd();
    }
    if (cfg < 0) { klog("ps2: no controller\n"); return; }
    cmd(0x60);
    data((u8)((cfg & ~0x33) | 0x40)); /* irqs off, clocks on, translation on */
    cmd(0xAE);
    cmd(0xA8);
    data(0xF4);                       /* keyboard: enable scanning */
    int k = rd();
    int m = mouse_cmd(0xF6);
    if (m == 0xFA) {
        static const u8 rates[3] = {200, 100, 80}; /* magic sequence that unlocks the wheel */
        for (int i = 0; i < 3; i++) { mouse_cmd(0xF3); mouse_cmd(rates[i]); }
        mouse_cmd(0xF2);
        if (rd() == 3) mouse_size = 4;
        mouse_cmd(0xF3);
        mouse_cmd(100);
        m = mouse_cmd(0xF4);
    }
    irq_isa(1, ps2_irq, NULL, "keyboard");
    irq_isa(12, ps2_irq, NULL, "mouse");
    cmd(0x60);
    data((u8)((cfg & ~0x30) | 0x43));
    input_present(k == 0xFA, m == 0xFA);
    klog("ps2: keyboard %s, mouse %s%s\n", k == 0xFA ? "ok" : "?", m == 0xFA ? "ok" : "missing", mouse_size == 4 ? " with wheel" : "");
}
