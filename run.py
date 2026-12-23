#!/usr/bin/env python3
"""Start Xevyron OS in a QEMU window. Your files on its disk are kept between runs.

  python run.py                   build what changed, then start
  python run.py --no-build        start the existing image
  python run.py --iso             start XevyronOS.iso, the live system, on a computer with nothing but a CD, a USB keyboard and a USB mouse
  python run.py --mem 1024        memory in MB (default 512, with --iso 2048)
  python run.py --cpus 2          processor cores (default 4)
  python run.py --no-sound        without a sound card
  python run.py --forward 8080:80 reach port 80 of Xevyron OS at 127.0.0.1:8080 of this computer
  python run.py --debug           stop before the first instruction and wait for LLDB (prints the command)
  python run.py -- ARGS           pass further arguments to QEMU
The kernel log of the last run is in serial.log in the build folder.
"""
import argparse, os, subprocess, sys

ROOT = os.path.dirname(os.path.abspath(__file__)); sys.path[:0] = [ROOT, os.path.join(ROOT, 'tools')]
import build, imagelock, mkimage, vm

def main():
    own, more = (sys.argv[1:sys.argv.index('--')], sys.argv[sys.argv.index('--') + 1:]) if '--' in sys.argv else (sys.argv[1:], [])
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--no-build', action='store_true'); p.add_argument('--no-sound', action='store_true'); p.add_argument('--debug', action='store_true')
    p.add_argument('--iso', action='store_true'); p.add_argument('--mem', type=int); p.add_argument('--cpus', type=int, default=min(4, os.cpu_count() or 1)); p.add_argument('--forward', action='append', default=[], metavar='HOST:GUEST'); p.add_argument('--display', default='gtk,show-tabs=off')
    a = p.parse_args(own); image = os.path.join(build.OUT, 'xevyron.img')
    if a.iso: image = build.ISO; a.mem = a.mem or 2048
    if not a.no_build or not os.path.exists(image): subprocess.run([sys.executable, os.path.join(ROOT, 'build.py')] + ['--iso'] * a.iso, check=True)
    fwd = [tuple(map(int, f.split(':'))) for f in a.forward]
    with imagelock.ImageLock(image, 'start'):
        if a.iso: args = vm.live_args(image, mem=a.mem, smp=a.cpus, machine='q35,i8042=off', rtc='utc' if mkimage.host_clock() == 'utc' else 'localtime', accel='tcg' if a.debug else None) + ['-device', 'usb-kbd,bus=usb.0', '-device', 'usb-tablet,bus=usb.0']
        else: args = vm.base_args(image, mem=a.mem or 512, smp=a.cpus, hostfwd=fwd, accel='tcg' if a.debug else None)
        varsf = next(x.split('file=')[1] for x in args if 'uefi-vars' in x)
        if not a.no_sound: args += vm.sound(vm.host_sound())
        args += ['-name', 'Xevyron OS', '-display', a.display, '-serial', 'file:' + os.path.join(build.OUT, 'serial.log')] + (['-s', '-S'] if a.debug else []) + more
        print('Xevyron OS starts in its own window (%s). Ctrl+Alt+G releases the keyboard and mouse.' % args[args.index('-accel') + 1])
        if a.debug:
            script = os.path.join(build.OUT, 'debug.lldb').replace('\\', '/')
            with open(script, 'w') as f: f.write('target create %s\ngdb-remote 127.0.0.1:1234\nbreakpoint set -H -n kmain\ncontinue\n' % os.path.join(build.OUT, 'kernel.elf').replace('\\', '/'))
            print('In another terminal: lldb -s "%s"' % script)
        try: return subprocess.run(args).returncode
        except KeyboardInterrupt: return 0
        finally: os.path.exists(varsf) and os.remove(varsf)

if __name__ == '__main__': sys.exit(main())
