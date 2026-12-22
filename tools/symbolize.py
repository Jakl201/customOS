"""Resolve kernel addresses from a backtrace: python tools/symbolize.py ffffffff80001234 ... (or paste a log on stdin)."""
import os, re, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import build
def resolve(addrs):
    r = subprocess.run([build.tool('llvm-symbolizer'), '--obj=' + build.OUT + '/kernel.elf', '-p', '-s'] + ['0x' + a for a in addrs], capture_output=True, text=True)
    return [x for x in r.stdout.split('\n') if x.strip()]
if __name__ == '__main__':
    a = sys.argv[1:] or re.findall(r'ffffffff8[0-9a-f]{7}', sys.stdin.read())
    print('\n'.join(resolve(a)))
