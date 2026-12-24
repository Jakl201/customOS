/* Processes: creation, termination, waiting, user threads and futexes. */
#include <vfs.h>
#include <ipc.h>
#include <klog.h>
#include <irq.h>

struct proc *proc_list;
static int next_pid = 1;

extern struct thread *uthread_create(struct proc *p, void (*fn)(void *), void *arg);
extern void thread_interrupt(struct thread *t);

#define USER_STACK_SIZE (1024 * 1024)

struct proc *proc_find(int pid) {
    for (struct proc *p = proc_list; p; p = p->next) if (p->pid == pid) return p;
    return NULL;
}

/* First kernel-side code of a user thread: drop to ring 3. */
static void user_thread_main(void *arg) {
    (void)arg;
    struct regs r = {0};
    r.rip = current->uentry;
    r.rdi = current->uarg;
    r.rsi = current->ustack;    /* main thread: argv array sits at the stack pointer */
    r.rsp = current->ustack;
    r.cs = SEL_UCODE;
    r.ss = SEL_UDATA;
    r.rflags = RFLAGS_IF | 2;
    if (current->proc->killed) thread_exit();
    cli();
    kernel_unlock();
    enter_user(&r);
}

static struct thread *add_thread(struct proc *p, u64 entry, u64 arg, u64 stack) {
    struct thread *t = uthread_create(p, user_thread_main, NULL);
    if (!t) return NULL;
    t->uentry = entry;
    t->uarg = arg;
    t->ustack = stack;
    t->pnext = p->threads;
    p->threads = t;
    p->nthreads++;
    return t;
}

/* Build the initial stack in the new address space through the direct map: argv, NULL, envp, NULL, the strings. Where it is differs every time. */
static u64 setup_stack(struct vmspace *vm, char *const argv[], int argc, int envc) {
    u64 top = USER_TOP - PAGE_SIZE - (random_u64() % 4096) * PAGE_SIZE, base = top - USER_STACK_SIZE;
    int all = argc + envc;
    if (!vm_map_anon(vm, base, USER_STACK_SIZE, VMA_R | VMA_W)) return 0;
    size_t strings = 0;
    for (int i = 0; i < all; i++) strings += strlen(argv[i]) + 1;
    size_t total = ALIGN_UP(strings, 16) + ALIGN_UP((size_t)(all + 2) * 8, 16) + random_u64() % 128 * 16;
    if (total > 256 * 1024) return 0;
    u64 sp = top - total, str = sp + ALIGN_UP((size_t)(all + 2) * 8, 16);
    u8 *img = kzalloc(total);
    if (!img) return 0;
    for (int i = 0; i < all; i++) {
        size_t l = strlen(argv[i]) + 1;
        ((u64 *)img)[i < argc ? i : i + 1] = str;
        memcpy(img + (str - sp), argv[i], l);
        str += l;
    }
    for (u64 va = sp & ~PAGE_MASK; va < top; va += PAGE_SIZE) {
        if (!vm_fault(vm, va, 2)) { kfree(img); return 0; }
        u64 a = MAX(va, sp);
        memcpy((u8 *)phys_to_virt(vmm_lookup(vm->pml4, va) & PTE_ADDR) + (a - va), img + (a - sp), va + PAGE_SIZE - a);
    }
    kfree(img);
    return sp;
}

static u32 owned_by(u32 uid) { u32 n = 0; for (struct proc *p = proc_list; p; p = p->next) n += p->cred.ruid == uid; return n; }
/* Who the new process is. A program with S_SETUID runs as its owner, unless it was started by something that is denied anything. */
static void credentials(struct proc *p, const struct proc *parent, const struct spawn_opts *o, const struct owner *file, const char *path) {
    if (!parent) return; /* the first one: the system itself */
    p->cred = parent->cred;
    p->cred.caps &= ~(u32)CAP_CONSOLE;
    memcpy(p->limit, parent->limit, sizeof p->limit);
    strlcpy(p->confine, parent->confine, sizeof p->confine);
    strlcpy(p->ground, parent->ground, sizeof p->ground);
    strlcpy(p->granted, parent->granted, sizeof p->granted);
    if (!o) return;
    if (o->flags & SPAWN_CRED) {
        p->cred.uid = p->cred.ruid = o->uid;
        p->cred.gid = o->gid;
        p->cred.caps = o->caps;
        strlcpy(p->cred.home, o->home ? o->home : "", sizeof p->cred.home);
    }
    if (o->deny & DENY_FILES && !(p->cred.deny & DENY_FILES)) {
        bool home = !strncmp(path, "/home/", 6);
        strlcpy(p->confine, o->confine ? o->confine : "", sizeof p->confine);
        snprintf(p->ground, sizeof p->ground, "%s%s", home ? p->cred.home : "", home ? path + 5 : path);
        *strrchr(p->ground, '/') = 0;
        const char *g = o->grant ? o->grant : "";
        home = !strncmp(g, "/home/", 6);
        snprintf(p->granted, sizeof p->granted, "%s%s", home ? p->cred.home : "", home ? g + 5 : g);
    }
    p->cred.deny |= o->deny;
    if (file->mode & S_SETUID && !p->cred.deny && !(o->flags & SPAWN_TRACE)) p->cred.uid = file->uid;
}

int proc_spawn(const char *path, char *const argv[], int argc, int envc, const struct spawn_opts *o, struct proc *parent) {
    u8 *image;
    size_t size;
    struct owner own;
    if (parent && parent->cred.uid && parent->limit[LIMIT_PROCESSES] && owned_by(parent->cred.ruid) >= parent->limit[LIMIT_PROCESSES]) return -EAGAIN;
    int e = vfs_program(path, &image, &size, &own);
    if (e) return e;
    struct proc *p = kzalloc(sizeof *p);
    if (p) p->vm = vmspace_create();
    if (!p || !p->vm) { kfree(p); kfree(image); return -ENOMEM; }
    u64 entry = 0, sp = 0;
    e = elf_load(p->vm, image, size, &entry);
    kfree(image);
    if (!e && !(sp = setup_stack(p->vm, argv, argc, envc))) e = -ENOMEM;
    if (e) goto fail;

    const char *base = strrchr(path, '/');
    strlcpy(p->name, base ? base + 1 : path, sizeof p->name);
    strlcpy(p->cwd, parent ? parent->cwd : "/", sizeof p->cwd);
    p->start_ns = now_ns();
    credentials(p, parent, o, &own, path);
    if (parent && o && o->flags & SPAWN_TRACE) { p->tracer = parent; p->stop_asked = true; }
    p->pid = next_pid++;
    struct thread *t = add_thread(p, entry, (u64)argc, sp);
    if (!t) { e = -ENOMEM; goto fail; }
    for (int i = 0; i < 3 && parent && o; i++) {
        int fd = o->fds[i];
        if (fd >= 0 && fd < MAX_FDS && parent->fds[fd]) p->fds[i] = file_get(parent->fds[fd]);
    }
    for (u64 i = 0; parent && o && i < o->nmore; i++) { /* the numbers were checked */
        struct file *f = parent->fds[o->more[i].from], **to = &p->fds[o->more[i].to];
        if (f && !*to) *to = file_get(f);
    }
    p->detached = !parent || (o && (o->flags & SPAWN_DETACH));
    p->parent = p->detached ? NULL : parent;
    p->next = proc_list;
    proc_list = p;
    if (o && (o->flags & SPAWN_FOREGROUND) && p->fds[0]) tty_set_foreground(p->fds[0], p->pid);
    int pid = p->pid;
    thread_ready(t);
    return pid;
fail:
    vmspace_destroy(p->vm);
    kfree(p);
    return e;
}

int proc_thread_create(u64 entry, u64 arg, u64 stack) {
    struct proc *p = current->proc;
    if (entry >= USER_TOP || stack >= USER_TOP || p->nthreads >= 256) return -EINVAL;
    struct thread *t = add_thread(p, entry, arg, (stack & ~15ull) - 8); /* as after a call: compilers rely on that */
    if (!t) return -ENOMEM;
    int tid = t->tid;
    thread_ready(t);
    return tid;
}

static void proc_free(struct proc *p) {
    for (struct proc **pp = &proc_list; *pp; pp = &(*pp)->next) if (*pp == p) { *pp = p->next; break; }
    kfree(p);
}

static void kill_locked(struct proc *p, int code) {
    if (p->killed || p->zombie) return;
    p->killed = true;
    p->exit_code = code;
    for (struct thread *t = p->threads; t; t = t->pnext) thread_interrupt(t);
    wq_wake_all(&p->event_wait);
}
bool proc_may_control(const struct proc *p) { return is_system() || (current->proc->cred.ruid == p->cred.ruid && !current->proc->cred.deny); }

/* ---- stopping and debugging ---- */
static void resume(struct proc *p) { p->stopped = p->stop_asked = false; wq_wake_all(&p->resume); }
/* Threads that are in their program on other cores stop as well, when they look into the kernel. The debugger hears nothing before that. */
static void settle(struct proc *p) {
    for (int i = 0; i < 100; i++) {
        bool any = false;
        for (struct thread *t = p->threads; t; t = t->pnext) if (t != current && t->state == T_RUNNING) { any = true; thread_interrupt(t); }
        if (!any) return;
        wq_wait_io(NULL, now_ns() + 1000000);
    }
}
/* A thread that is about to go back to its program waits here for as long as its process is stopped. */
void proc_stop_here(struct regs *r, u32 kind, int vec, u64 addr) {
    struct proc *p = current->proc;
    u64 f = irq_save();
    current->uregs = r;
    r->rflags &= ~0x100ull;
    current->step = false;
    while (kind && p->stopped && !p->killed) wq_wait(&p->resume, FOREVER); /* another thread has something to say as well */
    if (!p->killed && (kind || p->stop_asked)) {
        p->stop_asked = false;
        p->stopped = true;
        settle(p);
        if (p->tracer) {
            if (!kind) kind = p->nthreads == 1 && r->rip == current->uentry ? DBG_STARTED : DBG_STOPPED;
            p->event = (struct dbgevent){.kind = kind, .tid = (u32)current->tid, .vec = vec, .addr = addr, .err = r->err};
            p->event.r = (struct dbgregs){r->rax, r->rbx, r->rcx, r->rdx, r->rsi, r->rdi, r->rbp, r->rsp, r->r8, r->r9, r->r10, r->r11, r->r12, r->r13, r->r14, r->r15, r->rip, r->rflags};
            wq_wake_all(&p->event_wait);
        }
    }
    while (p->stopped && !p->killed) wq_wait(&p->resume, FOREVER);
    if (current->step) r->rflags |= 0x100;
    current->uregs = NULL;
    irq_restore(f);
    if (p->killed) { sti(); thread_exit(); }
}
int proc_signal(int pid, int how) {
    struct proc *p = proc_find(pid);
    if (!p || p->zombie) return -ENOENT;
    if (!proc_may_control(p)) return -EPERM;
    if (how == KILL_END) return proc_kill(pid, 137);
    if (how == KILL_CONTINUE) { if (!p->tracer) resume(p); return p->tracer ? -EBUSY : 0; }
    if (how != KILL_STOP) return -EINVAL;
    p->stop_asked = true;
    for (struct thread *t = p->threads; t; t = t->pnext) thread_interrupt(t); /* also what is waiting for something: its call says EINTR */
    return 0;
}
/* Memory of another process, page by page, whatever its protection says: a debugger writes breakpoints into program code. */
static i64 debug_memory(int pid, u64 addr, u64 buf, u64 size, bool write) {
    u8 *k = size <= 65536 ? kmalloc(size + 1) : NULL;
    if (!k) return -EINVAL;
    i64 done = 0;
    if (write && copy_from_user(k, (void *)buf, size)) { kfree(k); return -EFAULT; }
    struct proc *p = proc_find(pid); /* only now: copying may have to wait for a disk, and meanwhile it could have ended */
    if (!p || p->tracer != current->proc || p->zombie || !p->vm || !p->stopped) { kfree(k); return -ENOENT; }
    while ((u64)done < size) {
        u64 va = addr + (u64)done, n = MIN(size - (u64)done, PAGE_SIZE - (va & PAGE_MASK)), pte;
        if (va < addr || va >= USER_TOP) break;
        if (!(pte = vmm_lookup(p->vm->pml4, va)) && (!vm_fault(p->vm, va, 4) || !(pte = vmm_lookup(p->vm->pml4, va)))) break;
        if (!vm_is_private(p->vm, va) && !(pte & PTE_OWN)) break;
        u8 *m = (u8 *)phys_to_virt(pte & PTE_ADDR) + (va & PAGE_MASK);
        if (write) memcpy(m, k + done, n); else memcpy(k + done, m, n);
        done += (i64)n;
    }
    if (!write && done && copy_to_user((void *)buf, k, (size_t)done)) done = -EFAULT;
    kfree(k);
    return done ? done : -EFAULT;
}
i64 debug_call(int op, int pid, u64 addr, u64 buf, u64 size) {
    struct dbgregs d;
    if (op == DBG_SETREGS && copy_from_user(&d, (void *)buf, sizeof d)) return -EFAULT; /* first of all, because this may take a while */
    struct proc *p = proc_find(pid), *me = current->proc;
    if (!p || p == me) return -ENOENT;
    if (op == DBG_ATTACH) {
        if (!proc_may_control(p) || (p->cred.uid != p->cred.ruid && !is_system())) return -EPERM;
        if (p->tracer || p->zombie || !p->parent) return -EBUSY; /* the first process waits for nobody */
        p->tracer = me;
        return proc_signal(pid, KILL_STOP);
    }
    if (p->tracer != me) return -EPERM;
    if (op == DBG_WAIT) {
        struct dbgevent ev;
        u64 end = addr == FOREVER ? FOREVER : now_ns() + addr * 1000000, f = irq_save();
        int e = 0;
        while (!(p = proc_find(pid)) || (!p->event.kind && !p->zombie && !p->killed)) { if (!p) break; if ((e = wq_wait(&p->event_wait, end))) break; }
        if (!p) e = -ENOENT;
        if (!e) { ev = p->event; p->event.kind = 0; if (!ev.kind) ev = (struct dbgevent){.kind = DBG_EXITED, .code = p->exit_code}; }
        irq_restore(f);
        return e ? e : copy_to_user((void *)buf, &ev, sizeof ev);
    }
    if (p->zombie || !p->vm) return -ENOENT;
    struct thread *t = p->threads;
    while (t && !(t->uregs && (!size || op == DBG_READ || op == DBG_WRITE || (u64)t->tid == size))) t = t->pnext; /* size: which thread */
    switch (op) {
    case DBG_READ: case DBG_WRITE: return !p->stopped ? -EBUSY : debug_memory(pid, addr, buf, size, op == DBG_WRITE);
    case DBG_STOP: return proc_signal(pid, KILL_STOP);
    case DBG_DETACH: p->tracer = NULL; p->event.kind = 0; resume(p); return 0;
    case DBG_STEP: if (!p->stopped || !t) return -EBUSY; t->step = true; /* fall through */
    case DBG_CONTINUE: if (!p->stopped) return -EBUSY; p->event.kind = 0; resume(p); return 0;
    case DBG_GETREGS: case DBG_SETREGS: {
        if (!p->stopped || !t) return -EBUSY;
        struct regs *r = t->uregs;
        if (op == DBG_GETREGS) {
            d = (struct dbgregs){r->rax, r->rbx, r->rcx, r->rdx, r->rsi, r->rdi, r->rbp, r->rsp, r->r8, r->r9, r->r10, r->r11, r->r12, r->r13, r->r14, r->r15, r->rip, r->rflags};
            return copy_to_user((void *)buf, &d, sizeof d);
        }
        if (d.rip >= USER_TOP || d.rsp >= USER_TOP) return -EINVAL; /* sysret does not survive an address that is none */
        r->rax = d.rax; r->rbx = d.rbx; r->rcx = d.rcx; r->rdx = d.rdx; r->rsi = d.rsi; r->rdi = d.rdi; r->rbp = d.rbp; r->rsp = d.rsp;
        r->r8 = d.r8; r->r9 = d.r9; r->r10 = d.r10; r->r11 = d.r11; r->r12 = d.r12; r->r13 = d.r13; r->r14 = d.r14; r->r15 = d.r15;
        r->rip = d.rip;
        r->rflags = (r->rflags & ~0xCD5ull) | (d.rflags & 0xCD5); /* only the results of calculations */
        return 0;
    }
    }
    return -EINVAL;
}

/* ---- programs that have crashed ---- */
static struct crashinfo crashes[32];
static u64 ncrashes;
void crash_record(const struct regs *r, u64 addr) {
    struct proc *p = current->proc;
    struct crashinfo c = {.time = realtime(), .pid = p->pid, .vec = (i32)r->vec, .uid = p->cred.ruid, .rip = r->rip, .addr = addr, .err = r->err, .rsp = r->rsp};
    strlcpy(c.name, p->name, sizeof c.name);
    for (u64 bp = r->rbp, f[2]; c.frames < ARRAY_LEN(c.trace); bp = f[0]) { /* who called whom */
        if (bp & 7 || copy_from_user(f, (void *)bp, sizeof f) || !f[1] || f[1] >= USER_TOP) break;
        c.trace[c.frames++] = f[1];
        if (f[0] <= bp) break;
    }
    c.seq = ++ncrashes;
    crashes[c.seq % ARRAY_LEN(crashes)] = c;
}
i64 crash_list(u64 after, u64 buf, u64 max) {
    i64 n = 0;
    if (ncrashes > ARRAY_LEN(crashes)) after = MAX(after, ncrashes - ARRAY_LEN(crashes));
    for (u64 s = after + 1; s <= ncrashes && (u64)n < max; s++) {
        struct crashinfo *c = &crashes[s % ARRAY_LEN(crashes)];
        if (!is_system() && c->uid != current->proc->cred.ruid) continue;
        if (copy_to_user((struct crashinfo *)buf + n, c, sizeof *c)) return -EFAULT;
        n++;
    }
    return n;
}

int proc_kill(int pid, int code) {
    struct proc *p = proc_find(pid);
    if (!p || p->zombie) return -ENOENT;
    kill_locked(p, code);
    return 0;
}
void proc_kill_current(int code) { kill_locked(current->proc, code); }

NORETURN void proc_exit(int code) {
    kill_locked(current->proc, code);
    thread_exit();
}

/* Called by an exiting thread; the last one tears the process down. */
void proc_thread_gone(struct thread *t) {
    struct proc *p = t->proc;
    for (struct thread **pp = &p->threads; *pp; pp = &(*pp)->pnext) if (*pp == t) { *pp = t->pnext; break; }
    if (--p->nthreads) { t->proc = NULL; return; }

    sti();
    p->killed = true;
    for (int i = 0; i < MAX_FDS; i++) if (p->fds[i]) { file_put(p->fds[i]); p->fds[i] = NULL; }
    port_proc_exit(p->pid);
    shm_proc_exit(p->pid);
    vm_unmap(p->vm, USER_BASE, USER_TOP - USER_BASE); /* here, because what was changed in files is written now, and that takes its time */
    for (struct proc *c = proc_list, *n; c; c = n) { /* orphans reap themselves */
        n = c->next;
        if (c->tracer == p) { c->tracer = NULL; kill_locked(c, 137); } /* what it has debugged is full of its breakpoints */
        if (c->parent != p) continue;
        c->parent = NULL;
        c->detached = true;
        if (c->zombie) proc_free(c);
    }
    cli();
    t->proc = NULL;
    cpu_load_space(kernel_pml4);
    vmspace_destroy(p->vm);
    p->vm = NULL;
    p->cpu_ns += now_ns() - t->last_in;
    p->zombie = true;
    if (p->detached) proc_free(p);
    else wq_wake_all(&p->parent->child_wait);
}

int proc_wait(int pid, int *status, u32 flags) {
    struct proc *self = current->proc;
    u64 f = irq_save();
    int r;
    for (;;) {
        bool any = false;
        for (struct proc *c = proc_list; c; c = c->next) {
            if (c->parent != self || (pid > 0 && c->pid != pid)) continue;
            any = true;
            if (!c->zombie) continue;
            r = c->pid;
            *status = c->exit_code;
            proc_free(c);
            goto out;
        }
        if (!any) { r = -ECHILD; break; }
        if (flags & WAIT_NOHANG) { r = 0; break; }
        if ((r = wq_wait(&self->child_wait, FOREVER))) break;
    }
out:
    irq_restore(f);
    return r;
}

int proc_list_info(struct procinfo *out, int max) {
    int n = 0;
    for (struct proc *p = proc_list; p && n < max; p = p->next) {
        struct procinfo *i = &out[n++];
        memset(i, 0, sizeof *i);
        i->pid = p->pid;
        i->ppid = p->parent ? p->parent->pid : 0;
        i->threads = (u32)p->nthreads;
        i->cpu_ns = p->cpu_ns;
        i->start_ns = p->start_ns;
        i->uid = p->cred.uid;
        i->stopped = p->stopped;
        i->mem_bytes = p->vm ? p->vm->anon_pages * PAGE_SIZE : 0;
        i->state = p->zombie ? PROC_ZOMBIE : PROC_SLEEPING;
        for (struct thread *t = p->threads; t; t = t->pnext)
            if (t->state == T_RUNNING) { i->state = PROC_RUNNING; i->cpu_ns += now_ns() - t->last_in; }
            else if (t->state == T_READY && i->state != PROC_RUNNING) i->state = PROC_READY;
        strlcpy(i->name, p->name, sizeof i->name);
    }
    return n;
}

/* Futexes: one global queue, matched on (process, address). */
static struct waitq futex_q;

int futex_wait(u64 uaddr, u32 val, u64 timeout) {
    u32 cur;
    u64 deadline = timeout == FOREVER ? FOREVER : now_ns() + timeout;
    u64 f = irq_save();
    int r = copy_from_user(&cur, (void *)uaddr, 4);
    if (!r && cur != val) r = -EAGAIN;
    if (!r) {
        current->futex = uaddr;
        while (current->futex && !r) r = wq_wait(&futex_q, deadline);
        current->futex = 0;
    }
    irq_restore(f);
    return r;
}
int futex_wake(u64 uaddr, int n) {
    int woken = 0;
    u64 f = irq_save();
    for (struct thread *t = futex_q.head, *next; t && woken < n; t = next) { /* nobody else: who is awake for a moment for nothing would miss the next call */
        next = t->qnext;
        if (t->futex == uaddr && t->proc == current->proc) { t->futex = 0; woken++; wq_wake_thread(&futex_q, t); }
    }
    irq_restore(f);
    return woken;
}
