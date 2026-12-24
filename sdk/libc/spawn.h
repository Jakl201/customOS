#pragma once
#include <sys/posix.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { int fd[3], n; struct { int from, to; } more[32]; } posix_spawn_file_actions_t; /* the new process has 0, 1, 2 and what adddup2 names, nothing else */
typedef int posix_spawnattr_t;
int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *f, const posix_spawnattr_t *a, char *const argv[], char *const env[]);
int posix_spawnp(pid_t *pid, const char *name, const posix_spawn_file_actions_t *f, const posix_spawnattr_t *a, char *const argv[], char *const env[]);
int posix_spawn_file_actions_init(posix_spawn_file_actions_t *f), posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *f);
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *f, int from, int to), posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *f, int fd);
#ifdef __cplusplus
}
#endif
