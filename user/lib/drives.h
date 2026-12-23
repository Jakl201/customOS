/* The drives of this computer and what is on them. */
#pragma once
#include <nova.h>

struct volume {
    u64 start, sectors;         /* 512 bytes each */
    u8 type[16], guid[16];      /* from a GPT */
    char kind[24], name[40];    /* "NTFS", "EFI System"; what its owner calls it, may be empty */
};
struct drive {
    struct diskinfo d;
    int error;                  /* it could not be read */
    bool used;                  /* there is something that would be lost, as far as can be told */
    bool windows, linux_, nova; /* it seems to have such a system */
    bool raid;                  /* it belongs to a set of drives that only work together */
    int count, more;            /* volumes, and how many there are that did not fit */
    struct volume vol[24];
};
int  drives_load(struct drive *out, int max);                         /* their number, or an error */
void drives_look(struct drive *d, int fd);                            /* finds out what is on one of them */
const char *drive_name(const struct drive *d);
void drive_contents(char *out, size_t cap, const struct drive *d);    /* "Windows, 4 partitions" */
void drive_volume(char *out, size_t cap, const struct volume *v);     /* "“Data”, 931 GB, NTFS" */
