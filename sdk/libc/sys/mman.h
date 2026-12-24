/* Files in memory, memory shared between processes, and its protection. Nothing can be writable and executable at the same time (EACCES), shared
 * memory is never executable, and an application needs the permission "code" for PROT_EXEC. Pages behind the end of a file end the program. */
#pragma once
#include <sys/posix.h>
#ifdef __cplusplus
extern "C" {
#endif
#define PROT_NONE  0
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4
#define MAP_SHARED    1
#define MAP_PRIVATE   2
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON MAP_ANONYMOUS
#define MAP_FIXED_NOREPLACE 0x100000
#define MAP_NORESERVE 0 /* memory is always only taken when it is touched */
#define MAP_STACK 0
#define MAP_FAILED ((void *)-1)
#define MS_ASYNC 1 /* the same as MS_SYNC. Without msync() changes get into the file after some seconds, or when the last mapping ends */
#define MS_INVALIDATE 2
#define MS_SYNC 4
#define MADV_NORMAL 0
#define MADV_RANDOM 1
#define MADV_SEQUENTIAL 2
#define MADV_WILLNEED 3
#define MADV_DONTNEED 4
#define MADV_FREE 8 /* the same as MADV_DONTNEED */
#define MFD_CLOEXEC 1
void *mmap(void *at, size_t n, int prot, int flags, int fd, off_t from);
int munmap(void *at, size_t n), mprotect(void *at, size_t n, int prot), msync(void *at, size_t n, int how), madvise(void *at, size_t n, int what);
int memfd_create(const char *name, unsigned flags); /* a file without a name; the name is not kept anywhere */
int shm_open(const char *name, int flags, mode_t mode), shm_unlink(const char *name);
#ifdef __cplusplus
}
#endif
