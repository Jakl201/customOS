/* NovaFS on-disk format (little endian, 4 KiB blocks). tools/novafs.py implements the same layout.
 *
 *  block 0        superblock
 *  journal        header block + up to 504 images of metadata blocks
 *  inode bitmap   1 block (32768 inodes max)
 *  block bitmap   1 bit per block, set = used
 *  inode table    128-byte inodes, 32 per block, inode 1 is the root directory
 *  data           file contents, directories, index blocks
 *
 * Directories are arrays of 256-byte records; a record with ino 0 is free. */
#pragma once
#include <xevyron/types.h>

#define NFS_MAGIC   0x3130534641564F4Eull  /* "NOVAFS01" */
#define NFS_JMAGIC  0x4C4E524A41564F4Eull  /* "NOVAJRNL" */
#define NFS_BLOCK   4096
#define NFS_ROOT    1
#define NFS_DIRECT  12
#define NFS_PTRS    1024
#define NFS_JMAX    504
#define NFS_IPB     32
#define NFS_CLEAN   1
#define NFS_MODE    0x10000
#define NFS_OLDMODE 0755

struct nfs_super {
    u64 magic;
    u32 version, block_size;
    u32 blocks, inodes;
    u32 journal_start, journal_blocks;
    u32 ibitmap_start, bbitmap_start, bbitmap_blocks;
    u32 itable_start, itable_blocks, data_start;
    u32 free_blocks, free_inodes;
    u32 state;                  /* NFS_CLEAN after an orderly shutdown */
    u32 mounts;
};
struct nfs_inode {
    u32 type, nlink;            /* FT_FILE / FT_DIR; type 0 = free */
    u64 size;
    i64 mtime, ctime;
    u32 blocks, pad;
    u32 direct[NFS_DIRECT];
    u32 ind, dind;
    u32 uid, gid, mode;         /* mode: NFS_MODE | S_*; without NFS_MODE the file is from before there were users */
    u8 reserved[20];
};
_Static_assert(sizeof(struct nfs_inode) == 128, "inode layout");
struct nfs_dirent {
    u32 ino;
    u8 type, len;
    u16 pad;
    char name[248];
};
struct nfs_journal {
    u64 magic, seq;
    u32 count, checksum;        /* count 0 = empty; checksum over all block images */
    u32 target[NFS_JMAX];
};
