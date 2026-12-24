#pragma once
#include <sys/posix.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned long fsblkcnt_t, fsfilcnt_t;
struct statvfs { unsigned long f_bsize, f_frsize; fsblkcnt_t f_blocks, f_bfree, f_bavail; fsfilcnt_t f_files, f_ffree, f_favail; unsigned long f_fsid, f_flag, f_namemax; };
#define ST_RDONLY 1
#define ST_NOSUID 2
int statvfs(const char *path, struct statvfs *s), fstatvfs(int fd, struct statvfs *s); /* fstatvfs: only of folders */
#ifdef __cplusplus
}
#endif
