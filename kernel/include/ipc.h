#pragma once
#include <sched.h>

struct file;

/* Shared memory: page lists referenced by handles (processes) and mappings. */
#define SHM_GRANTS 4
struct shm {
    int id;
    u32 refs;
    int owner, grants[SHM_GRANTS];
    size_t count;
    struct shm *next;
    phys_t pages[];
};
int  shm_create(size_t size);
i64  shm_map(int id, size_t need);
int  shm_grant(int id, int pid);
int  shm_close(int id);
void shm_put(struct shm *s);
void shm_proc_exit(int pid);

/* Message ports. */
int  port_create(const char *name, u32 flags, struct file **out);
int  port_find(const char *name);
int  port_send(int id, const struct msg *m);
int  port_recv(struct file *f, struct msg *m, u64 timeout_ns);
void port_proc_exit(int pid);

/* Input routing: keyboard and mouse drivers call these. */
int  input_attach(struct file *port);
bool input_attached(void);                      /* somebody gets the events */
void input_key(int code, bool down);
void input_key_held(int code, bool down);       /* for keyboards that do not repeat a key by themselves */
void input_tick(void);                          /* 250 times a second */
bool input_caps(void);
void input_present(int keyboards, int mice);    /* what has been plugged in (+1) or pulled out (-1) */
u32  input_kinds(void);                         /* INPUT_KEYBOARD | INPUT_MOUSE */
void input_mouse(const struct mouse_event *e);
int  input_set_keymap(int map);
