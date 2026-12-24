#pragma once
#include <xevyron/types.h>
#include <xevyron/abi.h>
#include <cpu.h>
#include <mm.h>

/* ---- wait queues ----
 * Only one core is in the kernel at a time (smp.c) and it is not preemptible, so only interrupt
 * handlers can race with a sleeper. Pattern: irq_save(); while (!cond) wq_wait(); irq_restore(); */
struct thread;
struct waitq { struct thread *head, *tail; };
#define FOREVER (~0ull)

/* Sleep until woken, `deadline` (absolute now_ns) or a kill. 0, -ETIMEDOUT or -EINTR. */
int  wq_wait(struct waitq *q, u64 deadline);
void wq_wait_uninterruptible(struct waitq *q);
int  wq_wait_io(struct waitq *q, u64 deadline);   /* not interruptible, for device completions */
void wq_wake_all(struct waitq *q);
void wq_wake_one(struct waitq *q);
void wq_wake_thread(struct waitq *q, struct thread *t);  /* this one, wherever it is in the queue */
/* For devices that do not say when they are done: call it between two looks. since: when the waiting has begun. */
void io_pause(u64 since);

struct mutex { struct thread *owner; struct waitq q; };
void mutex_lock(struct mutex *m);
void mutex_unlock(struct mutex *m);

/* Every object that can be poll()ed also signals this queue when its state changes. */
extern struct waitq poll_waitq;
static inline void poll_notify(void) { if (poll_waitq.head) wq_wake_all(&poll_waitq); }

/* ---- threads ---- */
enum tstate { T_READY, T_RUNNING, T_SLEEPING, T_DEAD };
#define PRIO_LEVELS 4   /* 0 highest. User threads move between 1 and 3 (feedback queue) */
#define KSTACK_SIZE 32768

struct proc;
struct thread {
    u64 rsp;
    u8 *kstack;
    u8 *fpu;                    /* 512-byte FXSAVE area, 16-byte aligned */
    int tid;
    enum tstate state;
    u8 prio, base_prio;
    bool interruptible;
    int wake_reason;
    int slice;                  /* ticks left */
    u32 cpu, only;              /* the core it runs on, or did last; 1 + the only one it may run on, 0: any */
    u64 wake_at;
    struct waitq *waiting;
    struct thread *qnext;       /* run queue / wait queue link */
    struct thread *snext;       /* sleep list link */
    struct thread *pnext;       /* threads of the same process */
    struct proc *proc;          /* NULL for kernel threads */
    u64 futex;
    u64 cpu_ns, last_in, slept_at;
    const char *name;
    u64 uentry, uarg, ustack;
    u64 fsbase;                 /* where its thread-local variables are */
    struct regs *uregs;         /* while it is stopped */
    bool step;
    bool trusted;               /* for a moment it does something for the system, whoever has called it */
};
#define current this_thread()
#define need_resched (this_cpu()->resched)

void sched_init(void);
NORETURN void sched_start(void);
NORETURN void sched_idle(void);
bool sched_new_idle(struct percpu *c);
bool sched_nothing_to_do(const struct regs *r); /* a tick or a kick that needs nothing of the kernel */
void thread_pin(int core);                      /* the current one goes on there, -1: anywhere */
void sched_tick(void);
void schedule(void);
void yield(void);
struct thread *kthread_create(const char *name, void (*fn)(void *), void *arg);
NORETURN void thread_exit(void);
void thread_ready(struct thread *t);
void sleep_ns(u64 ns);
void return_to_user_work(struct regs *r);
u64  sched_switches(void);
u64  sched_idle_ns(void);                       /* the average of all cores */
u64  sched_cpu_idle_ns(int cpu);
u32  sched_thread_count(void);

/* ---- processes ---- */
struct file;
struct tty;
struct proc {
    int pid;
    char name[32];
    struct proc *parent, *next;
    struct vmspace *vm;
    struct thread *threads;
    int nthreads;
    struct file *fds[MAX_FDS];
    char cwd[PATH_MAX];
    bool killed, zombie, detached;
    int exit_code;
    struct waitq child_wait;
    u64 cpu_ns, start_ns;
    struct cred cred;
    char confine[128], ground[128];    /* with DENY_FILES: the folder it may use, and the one it was started from, to read */
    char granted[PATH_MAX];            /* and a file the user has opened with it */
    u64 limit[LIMIT_COUNT];
    bool stopped, stop_asked;   /* no thread goes back to its program; it should become so */
    struct waitq resume;
    struct proc *tracer;
    struct dbgevent event;      /* kind 0: nothing new */
    struct waitq event_wait;
};
extern struct proc *proc_list;
static inline struct proc *self(void) { return current ? current->proc : NULL; }
static inline bool is_system(void) { struct proc *p = self(); return !p || !p->cred.uid || current->trusted; }
bool proc_may_control(const struct proc *p);    /* the current one may end, stop or debug p */
int  proc_signal(int pid, int how);
void proc_stop_here(struct regs *r, u32 kind, int vec, u64 addr);
i64  debug_call(int op, int pid, u64 addr, u64 buf, u64 size);
void crash_record(const struct regs *r, u64 addr);
i64  crash_list(u64 after, u64 buf, u64 max);

/* argv: argc arguments and envc variables of the environment. The strings in o are already in the kernel. */
int  proc_spawn(const char *path, char *const argv[], int argc, int envc, const struct spawn_opts *o, struct proc *parent);
struct proc *proc_find(int pid);
int  proc_kill(int pid, int code);
void proc_kill_current(int code);
NORETURN void proc_exit(int code);
int  proc_wait(int pid, int *status, u32 flags);
int  proc_thread_create(u64 entry, u64 arg, u64 stack);
int  proc_list_info(struct procinfo *out, int max);
void proc_thread_gone(struct thread *t);
int  futex_wait(u64 uaddr, u32 val, u64 timeout_ns);
int  futex_wake(u64 uaddr, int n);

NORETURN void enter_user(struct regs *frame);
int  elf_load(struct vmspace *vm, const u8 *image, size_t size, u64 *entry);
