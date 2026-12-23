/* Looking into a running program that xcc has compiled: the base of xdb and of the development application.
 * Every call works on one program. dbg_poll() has to be called again and again (or with a long time to wait); it says when the program has stopped. */
#pragma once
#include <xev.h>

struct dbg;
enum { DS_NONE, DS_RUNNING, DS_STOPPED, DS_ENDED };                      /* what the program does */
enum { DW_START, DW_BREAK, DW_STEP, DW_PAUSE, DW_CRASH, DW_END };        /* why it has stopped */
struct dbg_frame { char func[64], file[PATH_MAX]; int line; u64 rip, rbp; bool own; };   /* line 0: not in a source file; own: compiled by xcc */
struct dbg_value { char name[64], type[80], text[200]; u64 addr; int type_no, parts; };  /* parts: how many members or elements it has */

struct dbg *dbg_open(const char *path, char *why, size_t cap);           /* reads the program; NULL: it has no information for a debugger, see why */
void dbg_close(struct dbg *d);                                           /* dbg_end, and forgets everything */
int  dbg_start(struct dbg *d, char *const argv[], struct spawn_opts *o); /* stops at main; o: like spawn_with, or NULL */
void dbg_end(struct dbg *d);                                             /* ends the program, or lets it go if it was running before */
int  dbg_attach(struct dbg *d, int pid);
int  dbg_state(const struct dbg *d);
int  dbg_reason(const struct dbg *d);
int  dbg_exit_code(const struct dbg *d);
int  dbg_pid(const struct dbg *d);
const char *dbg_text(const struct dbg *d);                               /* the reason in words */
bool dbg_poll(struct dbg *d, u64 ms);                                    /* true: something has changed, look at dbg_state */

int  dbg_break(struct dbg *d, const char *file, int line);               /* file: its name is enough. -> the line it really stands in, or < 0 */
int  dbg_break_function(struct dbg *d, const char *name);
bool dbg_unbreak(struct dbg *d, const char *file, int line);
int  dbg_breaks(const struct dbg *d, int i, char *file, size_t cap);     /* the i-th: its line; 0: there is none */

int  dbg_continue(struct dbg *d);
int  dbg_into(struct dbg *d);                                            /* the next line, also in a function that is called */
int  dbg_over(struct dbg *d);                                            /* the next line of this function */
int  dbg_out(struct dbg *d);                                             /* until this function returns */
int  dbg_pause(struct dbg *d);

int  dbg_frames(struct dbg *d, struct dbg_frame *out, int max);          /* who has called whom, the newest first */
int  dbg_locals(struct dbg *d, const struct dbg_frame *f, struct dbg_value *out, int max);
int  dbg_parts(struct dbg *d, const struct dbg_value *of, struct dbg_value *out, int from, int max);
bool dbg_eval(struct dbg *d, const struct dbg_frame *f, const char *expr, struct dbg_value *out); /* a, a.b, a->b, a[i], *a, &a; otherwise out->text says what is wrong */
bool dbg_assign(struct dbg *d, const struct dbg_value *v, const char *text);  /* numbers and characters */
i64  dbg_memory(struct dbg *d, u64 addr, void *out, size_t n);
bool dbg_registers(struct dbg *d, struct dbgregs *r);
const char *dbg_symbol(const struct dbg *d, u64 addr, u64 *offset);      /* the function an address belongs to */
