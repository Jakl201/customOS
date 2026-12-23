/* System call ABI shared by the kernel and user space.
 * Calling convention: rax = number, rdi rsi rdx r10 r8 r9 = arguments,
 * result in rax (negative errno on failure). */
#pragma once
#include <nova/types.h>
#include <nova/errno.h>

enum syscall_nr {
    SYS_exit, SYS_thread_create, SYS_thread_exit, SYS_futex_wait, SYS_futex_wake,
    SYS_spawn, SYS_waitpid, SYS_kill, SYS_getpid, SYS_yield, SYS_sleep, SYS_clock,
    SYS_mmap, SYS_munmap,
    SYS_open, SYS_close, SYS_read, SYS_write, SYS_seek, SYS_stat, SYS_fstat, SYS_readdir,
    SYS_mkdir, SYS_unlink, SYS_rmdir, SYS_rename, SYS_truncate, SYS_chdir, SYS_getcwd,
    SYS_dup2, SYS_pipe, SYS_sync, SYS_statfs, SYS_poll,
    SYS_openpty, SYS_ttyctl,
    SYS_port_create, SYS_port_find, SYS_send, SYS_recv,
    SYS_shm_create, SYS_shm_map, SYS_shm_grant, SYS_shm_close,
    SYS_display_acquire, SYS_display_mode, SYS_input_attach, SYS_keymap,
    SYS_sysinfo, SYS_proclist, SYS_power, SYS_klog, SYS_pcilist,
    SYS_socket, SYS_bind, SYS_connect, SYS_listen, SYS_accept, SYS_sendto, SYS_recvfrom,
    SYS_shutdown, SYS_netinfo, SYS_random, SYS_hwinfo, SYS_audio, SYS_settime, SYS_disk,
    SYS_COUNT
};

/* ---- files ---- */
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR   2
#define O_ACCMODE 3
#define O_CREAT  0x40
#define O_EXCL   0x80
#define O_TRUNC  0x200
#define O_APPEND 0x400
#define O_NONBLOCK 0x800
#define O_DIRECTORY 0x10000

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define PATH_MAX 512
#define NAME_MAX 247
#define MAX_FDS 64

enum { FT_NONE, FT_FILE, FT_DIR, FT_CHAR, FT_PIPE, FT_SOCK, FT_PORT, FT_DISK };

struct stat {
    u64 ino, size, blocks;
    i64 mtime, ctime;
    u32 type, nlink, dev, pad;
};
struct dirent {
    u64 ino, size;
    i64 mtime;
    u32 type;
    char name[NAME_MAX + 1];
};
struct statfs { u64 block_size, blocks, free_blocks, inodes, free_inodes; char type[16]; };

#define POLLIN  1
#define POLLOUT 4
#define POLLERR 8
#define POLLHUP 16
struct pollfd { i32 fd; i16 events, revents; };

/* ---- processes ---- */
#define SPAWN_FOREGROUND 1      /* becomes the foreground process of its terminal (fd 0) */
#define SPAWN_DETACH     2      /* not a child: nobody waits for it */
struct spawn_opts { i32 fds[3]; u32 flags; };   /* fds: parent descriptors for 0,1,2; -1 = closed */
#define WAIT_NOHANG 1

enum { CLOCK_MONOTONIC, CLOCK_REALTIME };

enum { PROC_RUNNING, PROC_READY, PROC_SLEEPING, PROC_ZOMBIE };
struct procinfo {
    i32 pid, ppid;
    u32 state, threads;
    u64 cpu_ns, mem_bytes, start_ns;
    char name[32];
};
struct sysinfo {
    u64 mem_total, mem_free, kheap_bytes, uptime_ns, idle_ns, ctx_switches, interrupts, syscalls;
    u32 procs, threads;
    u64 disk_reads, disk_writes, net_rx, net_tx;   /* sectors / bytes */
    char cpu[49], version[31];
};

/* ---- terminals ---- */
enum { TTY_GETMODE, TTY_SETMODE, TTY_GETSIZE, TTY_SETSIZE, TTY_SETFG, TTY_ISATTY };
#define TTY_RAW    0            /* bytes are passed through unchanged */
#define TTY_COOKED 1            /* line editing, echo, ^C / ^D handling */

/* ---- message ports ---- */
struct msg {
    u32 type;
    i32 pid;                    /* sender, filled in by the kernel */
    union { u64 q[7]; i64 i[7]; i32 d[14]; char s[56]; };
};
#define MSG_PROC_EXIT 1         /* d[0] = pid; delivered to ports created with PORT_EXITS */
#define MSG_INPUT_KEY 2         /* struct key_event in d[] */
#define MSG_INPUT_MOUSE 3       /* struct mouse_event in d[] */
#define MSG_USER 100
#define PORT_EXITS 1

struct key_event { i32 code, down, mods, ch; };          /* code: KEY_*, ch: unicode or 0 */
struct mouse_event { i32 dx, dy, wheel, buttons, abs, ax, ay; u32 ms; }; /* wheel: positive = up, away from the user; abs: ax/ay in 0..32767; ms: when it happened, filled in by the kernel */
#define MOD_SHIFT 1
#define MOD_CTRL  2
#define MOD_ALT   4
#define MOD_ALTGR 8
#define MOD_SUPER 16
#define MOD_CAPS  32

enum keycode {
    KEY_NONE, KEY_ESC, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_0,
    KEY_MINUS, KEY_EQUAL, KEY_BACKSPACE, KEY_TAB,
    KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P, KEY_LBRACKET, KEY_RBRACKET, KEY_ENTER, KEY_LCTRL,
    KEY_A, KEY_S, KEY_D, KEY_F, KEY_G, KEY_H, KEY_J, KEY_K, KEY_L, KEY_SEMICOLON, KEY_QUOTE, KEY_GRAVE, KEY_LSHIFT, KEY_BACKSLASH,
    KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M, KEY_COMMA, KEY_DOT, KEY_SLASH, KEY_RSHIFT, KEY_KPMUL, KEY_LALT, KEY_SPACE,
    KEY_CAPS, KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_NUM, KEY_SCROLL,
    KEY_KP7, KEY_KP8, KEY_KP9, KEY_KPMINUS, KEY_KP4, KEY_KP5, KEY_KP6, KEY_KPPLUS, KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP0, KEY_KPDOT,
    KEY_102ND = 0x56, KEY_F11, KEY_F12,
    KEY_KPENTER = 0x60, KEY_RCTRL, KEY_KPSLASH, KEY_RALT, KEY_HOME, KEY_UP, KEY_PGUP, KEY_LEFT, KEY_RIGHT, KEY_END,
    KEY_DOWN, KEY_PGDN, KEY_INSERT, KEY_DELETE, KEY_LSUPER, KEY_RSUPER, KEY_MENU, KEY_MUTE, KEY_VOLDOWN, KEY_VOLUP,
    KEY_POWER,                  /* the button of the computer */
};
enum { KEYMAP_US, KEYMAP_DE, KEYMAP_COUNT };

/* ---- display ---- */
struct display_info { u32 width, height, pitch, can_modeset; u32 *fb; u32 swapped, pad; }; /* 0x00RRGGBB, swapped: 0x00BBGGRR */

/* ---- power ---- */
enum { POWER_OFF, POWER_REBOOT };

/* What the firmware tells about the machine (SMBIOS, ACPI); empty strings when it says nothing; the size of the screen and whether it
 * can be changed; live: the system runs from memory and keeps nothing, 2: and the medium it came from is damaged;
 * input: what there is to work with, INPUT_* */
struct hwinfo { char maker[40], product[48], firmware[64]; u32 battery, cpus, cpu_mhz, width, height, can_modeset, live, input; };
#define INPUT_KEYBOARD 1
#define INPUT_MOUSE 2

/* ---- sound: 48 kHz, 16 bit, stereo samples are written to /dev/audio ---- */
enum { AUDIO_INFO, AUDIO_VOLUME, AUDIO_MUTE };           /* argument: struct audioinfo *, 0..100, 0 or 1 */
struct audioinfo { u32 present, volume, muted, playing; char device[48]; };

/* ---- whole disks ----
 * DISK_FIND: struct diskinfo *, how many -> their number. A live system starts its drivers for disks only now, which can take a while.
 * DISK_OPEN: name -> a file to read from, in whole sectors
 * DISK_CLAIM: struct diskclaim * -> a file to write to; for as long as it is open nobody else can use the disk
 * DISK_FLUSH: such a file; everything that was written is on the disk now
 * DISK_STARTUP: struct diskstart *; the computer starts from a partition. -ENOSYS when the firmware does not let us tell it */
enum { DISK_FIND, DISK_OPEN, DISK_CLAIM, DISK_FLUSH, DISK_STARTUP };
enum { DISK_SATA = 1, DISK_NVME };
#define DISK_IN_USE 1
#define DISK_SOURCE 2                                    /* this system was started from it */
struct diskinfo { char name[16], model[48], serial[24]; u64 sectors; u32 block, bus, flags, pad; }; /* sectors: always 512 bytes; block: size of the real ones */
#define DISK_KEY 0x65736172652D6F6Bull                   /* nobody gets here by accident */
struct diskclaim { u64 key, sectors; char name[16], model[48], serial[24]; };    /* as they were in struct diskinfo */
struct diskstart { u64 key; u8 guid[16]; u32 first, pad; };                      /* the partition with the boot loader; before everything else, or last */

struct pciinfo { u8 bus, dev, fn, cls, sub, prog; u16 vendor, device; char driver[16]; };

/* ---- networking ---- */
enum { SOCK_STREAM = 1, SOCK_DGRAM = 2, SOCK_ICMP = 3 };
struct sockaddr { u32 ip; u16 port, pad; };              /* host byte order */
#define IP4(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))
struct netinfo {
    char name[16], driver[16];
    u8 mac[6]; u8 up, configured;                       /* there is a link / and an address */
    u32 ip, mask, gateway, dns;
    u64 rx_packets, tx_packets, rx_bytes, tx_bytes, rx_dropped;
    u32 speed; u8 full_duplex;                          /* Mbit/s, 0 without a link */
};
