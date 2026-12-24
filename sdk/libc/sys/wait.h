#pragma once
#include <sys/posix.h>
#ifdef __cplusplus
extern "C" {
#endif
#define WNOHANG 1
#define WUNTRACED 0
/* what waitpid() stores: the code of the program in bits 8 to 15, or the number of the signal */
#define WIFEXITED(s) (((s) & 127) == 0)
#define WEXITSTATUS(s) ((s) >> 8 & 255)
#define WIFSIGNALED(s) (((s) & 127) != 0)
#define WTERMSIG(s) ((s) & 127)
#define WIFSTOPPED(s) 0
pid_t wait(int *status), waitpid(pid_t pid, int *status, int options);
#ifdef __cplusplus
}
#endif
