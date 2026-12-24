/* System call ABI shared by the kernel and user space.
 * Calling convention: rax = number, rdi rsi rdx r10 r8 r9 = arguments,
 * result in rax (negative errno on failure). */
#pragma once
#include <xevyron/types.h>
#include <xevyron/errno.h>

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
    SYS_cred, SYS_chmod, SYS_chown, SYS_limit, SYS_debug, SYS_crashes, SYS_fdctl,
    SYS_cpuload,                /* u64 *, how many -> the number of cores in use; for each one the nanoseconds it had nothing to do */
    SYS_volume,                 /* VOLUME_* */
    SYS_wifi,                   /* WIFI_GET and so on, argument, how many */
    SYS_map,                    /* struct mapping * -> the address */
    SYS_vm,                     /* VM_*, address, size, argument */
    SYS_memfile,                /* -> a file in memory that has no name and goes away with whoever has it open or mapped */
    SYS_threadptr,              /* address: what the register FS of this thread points to, for thread-local variables */
    SYS_local,                  /* LOCAL_*, descriptor, ... */
    SYS_utime,                  /* path, seconds since 1970 or UTIME_NOW_: when the file was changed */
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

/* SYS_fdctl: descriptor, what, value */
enum { FD_FLAGS, FD_SETFLAGS, FD_DUP, FD_TRUNCATE, FD_PATH, FD_UTIME, FD_CHMOD, FD_CHOWN, FD_QUEUED }; /* -> the O_* it has; O_NONBLOCK and O_APPEND can be changed; the lowest free descriptor from value on; the new size of the file; of an open folder: char[PATH_MAX], where it is; the time as for SYS_utime; the mode; uid << 32 | gid, each may be ~0u; of /dev/audio: how many bytes were written and not played yet */
#define UTIME_NOW_ (~0ull >> 1)

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define PATH_MAX 512
#define NAME_MAX 247
#define MAX_FDS 256

enum { FT_NONE, FT_FILE, FT_DIR, FT_CHAR, FT_PIPE, FT_SOCK, FT_PORT, FT_DISK, FT_LOCAL };

struct stat {
    u64 ino, size, blocks;
    i64 mtime, ctime;
    u32 type, nlink, dev, mode, uid, gid;      /* mode: S_* */
};
/* Who may do what with a file: three bits each for its owner, its group and everybody else. A folder needs X to get at what is in it. */
#define S_SETUID 04000                           /* the program runs as the owner of its file */
#define S_STICKY 01000                           /* in this folder everybody can only remove what is theirs */
#define S_IR 4
#define S_IW 2
#define S_IX 1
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
#define SPAWN_CRED       4      /* runs as somebody else: uid, gid, caps and home count. Only for uid 0 */
#define SPAWN_TRACE      8      /* stops before its first instruction and is debugged by the caller */
#define SPAWN_MORE       16     /* more descriptors than 0, 1 and 2: more and nmore count. Without it the kernel does not read these two */
struct spawn_opts {
    i32 fds[3]; u32 flags;      /* fds: parent descriptors for 0,1,2; -1 = closed */
    u32 deny;                   /* DENY_*, in addition to what the caller itself is denied */
    u32 uid, gid, caps;
    const char *home;           /* what /home stands for */
    char *const *envp;          /* the environment, NULL: none */
    const char *confine;        /* with DENY_FILES: the only folder of the user it can still use */
    const char *grant;          /* with DENY_FILES: a single file it can use as well, because the user has opened it with this program */
    const struct spawn_fd *more;
    u64 nmore;                  /* up to SPAWN_FDS */
};
struct spawn_fd { i32 from, to; }; /* descriptor of the caller, and which one it becomes in the new process: 3 or more */
#define SPAWN_FDS 32
#define WAIT_NOHANG 1


/* ---- users ----
 * uid 0 is the system. Every process belongs to a user and passes that on. /home is not a folder: it stands for the home folder of the
 * user of the process, /users/NAME. */
#define GID_ADMIN 10
#define GID_USERS 100
#define UID_FIRST 1000
#define CAP_ADMIN   1           /* member of the group of administrators: may become uid 0 with /bin/sudo */
#define CAP_CONSOLE 2           /* sits in front of the computer: screen, keyboard and mouse. Is not passed on */
#define DENY_NET    1           /* what an application has not asked for in its app.conf */
#define DENY_FILES  2
#define DENY_SOUND  4
#define DENY_SPAWN  8
#define DENY_SYSTEM 16          /* switching off, keyboard layout, volume */
#define DENY_CODE   32          /* running code it has made or loaded itself */
struct cred { u32 uid, gid, caps, deny, ruid, pad; char home[128]; }; /* ruid: who has started a program with S_SETUID */

/* SYS_limit: which, new value or LIMIT_KEEP -> the old one, 0 = no limit. Is passed on; only uid 0 can raise it again */
enum { LIMIT_MEMORY, LIMIT_PROCESSES, LIMIT_COUNT };     /* bytes for each process; processes of the user */
#define LIMIT_KEEP (~0ull)

/* SYS_kill: pid, how */
enum { KILL_END, KILL_STOP, KILL_CONTINUE };

/* ---- debugging: SYS_debug(op, pid, address, buffer, size) ----
 * A process stops at a breakpoint (int3), after a step, at a fault and when it is told to; its debugger learns about it with DBG_WAIT. */
enum { DBG_ATTACH, DBG_DETACH, DBG_WAIT, DBG_GETREGS, DBG_SETREGS, DBG_READ, DBG_WRITE, DBG_CONTINUE, DBG_STEP, DBG_STOP }; /* DBG_WAIT: address = milliseconds */
enum { DBG_STARTED = 1, DBG_BREAKPOINT, DBG_STEPPED, DBG_FAULT, DBG_STOPPED, DBG_EXITED };
struct dbgregs { u64 rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp, r8, r9, r10, r11, r12, r13, r14, r15, rip, rflags; };
struct dbgevent { u32 kind, tid; i32 vec, code; u64 addr, err; struct dbgregs r; };

/* SYS_crashes: the newest one that is known already, struct crashinfo *, how many -> number. Of the own user, for uid 0 of everybody */
struct crashinfo { u64 seq; i64 time; i32 pid, vec; u32 uid, frames; u64 rip, addr, err, rsp, trace[16]; char name[32]; };

#define CLOCK_MONOTONIC 0
#define CLOCK_REALTIME 1        /* whole seconds since 1970 */
#define CLOCK_REALTIME_NS 2     /* the same in nanoseconds */

enum { PROC_RUNNING, PROC_READY, PROC_SLEEPING, PROC_ZOMBIE };
struct procinfo {
    i32 pid, ppid;
    u32 state, threads, uid, stopped;
    u64 cpu_ns, mem_bytes, start_ns;
    char name[32];
};
struct sysinfo {
    u64 mem_total, mem_free, kheap_bytes, uptime_ns, idle_ns, ctx_switches, interrupts, syscalls;
    u32 procs, threads;
    u64 disk_reads, disk_writes, net_rx, net_tx;   /* sectors / bytes */
    char cpu[49], version[31];
};

/* ---- memory ----
 * SYS_map: memory of its own (MAP_ANONYMOUS), or a file that appears in memory. With MAP_SHARED all who have mapped the file see the same
 * memory, and what they change gets into the file; with MAP_PRIVATE changes stay with the process. No page is ever writable and
 * executable at the same time (-EACCES), and shared ones are never executable. Touching a page behind the end of the file ends the program.
 * SYS_vm: address and size have to lie in what SYS_map or SYS_mmap have given; both count in whole pages.
 *   VM_PROTECT: argument = PROT_*. VM_SYNC: what was changed in shared files is on the disk afterwards.
 *   VM_DROP: the content is not needed any more; memory of its own reads as zeros, a file as it is on the disk */
#define PROT_NONE  0
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4
#define MAP_SHARED    1
#define MAP_PRIVATE   2
#define MAP_FIXED     0x10      /* exactly there, instead of what is there now */
#define MAP_ANONYMOUS 0x20
#define MAP_FIXED_NOREPLACE 0x100000 /* exactly there, or -EEXIST */
struct mapping { u64 addr, size, offset; u32 prot, flags; i32 fd; u32 pad; };
enum { VM_PROTECT, VM_SYNC, VM_DROP };

/* ---- sockets between processes of this computer ----
 * LOCAL_PAIR: kind, i32 fds[2]; two ends that are connected with each other
 * LOCAL_NEW: kind -> descriptor. LOCAL_BIND, LOCAL_CONNECT: descriptor, name. LOCAL_LISTEN: descriptor, how many may wait.
 * LOCAL_ACCEPT: descriptor -> descriptor. LOCAL_SHUTDOWN: descriptor, 1 = no more reading, 2 = no more writing, 3 = both
 * LOCAL_SEND, LOCAL_RECV: descriptor, struct localmsg * -> bytes. Descriptors travel with the first byte. read() and write() work as well
 * LOCAL_PEER: descriptor, struct localpeer *; who was at the other end when the connection was made
 * Names are texts of up to 107 bytes that only exist in memory. Only processes of the same user find them, and an application only those
 * of programs that are not allowed more than itself. */
enum { LOCAL_PAIR, LOCAL_NEW, LOCAL_BIND, LOCAL_CONNECT, LOCAL_LISTEN, LOCAL_ACCEPT, LOCAL_SHUTDOWN, LOCAL_SEND, LOCAL_RECV, LOCAL_PEER };
enum { LOCAL_STREAM = 1, LOCAL_DGRAM = 2, LOCAL_SEQPACKET = 5 }; /* bytes; messages; messages. LOCAL_DGRAM only as a pair */
#define LOCAL_MAX 65536         /* bytes of one message */
#define LOCAL_FDS 64            /* descriptors with one message */
#define LOCAL_NOWAIT 1          /* flags to send and to receive */
#define LOCAL_PEEK 2            /* it stays where it is; without its descriptors */
#define LOCAL_CUT 4             /* comes back: the message was longer */
#define LOCAL_FDS_LOST 8        /* comes back: there was no room for all the descriptors */
struct localmsg { void *data; u64 size; i32 *fds; u32 nfds, flags; }; /* nfds: how many there is room for, afterwards how many have come */
struct localpeer { i32 pid; u32 uid, gid; };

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
#define PORT_RIGHTS 2           /* the upper 8 bits of the type say what the sender is denied (DENY_*) */
#define PORT_SYSTEM 4           /* only the system user may send something to it */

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
enum { DISK_SATA = 1, DISK_NVME, DISK_USB };
#define DISK_IN_USE 1
#define DISK_SOURCE 2                                    /* this system was started from it */
struct diskinfo { char name[16], model[48], serial[24]; u64 sectors; u32 block, bus, flags, pad; }; /* sectors: always 512 bytes; block: size of the real ones */
#define DISK_KEY 0x65736172652D6F6Bull                   /* nobody gets here by accident */
struct diskclaim { u64 key, sectors; char name[16], model[48], serial[24]; };    /* as they were in struct diskinfo */
struct diskstart { u64 key; u8 guid[16]; u32 first, pad; };                      /* the partition with the boot loader; before everything else, or last */

/* Sticks, cards and drives that can be pulled out. Each file system on them is a volume; it appears in /volumes once it is mounted.
 * VOLUME_LIST: struct volumeinfo *, how many -> their number. VOLUME_CHANGED: -> a number that is another one after every change
 * VOLUME_MOUNT: the name of a volume, how many seconds the clock on the wall is ahead of UTC. It belongs to the caller afterwards
 * VOLUME_EJECT: the name of a volume or a disk, 1 = even if files are open. Everything on the disk is written and unmounted
 * VOLUME_LOST: -> how many have been pulled out while they were mounted */
enum { VOLUME_LIST, VOLUME_CHANGED, VOLUME_MOUNT, VOLUME_EJECT, VOLUME_LOST };
#define VOLUME_READABLE 1                                /* the file system is one we know */
#define VOLUME_READONLY 2
#define VOLUME_MOUNTED 4
#define VOLUME_HIDDEN 8                                  /* only there to start a computer */
#define VOLUME_MINE 16
#define VOLUME_FAILED 32                                 /* it looked like one we know, but it is damaged */
struct volumeinfo { char name[16], disk[16], kind[12], label[48], path[64], model[48]; u64 bytes; u32 flags, uid, number, pad; }; /* number: counts, whatever is plugged in gets a new one */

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
    u8 wireless;
};

/* ---- wireless networks ---- */
enum { WIFI_GET, WIFI_LIST, WIFI_SCAN, WIFI_JOIN, WIFI_LEAVE, WIFI_POWER }; /* from WIFI_SCAN on only for the system; users ask wifid */
enum { WIFI_OFF, WIFI_IDLE, WIFI_JOINING, WIFI_JOINED };
enum { WIFI_FINE, WIFI_NOT_FOUND, WIFI_NO_ANSWER, WIFI_REFUSED, WIFI_PASSWORD, WIFI_LOST, WIFI_UNSUPPORTED, WIFI_SWITCH, WIFI_BROKEN };
                                                        /* WIFI_SWITCH: a switch of the computer turns it off. WIFI_BROKEN: the adapter does not start */
enum { WIFI_OPEN, WIFI_WPA2, WIFI_WPA3, WIFI_WPA1, WIFI_WEP, WIFI_ENTERPRISE, WIFI_FAST_ONLY }; /* only the first two can be used */
struct wifistate {
    u32 state, why;                                     /* why: how the last connection ended, or did not begin */
    u32 changes, joins;                                 /* joins: the number of the last request */
    char ssid[33];
    u8 bssid[6], security, channel, scanning;
    i32 signal;                                         /* dBm, 0: not known */
    u64 scanned;                                        /* when the last search has ended, as SYS_clock counts; 0: never */
};
struct wifinet { char ssid[33]; u8 bssid[6], security, channel, used; i32 signal; };
/* The service wifid: messages of the type MSG_USER + one of these to the port "wifid", each with a struct wifiask; before WIFID_JOIN with
 * a new password comes WIFID_KEY with the 32 bytes. The answer is a struct wifiresult; to WIFID_KNOWN one for each network, then -ENOENT. */
enum { WIFID_KEY = 1, WIFID_JOIN, WIFID_LEAVE, WIFID_SCAN, WIFID_FORGET, WIFID_KNOWN, WIFID_ON, WIFID_OFF };
struct wifiask { char ssid[33]; u8 security, key; i32 port; }; /* key: with the one sent before. Otherwise with the one that is remembered */
struct wifiresult { i32 error, why; char ssid[33]; u8 security; };
struct wifijoin { char ssid[33]; u8 security, pmk[32]; }; /* the key made of name and password with PBKDF2 */
