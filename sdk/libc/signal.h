/* What standard C promises: a program can send signals to itself with raise(). The system does not interrupt programs: ^C and
 * kill() end them at once, and writing into a closed pipe is an error (EPIPE), not a signal. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef int sig_atomic_t;
typedef void (*sighandler_t)(int);
typedef unsigned long sigset_t;
#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGILL 4
#define SIGTRAP 5
#define SIGABRT 6
#define SIGBUS 7
#define SIGFPE 8
#define SIGKILL 9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGWINCH 28
#define NSIG 32
#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIG_ERR ((sighandler_t)-1)
#define SA_RESTART 0x10000000
struct sigaction { sighandler_t sa_handler; sigset_t sa_mask; int sa_flags; };
sighandler_t signal(int sig, sighandler_t f);
int raise(int sig);
int sigaction(int sig, const struct sigaction *now, struct sigaction *before);
static inline int sigemptyset(sigset_t *s) { *s = 0; return 0; }
static inline int sigfillset(sigset_t *s) { *s = ~0ul; return 0; }
static inline int sigaddset(sigset_t *s, int n) { *s |= 1ul << n; return 0; }
static inline int sigdelset(sigset_t *s, int n) { *s &= ~(1ul << n); return 0; }
static inline int sigismember(const sigset_t *s, int n) { return *s >> n & 1; }
#ifndef XEV_H
#define XEV_SIGNAL_H
int kill(int pid, int sig); /* SIGSTOP, SIGCONT; all others end the process; 0: is it there? */
#endif
#ifdef __cplusplus
}
#endif
