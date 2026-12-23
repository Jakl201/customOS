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

/* Build the initial stack in the new address space through the direct map. */
static u64 setup_stack(struct vmspace *vm, char *const argv[], int argc) {
    u64 top = USER_TOP - PAGE_SIZE, base = top - USER_STACK_SIZE;
    if (!vm_map_anon(vm, base, USER_STACK_SIZE, VMA_R | VMA_W)) return 0;
    size_t strings = 0;
    for (int i = 0; i < argc; i++) strings += strlen(argv[i]) + 1;
    size_t total = ALIGN_UP(strings, 16) + ALIGN_UP((size_t)(argc + 1) * 8, 16);
    if (total > 64 * 1024) return 0;
    u64 sp = top - total, str = sp + ALIGN_UP((size_t)(argc + 1) * 8, 16);
    u8 *img = kzalloc(total);
    if (!img) return 0;
    for (int i = 0; i < argc; i++) {
        size_t l = strlen(argv[i]) + 1;
        ((u64 *)img)[i] = str;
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

int proc_spawn(const char *path, char *const argv[], int argc, const struct spawn_opts *o, struct proc *parent) {
    u8 *image;
    size_t size;
    int e = vfs_read_all(path, &image, &size);
    if (e) return e;
    struct proc *p = kzalloc(sizeof *p);
    if (p) p->vm = vmspace_create();
    if (!p || !p->vm) { kfree(p); kfree(image); return -ENOMEM; }
    u64 entry = 0, sp = 0;
    e = elf_load(p->vm, image, size, &entry);
    kfree(image);
    if (!e && !(sp = setup_stack(p->vm, argv, argc))) e = -ENOMEM;
    if (e) goto fail;

    const char *base = strrchr(path, '/');
    strlcpy(p->name, base ? base + 1 : path, sizeof p->name);
    strlcpy(p->cwd, parent ? parent->cwd : "/", sizeof p->cwd);
    p->start_ns = now_ns();
    p->pid = next_pid++;
    struct thread *t = add_thread(p, entry, (u64)argc, sp);
    if (!t) { e = -ENOMEM; goto fail; }
    for (int i = 0; i < 3 && parent && o; i++) {
        int fd = o->fds[i];
        if (fd >= 0 && fd < MAX_FDS && parent->fds[fd]) p->fds[i] = file_get(parent->fds[fd]);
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
    if (entry >= USER_TOP || stack >= USER_TOP || p->nthreads >= 64) return -EINVAL;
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
    for (struct proc *c = proc_list, *n; c; c = n) { /* orphans reap themselves */
        n = c->next;
        if (c->parent != p) continue;
        c->parent = NULL;
        c->detached = true;
        if (c->zombie) proc_free(c);
    }
    cli();
    t->proc = NULL;
    write_cr3(kernel_pml4);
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
    for (struct thread *t = futex_q.head; t && woken < n; t = t->qnext)
        if (t->futex == uaddr && t->proc == current->proc) { t->futex = 0; woken++; }
    if (woken) wq_wake_all(&futex_q);
    irq_restore(f);
    return woken;
}
