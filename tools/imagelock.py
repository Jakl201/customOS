"""Exclusive access to the disk image. QEMU does not lock raw images on Windows: two machines on one image, or a
rebuild under a running machine, would destroy the file system."""
import os, sys

class ImageLock:
    def __init__(self, image, what): self.path, self.what = image + '.lock', what
    def __enter__(self):
        self.f = open(self.path, 'a+')
        try:
            self.f.seek(0)
            if os.name == 'nt': import msvcrt; msvcrt.locking(self.f.fileno(), msvcrt.LK_NBLCK, 1)
            else: import fcntl; fcntl.flock(self.f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError: self.f.close(); sys.exit('error: cannot %s: Xevyron OS is running from this disk image (or a build is). Shut it down first.' % self.what)
        return self
    def __exit__(self, *a): self.f.close() # releases the lock
