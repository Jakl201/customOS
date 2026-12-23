#pragma once
#include <sys/posix.h>
typedef struct { int fd[3]; } posix_spawn_file_actions_t; /* for the descriptors 0, 1 and 2; all others are closed in the new process */
typedef int posix_spawnattr_t;
int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *f, const posix_spawnattr_t *a, char *const argv[], char *const env[]);
int posix_spawnp(pid_t *pid, const char *name, const posix_spawn_file_actions_t *f, const posix_spawnattr_t *a, char *const argv[], char *const env[]);
int posix_spawn_file_actions_init(posix_spawn_file_actions_t *f), posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *f);
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *f, int from, int to), posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *f, int fd);
