#pragma once
#include <sched.h>

struct inode;
struct fs;
struct file;
struct owner { u32 uid, gid, mode; };

struct file_ops {
    ssize_t (*read)(struct file *f, void *buf, size_t n);
    ssize_t (*write)(struct file *f, const void *buf, size_t n);
    int     (*poll)(struct file *f);
    void    (*release)(struct file *f);
    u64     (*size)(struct file *f);                   /* only what has one can be positioned */
    i64     (*queued)(struct file *f);                 /* bytes that were written and wait in the device */
};

struct file {
    u32 refs, type, flags;
    u32 flying;                                        /* how many of the references are on their way from one process to another, see local.c */
    u64 pos;
    const struct file_ops *ops;
    void *priv;
    struct inode *inode;
    char *path;                                        /* of a folder: how it was opened */
};

/* Filesystem driver interface. All calls run under fs->lock. */
struct fs_ops {
    int (*lookup)(struct inode *dir, const char *name, struct inode **out);
    int (*create)(struct inode *dir, const char *name, u32 type, const struct owner *o, struct inode **out);
    int (*chown)(struct inode *i, const struct owner *o);
    int (*utime)(struct inode *i, i64 t);
    int (*unlink)(struct inode *dir, const char *name, bool want_dir);
    int (*rename)(struct inode *od, const char *on, struct inode *nd, const char *nn);
    ssize_t (*read)(struct inode *i, void *buf, size_t n, u64 off);
    ssize_t (*write)(struct inode *i, const void *buf, size_t n, u64 off);
    int (*truncate)(struct inode *i, u64 size);
    int (*readdir)(struct inode *dir, u64 *cookie, struct dirent *out); /* 1 entry, 0 end */
    int (*sync)(struct fs *fs);
    int (*statfs)(struct fs *fs, struct statfs *out);
    void (*evict)(struct inode *i);                    /* last reference dropped */
    phys_t (*page)(struct inode *i, u64 n, bool make); /* for files that live in memory: the page itself, so that mappings can use it */
    void (*release)(struct fs *fs);                    /* after it was unmounted and the last file closed: frees fs as well */
};

struct inode {
    struct fs *fs;
    u64 ino, size;
    u32 type, nlink, refs;
    i64 mtime, ctime;
    struct owner own;
    void *priv;
    const struct file_ops *dev;                        /* FT_CHAR */
    struct inode *next;                                /* per-fs cache */
    struct filemap *map;                               /* while programs have it in their memory */
};

struct fs {
    const char *name;
    const struct fs_ops *ops;
    struct inode *root, *cache;
    struct mutex lock;
    u32 dev;
    void *priv;
    u32 users;                                         /* calls that are at work in it */
    u64 moving;                                        /* the folder that is being moved right now, which must not end up in itself */
    bool gone;                                         /* unmounted: it goes away with the last file that is still open */
};

int  vfs_mount(const char *path, struct fs *fs);
int  vfs_unmount(struct fs *fs, bool force);           /* -EBUSY: files are open. force: they can only be closed from now on */
int  vfs_canon(char *out, const char *cwd, const char *path); /* absolute, no . or .. */
#define O_EXEC_ 0x40000000                         /* only inside the kernel: the file is a program that is going to be started */
int  vfs_open(const char *abspath, u32 flags, struct file **out);
int  vfs_chown(const char *abspath, u32 uid, u32 gid, u32 mode); /* ~0 = as it is */
int  vfs_utime(const char *abspath, i64 t, bool now);
int  vfs_stat(const char *abspath, struct stat *st);
int  file_chown(struct file *f, u32 uid, u32 gid, u32 mode);
int  file_utime(struct file *f, i64 t, bool now);
int  file_path(struct file *f, char out[PATH_MAX]);   /* of a folder; -ENOENT: it is not there any more */
int  vfs_mkdir(const char *abspath);
int  vfs_unlink(const char *abspath, bool dir);
int  vfs_rename(const char *from, const char *to);
int  vfs_truncate(const char *abspath, u64 size);
int  vfs_statfs(const char *abspath, struct statfs *out);
int  vfs_sync(void);
int  vfs_program(const char *abspath, u8 **data, size_t *size, struct owner *own);

struct file *file_new(u32 type, u32 flags, const struct file_ops *ops, void *priv);
struct file *file_get(struct file *f);
void file_put(struct file *f);
ssize_t file_read(struct file *f, void *buf, size_t n);
ssize_t file_write(struct file *f, const void *buf, size_t n);
int  file_truncate(struct file *f, u64 size);
i64  file_seek(struct file *f, i64 off, int whence);
int  file_stat(struct file *f, struct stat *st);
int  file_readdir(struct file *f, struct dirent *d);
int  file_poll(struct file *f);

/* inode cache helpers for filesystem drivers */
struct inode *inode_get(struct fs *fs, u64 ino, bool *fresh);
void inode_ref(struct inode *i);
void inode_put(struct inode *i);

/* filemap.c: files in the memory of programs. There is one for each file that is mapped anywhere. Those with "locked" are called under fs->lock */
struct filemap {
    struct inode *inode;
    struct vma *vmas;
    u32 refs;
    size_t nchunks;
    u64 **chunks;                                      /* 512 pages each: physical address | FP_* */
};
void fs_lock(struct fs *fs);                           /* may only be used while a file or an inode keeps it alive, or a mount */
void fs_unlock(struct fs *fs);
struct filemap *filemap_open(struct inode *i);         /* NULL: no memory */
void filemap_put(struct filemap *m);                   /* the last one writes back what was changed. May sleep */
int  filemap_page(struct filemap *m, u64 n, phys_t *out); /* reads it if necessary */
phys_t filemap_there(struct filemap *m, u64 n);        /* only if it is in memory already. Does not sleep */
void filemap_dirty(struct filemap *m, u64 n);
int  filemap_flush(struct filemap *m, bool disk);      /* into the file, and with disk onto the disk */
int  filemap_write_locked(struct inode *i);
int  filemap_sync_locked(struct fs *fs);               /* all files of a file system */
void filemap_read_locked(struct inode *i, void *buf, size_t n, u64 off);          /* what read() gets is what is in memory */
void filemap_written_locked(struct inode *i, const void *buf, size_t n, u64 off); /* and what write() writes gets there */
void filemap_grow_locked(struct inode *i, u64 old);    /* what is behind the old end reads as zeros */
void filemap_hide_locked(struct inode *i, u64 size);   /* before the file becomes shorter: programs lose the pages behind it */
void filemap_cut_locked(struct inode *i, u64 size);    /* and afterwards */

int  memfile_create(struct file **out);                /* a file without a name, tmpfs.c */
struct fs *tmpfs_create(const char *name, u32 mode);
void devfs_init(void);
int  devfs_add(const char *name, const struct file_ops *ops, void *priv, u32 mode);

/* pipes and terminals */
int  pipe_create(struct file **r, struct file **w);
int  pty_create(struct file **master, struct file **slave);
int  tty_ctl(struct file *f, int op, u64 arg);
i64  local_call(int op, u64 a, u64 b, u64 c);   /* SYS_local, see local.c */
bool local_too_long(const struct file *f, size_t n);
void local_only_flying(void);                   /* no process has this file any more, but it waits somewhere to be received */
int  fd_install(struct file *f);                /* -> descriptor of the current process; without a free one the file is given back */
void tty_console_init(void);                    /* serial console terminal, /dev/console */
void tty_console_input(char c);
struct proc;
void tty_set_foreground(struct file *f, int pid);

/* block devices: disks (disk.c) and the RAM disk of a live system */
struct blockdev {
    char name[16], model[48], serial[24];
    u64 sectors;                               /* 512 bytes each */
    u32 block, bus;                            /* bytes that are always transferred together, 512 or 4096; DISK_SATA ..., 0 for no disk */
    bool readonly, gone;                       /* it cannot be written to at all; pulled out */
    bool writable;                             /* of a whole disk: nothing is written to it or to its partitions before this is set */
    bool ejected;                              /* somebody wants to pull it out */
    bool source, claimed;                      /* the system was started from it; a program has it for itself */
    u32 users;                                 /* programs and volumes that have opened it, or one of its partitions */
    int (*rw)(struct blockdev *d, u64 lba, u32 count, void *buf, bool write);
    int (*flush)(struct blockdev *d);
    void (*eject)(struct blockdev *d);         /* only for what can be pulled out */
    /* Only for devices that get their storage while they are used, in units of 4 KB: */
    bool (*claim)(struct blockdev *d, u64 lba);    /* make sure that this place can be written to; false = nothing left */
    void (*release)(struct blockdev *d, u64 lba);  /* its content is no longer needed */
    u64  (*spare)(struct blockdev *d);             /* how many more could be claimed */
    void *priv;
    u64 start;                                 /* partition offset */
    struct blockdev *parent;
    struct blockdev *next;
    u8 type_guid[16], guid[16];
    struct volume *volume;                     /* what is on it, only for what can be pulled out */
};
struct volume {
    char kind[12], label[48], path[64];        /* "FAT32"; path: where it is mounted, or "" */
    bool readable, failed, hidden;             /* readable: we know this file system */
    u32 uid, number;                           /* whose it is as long as it is mounted; every one that is found has another number */
    struct fs *fs;
};
extern u64 disk_read_sectors, disk_write_sectors;
extern struct blockdev *blockdevs;
void blockdev_register(struct blockdev *d);    /* also looks for partitions */
void blockdev_remove(struct blockdev *d);      /* it has been pulled out; frees it, as soon as nobody uses it */
void blockdev_put(struct blockdev *d);         /* one user less */
int  blk_read(struct blockdev *d, u64 lba, u32 count, void *buf);
int  blk_write(struct blockdev *d, u64 lba, u32 count, const void *buf);
int  blk_flush(struct blockdev *d);

void disk_init(const struct boot_info *bi);
void disk_start(void);                         /* start the drivers */
struct fs *disk_root(void);                    /* NULL: there is no volume of ours */
int  disk_list(struct diskinfo *out, int max); /* starts the drivers if that has not been done */
int  disk_open(const char *name, struct file **out); /* to read */
int  disk_claim(const struct diskclaim *c, struct file **out);
int  disk_flush(struct file *f);
bool disk_claimed(void);                    /* a program is writing to a disk */
int  disk_startup(const struct diskstart *s);

/* volumes.c: sticks, cards and drives that come and go. They appear in /volumes when somebody at the computer asks for it */
void volume_look(struct blockdev *d);          /* what is on this partition? */
void volumes_tick(struct blockdev *d);         /* about once a second: write what is due */
void volumes_gone(struct blockdev *d);
int  volumes_list(struct volumeinfo *out, int max);
int  volume_mount(const char *name, i32 offset);
int  volumes_eject(const char *name, bool force);
void volumes_shutdown(void);
extern u32 volumes_changed, volumes_lost;      /* count */

int  fat_look(struct blockdev *d, struct volume *v); /* FAT12, FAT16, FAT32 and exFAT. 0: it is one of them */
int  fat_mount(struct blockdev *d, u32 uid, u32 gid, i32 offset, struct fs **out);
void fat_tick(struct fs *fs);

int  novafs_mount(struct blockdev *d, struct fs **out);
void novafs_shutdown(void);
