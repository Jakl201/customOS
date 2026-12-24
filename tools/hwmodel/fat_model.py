"""Pulls out a stick after every single write: python tools/hwmodel/fat_model.py KIND SEED [STEPS] [CLUSTER]

fat.c is compiled for this computer and does random work on a volume in memory. Afterwards the work is played again, write by write, and
the volume is examined after each of them, as if the stick had been pulled out at this moment. What was cut off may be missing. But no
two files may share a cluster, and no cluster that belongs to a file may be marked as free: another system would give it to the next one."""
import ctypes, json, os, random, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from machine import library
import fatkit

SIZE = {'fat12': 7 << 20, 'fat16': 9 << 20, 'fat32': 34 << 20, 'exfat': 8 << 20}
SERIOUS = 'belongs to', 'circles', 'marked as free', 'does not exist'
def serious(f): return [w for w in f.wrong if any(x in w for x in SERIOUS)]

def play(kind, seed, steps=900, cluster=None, most=None, journal=160 << 20):
    """-> (how many writes there were, the first moments at which something was wrong, what the driver did wrong)"""
    rnd = random.Random('%s %d' % (kind, seed)); lib = ctypes.CDLL(library('fat', ('kernel/fs/fat.c',), around=('tools/hwmodel/kernel_fat.c',))); bugs = []; u64 = ctypes.c_uint64
    img = fatkit.Volume(kind, SIZE[kind], {'keep': b'k' * 90000}, 'STICK', cluster=cluster or {'fat12': 4096, 'fat16': 1024}.get(kind)).img; first = bytes(img); mem, log = ctypes.create_string_buffer(48 << 20), ctypes.create_string_buffer(journal); im = (ctypes.c_ubyte * len(img)).from_buffer(img)
    text = ctypes.CFUNCTYPE(None, ctypes.c_char_p); keep = [text(lambda t: None), text(lambda t: bugs.append(t.decode()))]; tab = (ctypes.c_void_p * 5)(None, None, None, *[ctypes.cast(k, ctypes.c_void_p).value for k in keep])
    u64.in_dll(lib, 'fat_pace').value = rnd.choice((20_000, 1_000_000, 5_000_000, 30_000_000)); ctypes.c_uint32.in_dll(lib, 'fat_most').value = most or rnd.choice((400_000, 400_000, 100_000, 900_000))
    lib.fat_start.argtypes = [ctypes.c_void_p, ctypes.c_void_p, u64, ctypes.c_void_p, u64, ctypes.c_void_p, u64]; e = lib.fat_start(tab, mem, len(mem), im, len(img) // 512, log, len(log))
    if not e: lib.fat_work.argtypes = [u64, ctypes.c_int]; e = lib.fat_work(seed, steps)
    if not e: e = lib.fat_sync()
    size, n = u64.in_dll(lib, 'fat_written').value, u64.in_dll(lib, 'fat_writes').value
    if e and size < journal - (1 << 20): bugs.append('the work ended with error %d' % e)
    now = bytearray(first); at = k = 0; wrong = []; data = memoryview(log).cast('B')
    while at < size:
        lba, count = struct.unpack_from('<II', data, at); at += 8; piece = data[at:at + count * 512]; at += count * 512; k += 1
        now[lba * 512:(lba + count) * 512] = piece
        w = serious(fatkit.Found(now))
        if w: wrong.append('after write %d of %d (sector %d, %d of them): %s' % (k, n, lba, count, '; '.join(w[:3])[:400]))
        if len(wrong) == 4: break
    if not e and not wrong:
        f = fatkit.Found(now)
        if f.wrong or not f.clean: wrong.append('at the end: %s, clean: %s' % (f.wrong[:3], f.clean))
    return n, wrong, bugs

if __name__ == '__main__':
    a = sys.argv[1:]; n, wrong, bugs = play(a[0], int(a[1]), *map(int, a[2:]))
    print('%s %s: %d writes' % (a[0], a[1], n), *(wrong + bugs), sep='\n  '); sys.exit(bool(wrong or bugs))
