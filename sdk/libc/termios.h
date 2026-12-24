/* A terminal of Xevyron OS has two ways of working: it edits a line and shows what is typed (ICANON and ECHO), or it hands on every key. Without
 * ICANON or without ECHO it is the second one. */
#pragma once
#include <sys/posix.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned tcflag_t, speed_t;
typedef unsigned char cc_t;
#define NCCS 20
struct termios { tcflag_t c_iflag, c_oflag, c_cflag, c_lflag; cc_t c_cc[NCCS]; };
#define ISIG 1
#define ICANON 2
#define ECHO 8
#define ECHOE 16
#define ECHONL 64
#define IEXTEN 0x8000
#define BRKINT 2
#define INPCK 16
#define ISTRIP 32
#define INLCR 64
#define IGNCR 128
#define ICRNL 256
#define IXON 1024
#define OPOST 1
#define ONLCR 4
#define CS8 0x30
#define VMIN 6
#define VTIME 5
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
int tcgetattr(int fd, struct termios *t), tcsetattr(int fd, int when, const struct termios *t);
static inline void cfmakeraw(struct termios *t) { t->c_lflag &= ~(tcflag_t)(ECHO | ICANON | ISIG | IEXTEN); t->c_oflag &= ~(tcflag_t)OPOST; }
#ifdef __cplusplus
}
#endif
