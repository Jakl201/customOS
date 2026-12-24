/* Virtual filesystem: mounts, path resolution and open files. */
#include <vfs.h>
#include <irq.h>
#include <klog.h>

/* ---- mounts and paths ---- */
struct mount { char path[64]; size_t len; struct fs *fs; };
static struct mount mounts[24];
static int nmounts;
static u32 next_dev = 1;

int vfs_mount(const char *path, struct fs *fs) {
    if (nmounts == ARRAY_LEN(mounts)) return -ENOSPC;
    struct mount *m = &mounts[nmounts];
    strlcpy(m->path, path, sizeof m->path);
    m->len = strcmp(path, "/") ? strlen(path) : 0;
    m->fs = fs;
    fs->dev = next_dev++;
    nmounts++;
    klog("vfs: mounted %s on %s\n", fs->name, path);
    return 0;
}

/* Every call works like this: find the file system, then lock it. In between it may be unmounted; then it is still there, but gone. */
void fs_lock(struct fs *fs) { fs->users++; mutex_lock(&fs->lock); }
void fs_unlock(struct fs *fs) {
    bool last = false;
    if (fs->gone && fs->users == 1) {
        last = fs->root->refs == 1;
        for (struct inode *i = fs->cache; i; i = i->next) last &= i == fs->root;
    }
    mutex_unlock(&fs->lock);
    fs->users--;
    if (!last || fs->users) return;
    inode_put(fs->root);
    fs->ops->release(fs);
}
int vfs_unmount(struct fs *fs, bool force) {
    fs_lock(fs);
    int e = fs->gone ? -ENOENT : !force && fs->root->refs > 1 ? -EBUSY : 0;
    for (struct inode *i = fs->cache; i && !e && !force; i = i->next) if (i != fs->root) e = -EBUSY;
    if (!e) e = filemap_sync_locked(fs);
    if (!e && fs->ops->sync) e = fs->ops->sync(fs);
    if (force && !fs->gone) e = 0;
    if (!e) {
        for (int i = 0; i < nmounts; i++) if (mounts[i].fs == fs) {
            klog("vfs: unmounted %s\n", mounts[i].path);
            memmove(&mounts[i], &mounts[i + 1], (size_t)(--nmounts - i) * sizeof *mounts);
            break;
        }
        fs->gone = true;
    }
    fs_unlock(fs);
    return e;
}

int vfs_canon(char *out, const char *cwd, const char *path) {
    size_t n = 0;
    const char *parts[2] = {path[0] == '/' ? "" : cwd, path};
    out[0] = 0;
    for (int k = 0; k < 2; k++) {
        const char *p = parts[k];
        while (*p) {
            while (*p == '/') p++;
            size_t l = 0;
            while (p[l] && p[l] != '/') l++;
            if (!l) break;
            if (l == 2 && p[0] == '.' && p[1] == '.') { while (n && out[--n] != '/') {} out[n] = 0; }
            else if (!(l == 1 && p[0] == '.')) {
                if (l > NAME_MAX || n + l + 2 > PATH_MAX) return -ENAMETOOLONG;
                out[n++] = '/';
                memcpy(out + n, p, l);
                n += l;
                out[n] = 0;
            }
            p += l;
        }
    }
    if (!n) strlcpy(out, "/", PATH_MAX);
    return 0;
}

/* ---- who may do what ---- */
static bool may(const struct inode *i, u32 want) {
    const struct proc *p = self();
    if (is_system()) return !(want & S_IX) || i->type == FT_DIR || i->own.mode & 0111;
    u32 m = i->own.mode;
    if (i->own.uid == p->cred.uid) m >>= 6;
    else if (i->own.gid == p->cred.gid || (i->own.gid == GID_ADMIN && p->cred.caps & CAP_ADMIN)) m >>= 3;
    return (m & want) == want;
}
static bool may_remove(const struct inode *dir, const struct inode *i) { return !(dir->own.mode & S_STICKY) || is_system() || i->own.uid == self()->cred.uid || dir->own.uid == self()->cred.uid; }
/* What is new belongs to whoever makes it. What the system makes in the folder of a user belongs to that user. */
static struct owner new_owner(const struct inode *dir, u32 mode) {
    const struct proc *p = self();
    return p && p->cred.uid ? (struct owner){p->cred.uid, p->cred.gid, mode} : (struct owner){dir->own.uid, dir->own.gid, mode};
}
/* /home stands for the home folder of the user. Programs that have not asked for the files of the user only get at their own folder there. */
static int real_path(char *out, const char *path, bool write) {
    const struct proc *p = self();
    if (!p) { strlcpy(out, path, PATH_MAX); return 0; }
    bool home = *p->cred.home && !strncmp(path, "/home", 5) && (path[5] == '/' || !path[5]);
    if (home && strlen(p->cred.home) + strlen(path + 5) >= PATH_MAX) return -ENAMETOOLONG;
    strlcpy(out, home ? p->cred.home : path, PATH_MAX);
    if (home) strlcat(out, path + 5, PATH_MAX);
    if (!(p->cred.deny & DENY_FILES) || (strncmp(out, "/users/", 7) && strncmp(out, "/volumes/", 9))) return 0;
    size_t n = strlen(p->confine), h = strlen(p->cred.home), g = strlen(p->ground);
    if (n && !strncmp(out, p->confine, n) && (out[n] == '/' || !out[n])) return 0;
    if (*p->granted && !strcmp(out, p->granted)) return 0;
    if (!write && g && !strncmp(out, p->ground, g) && (out[g] == '/' || !out[g])) return 0; /* its own pictures and texts */
    if (!write && !strncmp(out, p->cred.home, h) && (!out[h] || !strcmp(out + h, "/.config/xevyron.conf"))) return 0; /* how everything looks */
    return -EACCES;
}

/* Find the filesystem responsible for an absolute path; *rest = remainder without leading slash. */
static struct fs *fs_for(const char *path, const char **rest) {
    struct mount *best = NULL;
    for (int i = 0; i < nmounts; i++) {
        struct mount *m = &mounts[i];
        if (!strncmp(path, m->path, m->len) && (path[m->len] == '/' || !path[m->len]) && (!best || m->len > best->len)) best = m;
    }
    if (!best) return NULL;
    *rest = path + best->len;
    while (**rest == '/') (*rest)++;
    return best->fs;
}

/* Walk to an inode (referenced). With `last` set, stop at the parent and return the final name. */
static int walk(struct fs *fs, const char *rest, struct inode **out, const char **last) {
    struct inode *i = fs->root;
    if (fs->gone) return -ENOENT;
    inode_ref(i);
    while (*rest) {
        char name[NAME_MAX + 1];
        size_t l = 0;
        while (rest[l] && rest[l] != '/') l++;
        if (i->type != FT_DIR) { inode_put(i); return -ENOTDIR; }
        if (fs->moving && i->ino == fs->moving) { inode_put(i); return -EINVAL; }
        if (!may(i, S_IX)) { inode_put(i); return -EACCES; }
        if (last && !rest[l]) { *last = rest; *out = i; return 0; }
        memcpy(name, rest, l);
        name[l] = 0;
        struct inode *n;
        int e = fs->ops->lookup(i, name, &n);
        inode_put(i);
        if (e) return e;
        i = n;
        rest += l;
        while (*rest == '/') rest++;
    }
    if (last) { inode_put(i); return -EBUSY; } /* operating on a mount root */
    *out = i;
    return 0;
}

struct inode *inode_get(struct fs *fs, u64 ino, bool *fresh) {
    for (struct inode *i = fs->cache; i; i = i->next) if (i->ino == ino) { i->refs++; *fresh = false; return i; }
    struct inode *i = kzalloc(sizeof *i);
    if (!i) return NULL;
    i->fs = fs;
    i->ino = ino;
    i->refs = 1;
    i->next = fs->cache;
    fs->cache = i;
    *fresh = true;
    return i;
}
void inode_ref(struct inode *i) { i->refs++; }
void inode_put(struct inode *i) {
    if (--i->refs) return;
    for (struct inode **pp = &i->fs->cache; *pp; pp = &(*pp)->next) if (*pp == i) { *pp = i->next; break; }
    if (i->fs->ops->evict) i->fs->ops->evict(i);
    kfree(i);
}

static void fill_stat(struct inode *i, struct stat *st) {
    *st = (struct stat){.ino = i->ino, .size = i->size, .blocks = ALIGN_UP(i->size, 512) / 512,
                        .mtime = i->mtime, .ctime = i->ctime, .type = i->type, .nlink = i->nlink, .dev = i->fs->dev,
                        .mode = i->own.mode, .uid = i->own.uid, .gid = i->own.gid};
}

/* All changes of the size go through here, because programs may have the file in their memory. */
static int resize(struct inode *i, u64 size) {
    u64 old = i->size;
    if (size < old) filemap_hide_locked(i, size); else filemap_grow_locked(i, old);
    int e = i->fs->ops->truncate(i, size);
    if (!e && size < old) filemap_cut_locked(i, size);
    return e;
}

/* ---- open files ---- */
struct file *file_new(u32 type, u32 flags, const struct file_ops *ops, void *priv) {
    struct file *f = kzalloc(sizeof *f);
    if (f) { f->refs = 1; f->type = type; f->flags = flags; f->ops = ops; f->priv = priv; }
    return f;
}
struct file *file_get(struct file *f) { f->refs++; return f; }
void file_put(struct file *f) {
    if (--f->refs) { if (f->type == FT_LOCAL && f->flying == f->refs) local_only_flying(); return; }
    if (f->ops && f->ops->release) f->ops->release(f);
    if (f->inode) {
        struct fs *fs = f->inode->fs;
        fs_lock(fs);
        inode_put(f->inode);
        fs_unlock(fs);
    }
    if (f->path) kfree(f->path);
    kfree(f);
}

int vfs_open(const char *given, u32 flags, struct file **out) {
    const char *rest, *name;
    char path[PATH_MAX];
    int e = real_path(path, given, (flags & O_ACCMODE) != O_RDONLY || flags & O_CREAT);
    if (e) return e;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *i = NULL;
    fs_lock(fs);
    e = walk(fs, rest, &i, NULL);
    bool made = false;
    if (!e && (flags & O_CREAT) && (flags & O_EXCL)) { inode_put(i); e = -EEXIST; }
    else if (e == -ENOENT && (flags & O_CREAT)) {
        struct inode *dir;
        e = walk(fs, rest, &dir, &name);
        if (!e) {
            struct owner o = new_owner(dir, 0644);
            e = !may(dir, S_IW | S_IX) ? -EACCES : fs->ops->create ? fs->ops->create(dir, name, FT_FILE, &o, &i) : -EROFS;
            made = !e;
            inode_put(dir);
        }
    }
    if (!e) {
        bool wr = (flags & O_ACCMODE) != O_RDONLY;
        u32 want = flags & O_EXEC_ ? S_IX : (flags & O_ACCMODE) == O_RDONLY ? S_IR : wr && (flags & O_ACCMODE) == O_WRONLY ? S_IW : S_IR | S_IW;
        if (i->type == FT_DIR && (wr || (flags & O_TRUNC))) e = -EISDIR;
        else if (!made && !may(i, want)) e = -EACCES;
        else if (i->type != FT_DIR && (flags & O_DIRECTORY)) e = -ENOTDIR;
        else if ((flags & O_TRUNC) && wr && i->type == FT_FILE && i->size) e = resize(i, 0);
        if (!e && wr && i->own.mode & S_SETUID && i->type == FT_FILE) { struct owner o = i->own; o.mode &= ~(u32)S_SETUID; e = fs->ops->chown(i, &o); } /* it is not the same program any more */
        struct file *f = e ? NULL : file_new(i->type, flags, i->type == FT_CHAR ? i->dev : NULL, i->priv);
        if (!e && !f) e = -ENOMEM;
        if (!e && i->type == FT_DIR) { if (!(f->path = kstrdup(given))) { kfree(f); e = -ENOMEM; } }
        if (e) inode_put(i);
        else { f->inode = i; *out = f; }
    }
    fs_unlock(fs);
    return e;
}

ssize_t file_read(struct file *f, void *buf, size_t n) {
    if ((f->flags & O_ACCMODE) == O_WRONLY) return -EBADF;
    if (f->ops) return f->ops->read ? f->ops->read(f, buf, n) : -EINVAL;
    if (f->type != FT_FILE) return -EISDIR;
    struct fs *fs = f->inode->fs;
    fs_lock(fs);
    ssize_t r = fs->gone ? -EIO : fs->ops->read(f->inode, buf, n, f->pos);
    if (r > 0) { filemap_read_locked(f->inode, buf, (size_t)r, f->pos); f->pos += (u64)r; }
    fs_unlock(fs);
    return r;
}
ssize_t file_write(struct file *f, const void *buf, size_t n) {
    if ((f->flags & O_ACCMODE) == O_RDONLY) return -EBADF;
    if (f->ops) return f->ops->write ? f->ops->write(f, buf, n) : -EINVAL;
    if (f->type != FT_FILE) return -EISDIR;
    struct fs *fs = f->inode->fs;
    fs_lock(fs);
    if (f->flags & O_APPEND) f->pos = f->inode->size;
    if (f->pos > f->inode->size) filemap_grow_locked(f->inode, f->inode->size);
    ssize_t r = fs->gone ? -EIO : fs->ops->write(f->inode, buf, n, f->pos);
    if (r > 0) { filemap_written_locked(f->inode, buf, (size_t)r, f->pos); f->pos += (u64)r; f->inode->mtime = realtime(); }
    fs_unlock(fs);
    return r;
}
i64 file_seek(struct file *f, i64 off, int whence) {
    bool sized = f->ops && f->ops->size;
    if (!sized && (!f->inode || (f->type != FT_FILE && f->type != FT_DIR))) return -ESPIPE;
    i64 base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (i64)f->pos : whence == SEEK_END ? (i64)(sized ? f->ops->size(f) : f->inode->size) : -1;
    if (base < 0 || base + off < 0) return -EINVAL;
    f->pos = (u64)(base + off);
    return (i64)f->pos;
}
int file_stat(struct file *f, struct stat *st) {
    if (f->inode) fill_stat(f->inode, st);
    else *st = (struct stat){.type = f->type};
    return 0;
}
int file_readdir(struct file *f, struct dirent *d) {
    if (f->type != FT_DIR) return -ENOTDIR;
    struct fs *fs = f->inode->fs;
    fs_lock(fs);
    int r = fs->gone ? -EIO : fs->ops->readdir(f->inode, &f->pos, d);
    fs_unlock(fs);
    return r;
}
int file_poll(struct file *f) { return f->ops && f->ops->poll ? f->ops->poll(f) : POLLIN | POLLOUT; }

/* ---- path operations ---- */
int vfs_stat(const char *given, struct stat *st) {
    const char *rest;
    char path[PATH_MAX];
    int e = real_path(path, given, false);
    if (e) return e;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *i;
    fs_lock(fs);
    e = walk(fs, rest, &i, NULL);
    if (!e) { fill_stat(i, st); inode_put(i); }
    fs_unlock(fs);
    return e;
}
int vfs_mkdir(const char *given) {
    const char *rest, *name;
    char path[PATH_MAX];
    int e = real_path(path, given, true);
    if (e) return e;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *dir, *i;
    fs_lock(fs);
    e = walk(fs, rest, &dir, &name);
    if (e == -EBUSY) e = -EEXIST;
    if (!e) {
        if (!fs->ops->lookup(dir, name, &i)) { inode_put(i); e = -EEXIST; }
        else if (!may(dir, S_IW | S_IX)) e = -EACCES;
        else {
            struct owner o = new_owner(dir, 0755);
            if (!(e = fs->ops->create ? fs->ops->create(dir, name, FT_DIR, &o, &i) : -EROFS)) inode_put(i);
        }
        inode_put(dir);
    }
    fs_unlock(fs);
    return e;
}
static int removable(struct inode *dir, const char *name, bool maybe) { /* maybe: it is fine when there is no such thing */
    struct inode *i;
    if (!may(dir, S_IW | S_IX)) return -EACCES;
    int e = dir->fs->ops->lookup(dir, name, &i);
    if (e) return e == -ENOENT && maybe ? 0 : e;
    if (!may_remove(dir, i)) e = -EPERM;
    inode_put(i);
    return e;
}
int vfs_unlink(const char *given, bool want_dir) {
    const char *rest, *name;
    char path[PATH_MAX];
    int e = real_path(path, given, true);
    if (e) return e;
    for (int m = 0; m < nmounts; m++) if (!strcmp(path, mounts[m].path)) return -EBUSY;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *dir;
    fs_lock(fs);
    e = walk(fs, rest, &dir, &name);
    if (!e) {
        if (!(e = removable(dir, name, false))) e = fs->ops->unlink ? fs->ops->unlink(dir, name, want_dir) : -EROFS;
        inode_put(dir);
    }
    fs_unlock(fs);
    return e;
}
int vfs_rename(const char *given, const char *given_to) {
    const char *r1, *r2, *n1, *n2;
    char *from = kmalloc(2 * PATH_MAX), *to = from + PATH_MAX;
    if (!from) return -ENOMEM;
    int e = real_path(from, given, true);
    if (!e) e = real_path(to, given_to, true);
    if (e) goto out;
    for (int m = 0; m < nmounts; m++) if (!strcmp(from, mounts[m].path) || !strcmp(to, mounts[m].path)) { e = -EBUSY; goto out; }
    struct fs *fs = fs_for(from, &r1);
    e = -ENOENT;
    if (!fs) goto out;
    e = -EXDEV;
    if (fs_for(to, &r2) != fs) goto out;
    size_t l = strlen(from);
    e = -EINVAL;
    if (!strncmp(from, to, l) && to[l] == '/') goto out; /* directory into itself */
    e = 0;
    if (!strcmp(from, to)) goto out;
    struct inode *d1, *d2;
    fs_lock(fs);
    e = walk(fs, r1, &d1, &n1);
    if (!e) {
        struct inode *s;
        char name[NAME_MAX + 1];
        strlcpy(name, n1, sizeof name);
        if (!(e = fs->ops->lookup(d1, name, &s))) { /* its path need not begin the same: some do not care about capital letters */
            if (s->type == FT_DIR) fs->moving = s->ino;
            e = walk(fs, r2, &d2, &n2);
            fs->moving = 0;
            inode_put(s);
        }
        if (!e) {
            if (!(e = removable(d1, n1, false)) && !(e = removable(d2, n2, true))) e = fs->ops->rename ? fs->ops->rename(d1, n1, d2, n2) : -EROFS;
            inode_put(d2);
        }
        inode_put(d1);
    }
    fs_unlock(fs);
out:
    kfree(from);
    return e;
}
int vfs_truncate(const char *given, u64 size) {
    const char *rest;
    char path[PATH_MAX];
    int e = real_path(path, given, true);
    if (e) return e;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *i;
    fs_lock(fs);
    e = walk(fs, rest, &i, NULL);
    if (!e) { e = i->type != FT_FILE ? -EISDIR : !may(i, S_IW) ? -EACCES : resize(i, size); inode_put(i); }
    fs_unlock(fs);
    return e;
}
int file_truncate(struct file *f, u64 size) {
    if ((f->flags & O_ACCMODE) == O_RDONLY || f->ops || f->type != FT_FILE) return -EINVAL;
    struct fs *fs = f->inode->fs;
    fs_lock(fs);
    int e = fs->gone ? -EIO : resize(f->inode, size);
    fs_unlock(fs);
    return e;
}
int vfs_statfs(const char *given, struct statfs *out) {
    const char *rest;
    char path[PATH_MAX];
    int e = real_path(path, given, false);
    if (e) return e;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    memset(out, 0, sizeof *out);
    strlcpy(out->type, fs->name, sizeof out->type);
    fs_lock(fs);
    e = fs->ops->statfs ? fs->ops->statfs(fs, out) : 0;
    fs_unlock(fs);
    return e;
}
int vfs_sync(void) {
    int r = 0;
    for (int i = 0; i < nmounts; i++) {
        struct fs *fs = mounts[i].fs;
        if (!fs->ops->sync) continue;
        fs_lock(fs);
        int e = filemap_sync_locked(fs), s = fs->ops->sync(fs);
        if (s) e = s;
        fs_unlock(fs);
        if (e) r = e;
    }
    return r;
}
/* Only the owner decides who may use a file, and only the system gives it to somebody else. */
static int change_owner(struct inode *i, u32 uid, u32 gid, u32 mode) {
    struct owner o = {uid == ~0u ? i->own.uid : uid, gid == ~0u ? i->own.gid : gid, mode == ~0u ? i->own.mode : mode & 07777};
    if (!is_system() && (i->own.uid != self()->cred.uid || o.uid != i->own.uid || (o.gid != i->own.gid && o.gid != self()->cred.gid) || o.mode & S_SETUID)) return -EPERM;
    if (!i->fs->ops->chown) return -EROFS;
    if (uid != ~0u && mode == ~0u) o.mode &= ~(u32)S_SETUID;
    int e = i->fs->ops->chown(i, &o);
    if (!e) i->own = o;
    return e;
}
#define LAST_TIME 253402300799ll /* the end of the year 9999 */
static int change_time(struct inode *i, i64 t, bool now) { /* whoever may write can say "now", only the owner another time */
    if (!is_system() && i->own.uid != self()->cred.uid && !(now && may(i, S_IW))) return now ? -EACCES : -EPERM;
    return i->fs->ops->utime ? i->fs->ops->utime(i, t) : -EROFS;
}
int vfs_chown(const char *given, u32 uid, u32 gid, u32 mode) {
    const char *rest;
    char path[PATH_MAX];
    int e = real_path(path, given, true);
    if (e) return e;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *i;
    fs_lock(fs);
    if (!(e = walk(fs, rest, &i, NULL))) {
        e = change_owner(i, uid, gid, mode);
        inode_put(i);
    }
    fs_unlock(fs);
    return e;
}
int vfs_utime(const char *given, i64 t, bool now) {
    const char *rest;
    char path[PATH_MAX];
    if (t < 0 || t > LAST_TIME) return -EINVAL;
    int e = real_path(path, given, true);
    if (e) return e;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *i;
    fs_lock(fs);
    if (!(e = walk(fs, rest, &i, NULL))) {
        e = change_time(i, t, now);
        inode_put(i);
    }
    fs_unlock(fs);
    return e;
}
/* The same for a file that is open, wherever its name is by now. */
static bool changeable(struct file *f) {
    char path[PATH_MAX];
    if (!f->inode || !f->inode->fs->ops) return false;
    if (!self()->confine[0]) return true;
    if (f->type != FT_DIR) return (f->flags & O_ACCMODE) != O_RDONLY; /* an application that got a file only for reading leaves it as it is */
    return !file_path(f, path) && !real_path(path, f->path, true); /* folders are never open for writing, so their place decides */
}
int file_chown(struct file *f, u32 uid, u32 gid, u32 mode) {
    if (!changeable(f)) return -EPERM;
    struct fs *fs = f->inode->fs;
    fs_lock(fs);
    int e = fs->gone ? -EIO : change_owner(f->inode, uid, gid, mode);
    fs_unlock(fs);
    return e;
}
int file_utime(struct file *f, i64 t, bool now) {
    if (t < 0 || t > LAST_TIME) return -EINVAL;
    if (!changeable(f)) return -EPERM;
    struct fs *fs = f->inode->fs;
    fs_lock(fs);
    int e = fs->gone ? -EIO : change_time(f->inode, t, now);
    fs_unlock(fs);
    return e;
}
int file_path(struct file *f, char out[PATH_MAX]) {
    struct stat st;
    if (!f->path) return -ENOTDIR;
    int e = vfs_stat(f->path, &st);
    if (e) return e;
    if (st.ino != f->inode->ino || st.dev != f->inode->fs->dev) return -ENOENT; /* another one has its place */
    strlcpy(out, f->path, PATH_MAX);
    return 0;
}
int vfs_program(const char *path, u8 **data, size_t *size, struct owner *own) {
    struct file *f;
    int e = vfs_open(path, O_RDONLY | O_EXEC_, &f);
    if (e) return e;
    if (f->type != FT_FILE) { file_put(f); return -EACCES; }
    *own = f->inode->own;
    size_t n = f->inode->size, got = 0;
    u8 *buf = kmalloc(n + 1);
    if (!buf) { file_put(f); return -ENOMEM; }
    while (got < n) {
        ssize_t r = file_read(f, buf + got, n - got);
        if (r <= 0) { if (r < 0) e = (int)r; break; }
        got += (size_t)r;
    }
    file_put(f);
    if (e) { kfree(buf); return e; }
    buf[got] = 0;
    *data = buf;
    *size = got;
    return 0;
}
