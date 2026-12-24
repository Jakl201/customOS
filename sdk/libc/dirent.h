#pragma once
#include <sys/posix.h>
#ifdef __cplusplus
extern "C" {
#endif
#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10 /* there are none */
#define DT_SOCK 12
struct dirent { ino_t d_ino; unsigned char d_type; char d_name[248]; };
typedef struct xev_dir DIR;
DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);
int closedir(DIR *d), dirfd(DIR *d);
DIR *fdopendir(int fd);
void rewinddir(DIR *d);
int scandir(const char *path, struct dirent ***out, int (*want)(const struct dirent *), int (*cmp)(const struct dirent **, const struct dirent **));
int alphasort(const struct dirent **a, const struct dirent **b);
#ifdef __cplusplus
}
#endif
