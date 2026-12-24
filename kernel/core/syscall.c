/* System call dispatch. Every pointer coming from user space is validated here. */
#include <vfs.h>
#include <ipc.h>
#include <irq.h>
#include <dev.h>
#include <net.h>
#include <wifi.h>
#include <klog.h>

static u64 nsyscalls;
#define IO_CHUNK 65536

static struct file *fget(int fd) { return fd >= 0 && fd < MAX_FDS ? current->proc->fds[fd] : NULL; }
int fd_install(struct file *f) {
    for (int i = 0; i < MAX_FDS; i++) if (!current->proc->fds[i]) { current->proc->fds[i] = f; return i; }
    file_put(f);
    return -EMFILE;
}
/* Copy a path from user space and make it absolute. */
static int upath(char *out, u64 u) {
    char *raw = kmalloc(PATH_MAX);
    if (!raw) return -ENOMEM;
    int e = strncpy_from_user(raw, (const char *)u, PATH_MAX);
    if (e == 0) e = -ENOENT;
    if (e > 0) e = vfs_canon(out, current->proc->cwd, raw);
    kfree(raw);
    return e;
}

static i64 sys_rw(int fd, u64 ubuf, size_t n, bool write) {
    struct file *f = fget(fd);
    if (!f) return -EBADF;
    if (!vm_range_ok(current->proc->vm, ubuf, n, write ? VMA_R : VMA_W)) return -EFAULT;
    if (!n) return 0;
    if (write && local_too_long(f, n)) return -EMSGSIZE;
    file_get(f); /* another thread may close it while we sleep */
    u8 small[512] __attribute__((aligned(16))), *k = n <= sizeof small ? small : kmalloc(MIN(n, IO_CHUNK));
    i64 done = 0, r = k ? 0 : -ENOMEM;
    while (k && (size_t)done < n) {
        size_t c = MIN(n - (size_t)done, IO_CHUNK);
        if (write) {
            if ((r = copy_from_user(k, (void *)(ubuf + (u64)done), c))) break;
            r = file_write(f, k, c);
        } else {
            r = file_read(f, k, c);
            if (r > 0 && copy_to_user((void *)(ubuf + (u64)done), k, (size_t)r)) r = -EFAULT;
        }
        if (r <= 0) break;
        done += r;
        if ((size_t)r < c || (!write && f->type != FT_FILE && f->type != FT_DISK)) break; /* short transfer: report it */
        if (need_resched) yield(); else kernel_breathe(); /* gigabytes must not keep everybody else waiting */
        if (current->proc->killed) break;
    }
    if (k != small) kfree(k);
    file_put(f);
    return done ? done : r;
}

static bool denied(u32 what) { return current->proc->cred.deny & what; }
static bool in_front(void) { return is_system() || current->proc->cred.caps & CAP_CONSOLE; } /* of the computer */

static i64 sys_open(u64 upathp, u32 flags) {
    char path[PATH_MAX];
    struct file *f;
    int e = upath(path, upathp);
    if (!e && denied(DENY_SOUND) && !strcmp(path, "/dev/audio")) e = -EACCES;
    if (!e) e = vfs_open(path, flags & ~O_EXEC_, &f);
    return e ? e : fd_install(f);
}

static i64 sys_spawn(u64 up, u64 uargv, u64 uopts) {
    char path[PATH_MAX];
    struct spawn_opts o;
    int e = upath(path, up);
    if (e) return e;
    memset(&o, 0, sizeof o);
    if (copy_from_user(&o, (void *)uopts, __builtin_offsetof(struct spawn_opts, more))) return -EFAULT;
    if (o.flags & SPAWN_MORE && copy_from_user(&o, (void *)uopts, sizeof o)) return -EFAULT;
    if (denied(DENY_SPAWN) || (o.flags & SPAWN_CRED && !is_system())) return -EPERM;
    struct spawn_fd more[SPAWN_FDS];
    if (!(o.flags & SPAWN_MORE)) { o.more = NULL; o.nmore = 0; } /* programs made for an older version do not have these two */
    if (o.nmore > SPAWN_FDS) return -EINVAL;
    if (o.nmore && copy_from_user(more, o.more, o.nmore * sizeof *more)) return -EFAULT;
    o.more = more;
    for (u64 i = 0; i < o.nmore; i++) if (more[i].to < 3 || more[i].to >= MAX_FDS || !fget(more[i].from)) return -EBADF;
    enum { STRINGS = 128 * 1024, MANY = 4096 };
    struct { char *argv[2 * MANY], home[sizeof current->proc->cred.home], confine[sizeof current->proc->confine], grant[PATH_MAX], text[STRINGS]; } *k = kmalloc(sizeof *k);
    if (!k) return -ENOMEM;
    int n = 0, argc = 0;
    size_t used = 0;
    i64 r = 0;
    k->home[0] = k->confine[0] = k->grant[0] = 0;
    if (o.flags & SPAWN_CRED && o.home && strncpy_from_user(k->home, o.home, sizeof k->home) < 0) r = -EFAULT;
    if (o.confine && strncpy_from_user(k->confine, o.confine, sizeof k->confine) < 0) r = -EFAULT;
    if (o.grant && !r) r = upath(k->grant, (u64)o.grant);
    o.grant = k->grant;
    o.home = k->home;
    o.confine = k->confine;
    for (int list = 0; list < 2 && !r; list++) { /* the arguments, then the environment */
        u64 from = list ? (u64)o.envp : uargv, p;
        if (list) argc = n;
        for (int i = 0; from && !r; i++) {
            if (copy_from_user(&p, (void *)(from + (u64)i * 8), 8)) { r = -EFAULT; break; }
            if (!p) break;
            if (i == MANY) { r = -E2BIG; break; }
            int l = strncpy_from_user(k->text + used, (const char *)p, STRINGS - used);
            if (l < 0) { r = l == -EFAULT ? -EFAULT : -E2BIG; break; }
            k->argv[n++] = k->text + used;
            used += (size_t)l + 1;
        }
    }
    if (!r) r = proc_spawn(path, k->argv, argc, n - argc, &o, current->proc);
    kfree(k);
    return r;
}

static i64 sys_limit(u32 which, u64 v) {
    struct proc *p = current->proc;
    if (which >= LIMIT_COUNT) return -EINVAL;
    u64 old = p->limit[which];
    if (v == LIMIT_KEEP) return (i64)old;
    if (!is_system() && old && (!v || v > old)) return -EPERM;
    p->limit[which] = v;
    return (i64)old;
}

static i64 sys_poll(u64 ufds, u32 n, i64 timeout_ms) {
    struct pollfd p[MAX_FDS];
    if (n > MAX_FDS || copy_from_user(p, (void *)ufds, n * sizeof *p)) return -EFAULT;
    u64 deadline = timeout_ms < 0 ? FOREVER : now_ns() + (u64)timeout_ms * 1000000;
    u64 fl = irq_save();
    int ready, e = 0;
    for (;;) {
        ready = 0;
        for (u32 i = 0; i < n; i++) {
            struct file *f = fget(p[i].fd);
            p[i].revents = f ? (i16)(file_poll(f) & (p[i].events | POLLERR | POLLHUP)) : POLLERR;
            ready += p[i].revents != 0;
        }
        if (ready || e || !timeout_ms) break;
        e = wq_wait(&poll_waitq, deadline);
        if (e == -EINTR) break;
    }
    irq_restore(fl);
    if (e == -EINTR && !ready) return e;
    return copy_to_user((void *)ufds, p, n * sizeof *p) ? -EFAULT : ready;
}

static i64 sys_sysinfo(u64 u) {
    struct sysinfo s = {0};
    struct heap_stats h;
    struct netinfo ni;
    heap_get_stats(&h);
    s.mem_total = pmm_total();
    s.mem_free = pmm_free_bytes();
    s.kheap_bytes = (h.slab_pages + h.big_pages) * PAGE_SIZE;
    s.uptime_ns = now_ns();
    s.idle_ns = sched_idle_ns();
    s.ctx_switches = sched_switches();
    for (int i = 0x20; i < 0x100; i++) s.interrupts += irq_count(i);
    s.syscalls = nsyscalls;
    for (struct proc *p = proc_list; p; p = p->next) s.procs++;
    s.threads = sched_thread_count();
    s.disk_reads = disk_read_sectors;
    s.disk_writes = disk_write_sectors;
    if (!net_info(&ni)) { s.net_rx = ni.rx_bytes; s.net_tx = ni.tx_bytes; }
    strlcpy(s.cpu, cpu.brand, sizeof s.cpu);
    strlcpy(s.version, XEV_VERSION, sizeof s.version);
    return copy_to_user((void *)u, &s, sizeof s);
}

static i64 sys_list(u64 u, int max, bool pci) {
    size_t sz = pci ? sizeof(struct pciinfo) : sizeof(struct procinfo);
    if (max <= 0) return -EINVAL;
    if (max > 256) max = 256;
    void *k = kzalloc((size_t)max * sz);
    if (!k) return -ENOMEM;
    int n = 0;
    if (pci) {
        struct pciinfo *o = k;
        for (struct pci_dev *d = pci_devs; d && n < max; d = d->next, n++) {
            o[n] = (struct pciinfo){d->bus, d->dev, d->fn, d->cls, d->sub, d->prog, d->vendor, d->device, ""};
            strlcpy(o[n].driver, d->driver ? d->driver : "", sizeof o[n].driver);
        }
    } else n = proc_list_info(k, max);
    int e = copy_to_user((void *)u, k, (size_t)n * sz);
    kfree(k);
    return e ? e : n;
}

/* The first process to acquire the display owns it, and with it mode setting and raw input. */
static int display_owner;
static bool owns_display(void) {
    if (display_owner && !proc_find(display_owner)) display_owner = 0;
    return !display_owner || display_owner == current->proc->pid;
}
bool display_taken(void) { return display_owner != 0; }
static i64 sys_display_acquire(u64 u) {
    if (!in_front()) return -EPERM;
    if (!owns_display()) return -EBUSY;
    struct display_info i;
    int e = fb_info(&i);
    if (e) return e;
    fb_console_enable(false);
    i.fb = (u32 *)vm_map_device(current->proc->vm, fb_phys(), (size_t)i.pitch * i.height, PTE_WC);
    if (!i.fb) return -ENOMEM;
    display_owner = current->proc->pid;
    return copy_to_user((void *)u, &i, sizeof i);
}

static i64 two_fds(int e, struct file *a, struct file *b, u64 u) {
    if (e) return e;
    int fd[2] = {fd_install(a), -1};
    if (fd[0] < 0) { file_put(b); return fd[0]; }
    fd[1] = fd_install(b);
    if (fd[1] < 0) { file_put(a); current->proc->fds[fd[0]] = NULL; return fd[1]; }
    return copy_to_user((void *)u, fd, sizeof fd);
}

static i64 sys_volume(int op, u64 u, u64 x) {
    char name[16];
    if (op == VOLUME_CHANGED) return volumes_changed;
    if (op == VOLUME_LOST) return volumes_lost;
    if (denied(DENY_FILES) || (op != VOLUME_LIST && denied(DENY_SYSTEM))) return -EPERM;
    if (op == VOLUME_LIST) {
        struct volumeinfo *k = kzalloc(16 * sizeof *k);
        int n = k ? volumes_list(k, (int)MIN(x, 16ul)) : -ENOMEM;
        if (n > 0 && copy_to_user((void *)u, k, (size_t)n * sizeof *k)) n = -EFAULT;
        kfree(k);
        return n;
    }
    int e = strncpy_from_user(name, (char *)u, sizeof name);
    if (e < 0) return e;
    return op == VOLUME_MOUNT ? volume_mount(name, (i32)x) : op == VOLUME_EJECT ? volumes_eject(name, x & 1) : -EINVAL;
}

static i64 sys_disk(int op, u64 u, u64 max) {
    struct file *f;
    struct diskclaim c;
    struct diskstart s;
    char name[sizeof c.name];
    i64 e = -EINVAL;
    if (op != DISK_FIND && op != DISK_FLUSH && !is_system()) return -EPERM; /* a disk holds the files of everybody */
    switch (op) {
    case DISK_FIND: {
        struct diskinfo *k = kzalloc(32 * sizeof *k);
        if (!k) return -ENOMEM;
        e = disk_list(k, (int)MIN(max, 32ul));
        if (e > 0 && copy_to_user((void *)u, k, (size_t)e * sizeof *k)) e = -EFAULT;
        kfree(k);
        return e;
    }
    case DISK_OPEN:
        if ((e = strncpy_from_user(name, (char *)u, sizeof name)) >= 0) e = disk_open(name, &f);
        return e ? e : fd_install(f);
    case DISK_CLAIM:
        if (copy_from_user(&c, (void *)u, sizeof c)) return -EFAULT;
        c.name[sizeof c.name - 1] = c.model[sizeof c.model - 1] = c.serial[sizeof c.serial - 1] = 0;
        return (e = disk_claim(&c, &f)) ? e : fd_install(f);
    case DISK_FLUSH:
        if (!(f = fget((int)u))) return -EBADF;
        file_get(f);
        e = disk_flush(f);
        file_put(f);
        return e;
    case DISK_STARTUP: return copy_from_user(&s, (void *)u, sizeof s) ? -EFAULT : disk_startup(&s);
    }
    return e;
}

/* May the process take this much more memory? */
static bool affordable(u64 size) {
    u64 max = current->proc->limit[LIMIT_MEMORY];
    return !max || (size <= max && current->proc->vm->anon_pages * PAGE_SIZE + size <= max);
}
static int protection(u32 prot) { /* -> VMA_*; nothing can be written to and executed at the same time */
    if (prot & ~(u32)(PROT_READ | PROT_WRITE | PROT_EXEC)) return -EINVAL;
    if (prot & PROT_WRITE && prot & PROT_EXEC) return -EACCES;
    if (prot & PROT_EXEC && denied(DENY_CODE)) return -EACCES;
    return prot ? (int)(prot | VMA_R) : 0;
}
static i64 sys_map(u64 u) {
    struct mapping k;
    struct file *f = NULL;
    struct filemap *m = NULL;
    if (copy_from_user(&k, (void *)u, sizeof k)) return -EFAULT;
    int prot = protection(k.prot), fixed = k.flags & MAP_FIXED_NOREPLACE ? 2 : k.flags & MAP_FIXED ? 1 : 0, e = 0;
    bool shared = k.flags & MAP_SHARED, anon = k.flags & MAP_ANONYMOUS;
    u32 max = VMA_R | VMA_W | (shared ? 0 : VMA_X);
    if (prot < 0) return prot;
    if (!k.size || shared == !!(k.flags & MAP_PRIVATE) || (k.offset & PAGE_MASK)) return -EINVAL;
    if (k.size > USER_TOP || (!anon && k.offset > ~0ull - k.size)) return -ENOMEM;
    k.size = ALIGN_UP(k.size, PAGE_SIZE);
    if (prot & ~max) return -EACCES;
    if ((shared ? anon : prot != 0) && (anon || prot & VMA_W) && !affordable(k.size)) return -ENOMEM;
    if (!anon) {
        if (!(f = fget(k.fd))) return -EBADF;
        if (f->type != FT_FILE || !f->inode) return -ENODEV;
        if ((f->flags & O_ACCMODE) == O_WRONLY) return -EACCES;
        if (shared && (f->flags & O_ACCMODE) != O_RDWR) max &= ~(u32)VMA_W;
        if (prot & ~max) return -EACCES;
        file_get(f);
    } else if (shared && ((e = memfile_create(&f)) || (e = file_truncate(f, k.size)))) { if (f) file_put(f); return e; }
    if (f) {
        m = filemap_open(f->inode);
        file_put(f);
        if (!m) return -ENOMEM;
    }
    return vm_map(current->proc->vm, k.addr, fixed, k.size, (u32)prot, max, m, anon ? 0 : k.offset / PAGE_SIZE, shared);
}
static i64 sys_vm(int op, u64 addr, u64 size, u64 arg) {
    struct vmspace *vm = current->proc->vm;
    if (op == VM_SYNC) return vm_sync(vm, addr, size);
    if (op == VM_DROP) return vm_drop(vm, addr, size);
    if (op != VM_PROTECT || arg >> 32) return -EINVAL;
    int prot = protection((u32)arg);
    if (prot < 0) return prot;
    return prot & VMA_W && !affordable(0) ? -ENOMEM : vm_protect(vm, addr, size, (u32)prot);
}

static i64 dispatch(struct regs *r) {
    u64 a = r->rdi, b = r->rsi, c = r->rdx, d = r->r10;
    char path[PATH_MAX];
    struct file *f, *g;
    int e;
    switch (r->rax) {
    case SYS_exit: proc_exit((int)a);
    case SYS_thread_create: return proc_thread_create(a, b, c);
    case SYS_thread_exit: thread_exit();
    case SYS_futex_wait: return futex_wait(a, (u32)b, c == FOREVER ? FOREVER : c * 1000000);
    case SYS_futex_wake: return futex_wake(a, (int)b);
    case SYS_spawn: return sys_spawn(a, b, c);
    case SYS_waitpid: {
        int st = 0;
        i64 pid = proc_wait((int)a, &st, (u32)c);
        if (pid > 0 && b && copy_to_user((void *)b, &st, 4)) return -EFAULT;
        return pid;
    }
    case SYS_kill: return proc_signal((int)a, (int)b);
    case SYS_getpid: return current->proc->pid;
    case SYS_yield: yield(); return 0;
    case SYS_sleep: sleep_ns(a); return 0;
    case SYS_clock: return a == CLOCK_REALTIME ? realtime() : a == CLOCK_REALTIME_NS ? realtime_ns() : (i64)now_ns();
    case SYS_mmap: {
        if (!affordable(a)) return -ENOMEM;
        u64 p = vm_map_anon(current->proc->vm, 0, a, VMA_R | VMA_W);
        return p ? (i64)p : -ENOMEM;
    }
    case SYS_munmap: return vm_unmap(current->proc->vm, a, b);

    case SYS_map: return sys_map(a);
    case SYS_vm: return sys_vm((int)a, b, c, d);
    case SYS_memfile: return (e = memfile_create(&f)) ? e : fd_install(f);
    case SYS_threadptr:
        if (a >= USER_TOP) return -EINVAL; /* also keeps the processor from complaining about an address that is none */
        current->fsbase = a;
        wrmsr(MSR_FSBASE, a);
        return 0;
    case SYS_local: return local_call((int)a, b, c, d);

    case SYS_open: return sys_open(a, (u32)b);
    case SYS_close:
        if (!(f = fget((int)a))) return -EBADF;
        current->proc->fds[(int)a] = NULL; /* the same truncation as in fget: a is a 64-bit user value */
        file_put(f);
        return 0;
    case SYS_read: return sys_rw((int)a, b, c, false);
    case SYS_write: return sys_rw((int)a, b, c, true);
    case SYS_seek: case SYS_ttyctl: { /* like all calls that may sleep, keep the file while another thread could close it */
        if (!(f = fget((int)a))) return -EBADF;
        file_get(f);
        i64 ret = r->rax == SYS_seek ? file_seek(f, (i64)b, (int)c) : tty_ctl(f, (int)b, c);
        file_put(f);
        return ret;
    }
    case SYS_stat: case SYS_fstat: {
        struct stat st;
        if (r->rax == SYS_fstat) { if (!(f = fget((int)a))) return -EBADF; file_get(f); e = file_stat(f, &st); file_put(f); }
        else if (!(e = upath(path, a))) e = vfs_stat(path, &st);
        return e ? e : copy_to_user((void *)b, &st, sizeof st);
    }
    case SYS_readdir: {
        struct dirent de;
        if (!(f = fget((int)a))) return -EBADF;
        file_get(f);
        e = file_readdir(f, &de);
        file_put(f);
        return e <= 0 ? e : copy_to_user((void *)b, &de, sizeof de) ? -EFAULT : 1;
    }
    case SYS_mkdir: return (e = upath(path, a)) ? e : vfs_mkdir(path);
    case SYS_unlink: return (e = upath(path, a)) ? e : vfs_unlink(path, false);
    case SYS_rmdir: return (e = upath(path, a)) ? e : vfs_unlink(path, true);
    case SYS_rename: {
        char to[PATH_MAX];
        if ((e = upath(path, a)) || (e = upath(to, b))) return e;
        return vfs_rename(path, to);
    }
    case SYS_truncate: return (e = upath(path, a)) ? e : vfs_truncate(path, b);
    case SYS_chdir: {
        struct stat st;
        if ((e = upath(path, a)) || (e = vfs_stat(path, &st))) return e;
        if (st.type != FT_DIR) return -ENOTDIR;
        strlcpy(current->proc->cwd, path, PATH_MAX);
        return 0;
    }
    case SYS_getcwd: {
        size_t l = strlen(current->proc->cwd) + 1;
        return b < l ? -ENAMETOOLONG : copy_to_user((void *)a, current->proc->cwd, l);
    }
    case SYS_dup2: {
        if (!(f = fget((int)a)) || b >= MAX_FDS) return -EBADF;
        if (a == b) return (i64)b;
        g = current->proc->fds[b];
        current->proc->fds[b] = file_get(f);
        if (g) file_put(g);
        return (i64)b;
    }
    case SYS_fdctl:
        if (!(f = fget((int)a))) return -EBADF;
        if (b == FD_FLAGS) return f->flags & (O_ACCMODE | O_APPEND | O_NONBLOCK);
        if (b == FD_SETFLAGS) { f->flags = (f->flags & ~(u32)(O_APPEND | O_NONBLOCK)) | ((u32)c & (O_APPEND | O_NONBLOCK)); return 0; }
        if (b == FD_TRUNCATE) { file_get(f); e = file_truncate(f, c); file_put(f); return e; }
        if (b == FD_PATH) { file_get(f); if (!(e = file_path(f, path)) && copy_to_user((void *)c, path, strlen(path) + 1)) e = -EFAULT; file_put(f); return e; }
        if (b == FD_UTIME) { file_get(f); e = file_utime(f, c == UTIME_NOW_ ? realtime() : (i64)c, c == UTIME_NOW_); file_put(f); return e; }
        if (b == FD_CHMOD || b == FD_CHOWN) { file_get(f); e = b == FD_CHMOD ? file_chown(f, ~0u, ~0u, (u32)c) : file_chown(f, (u32)(c >> 32), (u32)c, ~0u); file_put(f); return e; }
        if (b == FD_QUEUED) return f->ops && f->ops->queued ? f->ops->queued(f) : -EINVAL;
        if (b != FD_DUP) return -EINVAL;
        for (u64 i = c; i < MAX_FDS; i++) if (!current->proc->fds[i]) { current->proc->fds[i] = file_get(f); return (i64)i; }
        return -EMFILE;
    case SYS_pipe: e = pipe_create(&f, &g); return two_fds(e, f, g, a);
    case SYS_openpty: e = pty_create(&f, &g); return two_fds(e, f, g, a);
    case SYS_sync: return vfs_sync();
    case SYS_statfs: {
        struct statfs sf;
        if ((e = upath(path, a)) || (e = vfs_statfs(path, &sf))) return e;
        return copy_to_user((void *)b, &sf, sizeof sf);
    }
    case SYS_poll: return sys_poll(a, (u32)b, (i64)c);

    case SYS_port_create: {
        char name[32] = "";
        if (a && (e = strncpy_from_user(name, (char *)a, sizeof name)) < 0) return e;
        if (*name && port_find(name) > 0) return -EEXIST;
        if (!strcmp(name, "desktop") ? !in_front() : !strncmp(name, "sys.", 4) && !is_system()) return -EPERM; /* nobody can pretend to be these */
        int id = port_create(name, (u32)b, &f), fd;
        if (id < 0) return id;
        if ((fd = fd_install(f)) < 0) return fd;
        return (i64)id << 32 | fd;
    }
    case SYS_port_find: {
        char name[32];
        if ((e = strncpy_from_user(name, (char *)a, sizeof name)) < 0) return e;
        return port_find(name);
    }
    case SYS_send: {
        struct msg m;
        if (copy_from_user(&m, (void *)b, sizeof m)) return -EFAULT;
        if (m.type < MSG_USER) return -EPERM; /* kernel message types cannot be forged */
        m.pid = current->proc->pid;
        return port_send((int)a, &m);
    }
    case SYS_recv: {
        struct msg m;
        if (!(f = fget((int)a))) return -EBADF;
        file_get(f);
        e = port_recv(f, &m, c == FOREVER ? FOREVER : c * 1000000);
        file_put(f);
        return e ? e : copy_to_user((void *)b, &m, sizeof m);
    }
    case SYS_shm_create: return shm_create(a);
    case SYS_shm_map: return shm_map((int)a, b);
    case SYS_shm_grant: return shm_grant((int)a, (int)b);
    case SYS_shm_close: return shm_close((int)a);
    case SYS_display_acquire: return sys_display_acquire(a);
    case SYS_display_mode: return owns_display() && in_front() ? fb_set_mode((u32)a, (u32)b) : -EPERM;
    case SYS_input_attach: return !owns_display() || !in_front() ? -EPERM : (f = fget((int)a)) ? input_attach(f) : -EBADF;
    case SYS_keymap: return denied(DENY_SYSTEM) ? -EPERM : input_set_keymap((int)a);

    case SYS_sysinfo: return sys_sysinfo(a);
    case SYS_proclist: return sys_list(a, (int)b, false);
    case SYS_pcilist: return sys_list(a, (int)b, true);
    case SYS_power:
        if (!in_front() && !(current->proc->cred.caps & CAP_ADMIN)) return -EPERM;
        if (denied(DENY_SYSTEM)) return -EPERM;
        if (disk_claimed()) return -EBUSY; /* half a system on a drive helps nobody */
        klog("power: %s requested by %s\n", a == POWER_REBOOT ? "reboot" : "shutdown", current->proc->name);
        machine_shutdown(a == POWER_REBOOT);
    case SYS_klog: {
        if (!is_system() && !(current->proc->cred.caps & CAP_ADMIN)) return -EPERM;
        char *k = kmalloc(65536);
        if (!k) return -ENOMEM;
        u64 from = 0;
        if (c && copy_from_user(&from, (void *)c, 8)) { kfree(k); return -EFAULT; }
        size_t n = klog_read(k, MIN(b, 65536), c ? &from : NULL);
        e = copy_to_user((void *)a, k, n);
        if (!e && c) e = copy_to_user((void *)c, &from, 8);
        kfree(k);
        return e ? e : (i64)n;
    }
    case SYS_hwinfo: { struct hwinfo hw; machine_info(&hw); return copy_to_user((void *)a, &hw, sizeof hw); }
    case SYS_cpuload: {
        u64 idle[MAX_CPUS];
        for (int i = 0; i < cpus_online; i++) idle[i] = sched_cpu_idle_ns(i);
        return copy_to_user((void *)a, idle, MIN(b, (u64)cpus_online) * 8) ? -EFAULT : cpus_online;
    }
    case SYS_settime: return is_system() ? realtime_set((i64)a) : -EPERM;
    case SYS_audio: {
        struct audioinfo ai;
        if (a != AUDIO_INFO && denied(DENY_SYSTEM)) return -EPERM;
        if (a == AUDIO_VOLUME) { audio_set((int)MIN(b, 100ul), -1); return 0; }
        if (a == AUDIO_MUTE) { audio_set(-1, b != 0); return 0; }
        if (a != AUDIO_INFO) return -EINVAL;
        audio_info(&ai);
        return copy_to_user((void *)b, &ai, sizeof ai);
    }
    case SYS_disk: return sys_disk((int)a, b, c);
    case SYS_volume: return sys_volume((int)a, b, c);
    case SYS_cred: return copy_to_user((void *)a, &current->proc->cred, sizeof current->proc->cred);
    case SYS_chmod: return (e = upath(path, a)) ? e : vfs_chown(path, ~0u, ~0u, (u32)b);
    case SYS_chown: return (e = upath(path, a)) ? e : vfs_chown(path, (u32)b, (u32)c, ~0u);
    case SYS_utime: return (e = upath(path, a)) ? e : vfs_utime(path, b == UTIME_NOW_ ? realtime() : (i64)b, b == UTIME_NOW_);
    case SYS_limit: return sys_limit((u32)a, b);
    case SYS_debug: return debug_call((int)a, (int)b, c, d, r->r8);
    case SYS_crashes: return crash_list(a, b, c);
    case SYS_random: {
        u8 k[256];
        if (b > sizeof k) return -EINVAL;
        random_bytes(k, b);
        return copy_to_user((void *)a, k, b);
    }

    case SYS_socket: if (denied(DENY_NET)) return -EACCES; e = sock_create((int)a, &f); return e ? e : fd_install(f);
    case SYS_wifi: return a != WIFI_GET && denied(DENY_SYSTEM) ? -EPERM : wifi_call((int)a, b, c);
    case SYS_netinfo: {
        struct netinfo ni;
        e = net_info(&ni);
        return e ? e : copy_to_user((void *)a, &ni, sizeof ni);
    }
    case SYS_bind: case SYS_connect: case SYS_listen: case SYS_accept: case SYS_shutdown: case SYS_sendto: case SYS_recvfrom: {
        if (!(f = fget((int)a))) return -EBADF;
        if (f->type != FT_SOCK) return -EINVAL;
        struct sockaddr sa = {0};
        file_get(f);
        i64 ret = -EFAULT;
        switch (r->rax) {
        case SYS_bind: if (!copy_from_user(&sa, (void *)b, sizeof sa)) ret = sock_bind(f, &sa); break;
        case SYS_connect: if (!copy_from_user(&sa, (void *)b, sizeof sa)) ret = sock_connect(f, &sa); break;
        case SYS_listen: ret = sock_listen(f, (int)b); break;
        case SYS_shutdown: ret = sock_shutdown(f); break;
        case SYS_accept:
            ret = sock_accept(f, &g, &sa);
            if (!ret) { ret = fd_install(g); if (b && ret >= 0 && copy_to_user((void *)b, &sa, sizeof sa)) ret = -EFAULT; }
            break;
        case SYS_sendto: case SYS_recvfrom: {
            u8 *k = c <= 65536 ? kmalloc(c + 1) : NULL;
            if (!k) { ret = -EMSGSIZE; break; }
            if (r->rax == SYS_sendto) {
                if (!copy_from_user(k, (void *)b, c) && !copy_from_user(&sa, (void *)d, sizeof sa)) ret = sock_sendto(f, k, c, &sa);
            } else {
                ret = sock_recvfrom(f, k, c, &sa, r->r8 == FOREVER ? FOREVER : r->r8 * 1000000);
                if (ret >= 0 && (copy_to_user((void *)b, k, (size_t)ret) || (d && copy_to_user((void *)d, &sa, sizeof sa)))) ret = -EFAULT;
            }
            kfree(k);
            break;
        }
        }
        file_put(f);
        return ret;
    }
    }
    return -ENOSYS;
}

void syscall_dispatch(struct regs *r) { /* interrupts are off, before and after */
    kernel_lock();
    sti();
    nsyscalls++;
    r->rax = (u64)dispatch(r);
    cli();
    return_to_user_work(r);
    kernel_unlock();
}
