"""Drive Xevyron OS inside QEMU: serial console, QMP input and screenshots. Used by run.py and test.py."""
import itertools, json, os, re, shutil, socket, subprocess, sys, threading, time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import build
OUT = build.OUT

def free_port():
    s = socket.socket(); s.bind(('127.0.0.1', 0)); p = s.getsockname()[1]; s.close(); return p

def firmware():
    q = build.tool('qemu-system-x86_64'); share = os.path.join(os.path.dirname(q), 'share')
    if not os.path.isdir(share): share = os.path.join(os.path.dirname(q), '..', 'share', 'qemu')
    return q, os.path.join(share, 'edk2-x86_64-code.fd'), os.path.join(share, 'edk2-i386-vars.fd')

def fresh_vars():
    """A new UEFI variable store for one machine. The firmware appends about 4 KB per boot and after some 58 boots
    spends more than ten seconds compacting the store, which looks like a hang. Xevyron OS keeps nothing in it."""
    os.makedirs(OUT, exist_ok=True); p = os.path.join(OUT, 'uefi-vars-%d-%d.fd' % (os.getpid(), next(_serial)))
    shutil.copyfile(firmware()[2], p); return p

_serial = itertools.count()
_accel = None
def default_accel():
    """Hardware virtualisation when this machine offers it, emulation otherwise. XEV_ACCEL overrides."""
    global _accel
    if not _accel:
        _accel = os.environ.get('XEV_ACCEL')
    if not _accel:
        p = subprocess.Popen([build.tool('qemu-system-x86_64'), '-accel', 'whpx', '-machine', 'q35', '-display', 'none', '-S', '-nodefaults'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try: p.wait(1.0); _accel = 'tcg'
        except subprocess.TimeoutExpired: p.kill(); _accel = 'whpx'
    return _accel

def machine_args(mem=512, accel=None, cpu=None, machine='q35', volatile=False, rtc='utc', smp=2):
    """A computer with UEFI and a screen, but without disks, network and pointer.
    volatile: test machines. Flushes are not passed on to the host disk; the order of writes is unchanged."""
    q, code, _ = firmware(); varsf = fresh_vars(); accel = accel or default_accel(); cpu = cpu or 'max'
    if accel == 'whpx': cpu += ',vmx=off'
    return [q, '-machine', machine, '-accel', accel, '-cpu', cpu, '-smp', str(smp), '-m', str(mem), '-drive', 'if=pflash,format=raw,readonly=on,file=' + code,
            '-drive', 'if=pflash,format=raw,file=' + varsf + (',cache=unsafe' if volatile else ''), '-vga', 'std', '-rtc', 'base=' + rtc]

def base_args(image, mem=512, snapshot=False, accel=None, hostfwd=None, cpu=None, tablet=True, volatile=False, net='e1000e', wire=None, smp=2):
    """wire: the port of a program on this computer that plays the network; otherwise QEMU does."""
    fwd = ''.join(',hostfwd=tcp:127.0.0.1:%d-:%d' % p for p in (hostfwd or []))
    return machine_args(mem, accel, cpu, volatile=volatile, smp=smp) + [
            '-drive', 'if=none,id=disk0,format=raw,file=' + image + (',snapshot=on' if snapshot else '') + (',cache=unsafe' if volatile else ''), '-device', 'ide-hd,drive=disk0,bus=ide.0',
            '-netdev', 'socket,id=net0,connect=127.0.0.1:%d' % wire if wire else 'user,id=net0' + fwd, '-device', net + ',netdev=net0'] + (['-device', 'virtio-tablet-pci'] if tablet else [])

def live_args(iso, how='cd', usb='qemu-xhci', mem=1024, **kw):
    """A computer that starts from a CD or a USB stick; what else is plugged in is up to the caller."""
    return machine_args(mem, **kw) + ['-device', usb + ',id=usb', '-drive', 'if=none,id=boot,readonly=on,format=raw,file=' + iso + (',media=cdrom' if how == 'cd' else ''),
            '-device', 'ide-cd,drive=boot,bus=ide.0,bootindex=0' if how == 'cd' else 'usb-storage,id=boot-stick,drive=boot,bus=usb.0,port=1,removable=on,bootindex=0']

def sound(backend):
    """Arguments for a sound card (Intel HD Audio); backend: a QEMU audio driver with its options."""
    return ['-audiodev', backend.replace(',', ',id=snd,', 1) if ',' in backend else backend + ',id=snd', '-device', 'ich9-intel-hda', '-device', 'hda-output,audiodev=snd']
def host_sound():
    """The first audio driver that works on this computer, or 'none'. QEMU greets on its control port when everything is set up, and ends at once otherwise."""
    for b in ('dsound', 'coreaudio', 'pipewire', 'pa', 'alsa', 'sdl'):
        with socket.create_server(('127.0.0.1', 0)) as s:
            p = subprocess.Popen([firmware()[0], '-M', 'none', '-display', 'none', '-audiodev', b + ',id=a', '-qmp', 'tcp:127.0.0.1:%d' % s.getsockname()[1]], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            s.settimeout(.1); ok = False
            for _ in range(50):
                if p.poll() is not None: break
                try: c = s.accept()[0]
                except TimeoutError: continue
                with c: c.settimeout(5); ok = bool(c.recv(1)); break
            p.kill(); p.wait()
        if ok: return b
    return 'none'

class VM:
    def __init__(self, image=None, snapshot=True, cmdline='', log=None, extra=(), limit=60, reboot=False, args=None, **kw):
        """args: a complete machine instead of the usual one with a disk image."""
        self.log = b''; self.pos = 0; self.logfile = log; self.told = 0; self.said = set(); self.news = []
        # The harness listens and QEMU connects, so no other process can take a port in between.
        ls = [socket.create_server(('127.0.0.1', 0)) for _ in range(2)]; sp, qp = (s.getsockname()[1] for s in ls)
        self.image = image or os.path.join(OUT, 'xevyron.img')
        a = list(args) if args else base_args(image or os.path.join(OUT, 'xevyron.img'), snapshot=snapshot, volatile=True, **kw)
        a += ['-display', 'none', '-serial', 'tcp:127.0.0.1:%d' % sp, '-qmp', 'tcp:127.0.0.1:%d' % qp, *([] if reboot else ['-no-reboot'])] + list(extra)
        self.fwlog = os.path.join(OUT, 'firmware-%d-%d.log' % (os.getpid(), next(_serial))); a += ['-debugcon', 'file:' + self.fwlog, '-global', 'isa-debugcon.iobase=0x402']
        if cmdline: a += ['-fw_cfg', 'name=opt/xevyron/cmdline,string=' + cmdline.replace(',', ',,')]
        self.tmpvars = next(x.split('file=')[1].split(',')[0] for x in a if 'uefi-vars' in x)
        self.p = subprocess.Popen(a, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.dog = threading.Timer(limit, self.p.kill); self.dog.daemon = True; self.dog.start()  # hard limit: a hung guest never hangs the caller
        self.ser, self.qs = [self._accept(s) for s in ls]; self.qs.settimeout(20); self.qf = self.qs.makefile('r')
        self.qf.readline(); self.qmp('qmp_capabilities'); self.mx = self.my = 0
    def _accept(self, s):
        s.settimeout(.2)
        with s:
            for _ in range(100):
                try: return s.accept()[0]
                except (socket.timeout, TimeoutError):
                    if self.p.poll() is not None: raise RuntimeError('qemu exited: ' + self.p.stdout.read().decode(errors='replace'))
        raise RuntimeError('qemu did not connect')
    def diagnose(self):
        """State of a guest that printed nothing: virtual CPU and the firmware's own log."""
        try: s = self.qmp('query-status')['status']; r = self.qmp('human-monitor-command', **{'command-line': 'info registers'}); s += ' ' + ' '.join(re.findall(r'(?:RIP|CR0|CR3)=\w+', r))
        except Exception as e: s = repr(e)
        try: f = open(self.fwlog, errors='replace').read()[-900:]
        except OSError: f = ''
        return 'no serial output; machine: %s; firmware log ends with:\n%s' % (s, f)
    def qmp(self, cmd, **args):
        try:
            self.qs.sendall((json.dumps({'execute': cmd, 'arguments': args}) + '\n').encode())
            while True:
                l = self.qf.readline()
                if not l: raise ConnectionError('closed')
                r = json.loads(l)
                if 'return' in r: return r['return']
                if 'error' in r: raise RuntimeError(r['error'])
        except ConnectionError: # the machine itself has ended: say why, it is no fault of the system in it
            try: code = self.p.wait(3); why = self.p.stdout.read().decode(errors='replace')[-900:]
            except subprocess.TimeoutExpired: code, why = 'still running', ''
            raise RuntimeError('qemu closed the control connection during %r, exit code %s: %s' % (cmd, code, why.strip() or 'no message')) from None
    NOTE = re.compile(rb'(\[ *\d+\.\d{6}\]) [^\n]*\n'); BOOT = re.compile(rb'BdsDxe: starting [^\n]*\n')
    def tidy(self):
        """The kernel uses the same serial line as the shell and says something at any moment. A message in the middle of a line that a program
        is writing is moved in front of that line. It is the kernel's when its time appears for the first time; later it comes from a program such as dmesg."""
        while m := self.NOTE.search(self.log, self.told):
            if self.BOOT.search(self.log, self.told, m.start()): self.said.clear() # the firmware starts it anew, and so do its times
            self.told = m.end()
            if m[1] in self.said: continue
            self.said.add(m[1]); self.news.append(m[0]); a = max(self.log.rfind(b'\n', 0, m.start()) + 1, self.pos)
            if a < m.start(): self.log = self.log[:a] + m[0] + self.log[a:m.start()] + self.log[m.end():]
        told = max(self.told, self.log.rfind(b'\n') + 1)
        if self.BOOT.search(self.log, self.told, told): self.said.clear()
        self.told = told
    def pump(self, t=.05):
        self.ser.settimeout(t)
        try:
            d = self.ser.recv(65536)
            if not d: time.sleep(.05); return False
            self.log += d; self.tidy()
            if self.logfile: self.logfile.write(d); self.logfile.flush()
            return True
        except (socket.timeout, TimeoutError): return False
        except OSError: time.sleep(.05); return False
    def expect(self, pat, timeout=60):
        """Wait for a regex in the serial output after the previous match."""
        end = time.time() + timeout; rx = re.compile(pat.encode() if isinstance(pat, str) else pat)
        while True:
            m = rx.search(self.log, self.pos)
            if m: self.pos = m.end(); return m
            if b'KERNEL PANIC' in self.log and pat != 'KERNEL PANIC':
                for _ in range(10): self.pump(.1)
                raise AssertionError('kernel panic:\n' + self.log[-3500:].decode(errors='replace'))
            if time.time() > end and not self.log: raise AssertionError(self.diagnose())
            if time.time() > end: raise AssertionError('timeout waiting for %r; last output:\n%s' % (pat, self.log[max(self.pos, len(self.log)-1500):].decode(errors='replace')))
            if not self.pump() and self.p.poll() is not None: raise AssertionError('qemu exited while waiting for %r' % pat)
    def drain(self, t=.3):
        end = time.time() + t
        while time.time() < end: self.pump(.05)
    def send(self, s): self.ser.sendall(s.encode())
    def shell_ready(self, timeout=40):
        """Wait until the serial shell of the current boot accepts input."""
        try: self.expect('for a list of commands', timeout)
        except AssertionError as e: raise AssertionError('%s\n%s\n%s' % (e, self.diagnose(), ' '.join(self.p.args))) if not re.search(rb'\[ *\d+\.\d+\]', self.log) else e
        self.expect(r'\$\x1b?\S* ', 10); self.ready = True
    ready = False
    def sh(self, cmd, timeout=15):
        """Run a command in the serial shell, return its output."""
        if not self.ready: self.pos = 0; self.shell_ready()
        self.n = getattr(self, 'n', 0) + 1; self.pos = len(self.log); self.news = []; tag = 'done%d' % self.n
        self.send(cmd + '; echo do""ne%d\n' % self.n)
        begin = self.pos; m = self.expect(tag + r'\r\n', 2 * timeout)
        e = re.search(rb'echo do""ne%d\r\n' % self.n, self.log[begin:m.start()]); start = begin + e.end() if e else begin # a program in the background may write into the echo of the command: then all of it counts as output
        out = self.log[start:m.start()] # a command sent before the prompt is echoed twice: by the terminal, then by the shell
        for s in self.news: out = out.replace(s, b'', 1) # what the kernel said meanwhile is no output of the command
        return out.split(b'echo do""ne%d\r\n' % self.n)[-1].decode(errors='replace').replace('\r\n', '\n')
    # --- input ---
    def key(self, *names, hold=.02):
        for n in names:
            ks = [{'type': 'qcode', 'data': k} for k in n.split('-')]
            self.qmp('input-send-event', events=[{'type': 'key', 'data': {'down': True, 'key': k}} for k in ks]); time.sleep(hold)
            self.qmp('input-send-event', events=[{'type': 'key', 'data': {'down': False, 'key': k}} for k in reversed(ks)]); time.sleep(hold)
    def hold(self, key, down=True): # for keys that stay pressed while something else happens
        self.qmp('input-send-event', events=[{'type': 'key', 'data': {'down': down, 'key': {'type': 'qcode', 'data': key}}}]); time.sleep(.03)
    MAP = {' ': 'spc', '\n': 'ret', '.': 'dot', ',': 'comma', '/': 'slash', '-': 'minus', '=': 'equal', ';': 'semicolon', "'": 'apostrophe', '[': 'bracket_left', ']': 'bracket_right', '\\': 'backslash', '`': 'grave_accent',
           '!': 'shift-1', '@': 'shift-2', '#': 'shift-3', '$': 'shift-4', '%': 'shift-5', '^': 'shift-6', '&': 'shift-7', '*': 'shift-8', '(': 'shift-9', ')': 'shift-0', '_': 'shift-minus', '+': 'shift-equal', ':': 'shift-semicolon', '"': 'shift-apostrophe', '<': 'shift-comma', '>': 'shift-dot', '?': 'shift-slash', '|': 'shift-backslash', '{': 'shift-bracket_left', '}': 'shift-bracket_right', '~': 'shift-grave_accent'}
    def type(self, text):
        for c in text: self.key(self.MAP.get(c) or ('shift-' + c.lower() if c.isupper() else c), hold=.012)
    size = (1440, 900)
    def rel(self, dx, dy):
        self.qmp('input-send-event', events=[{'type': 'rel', 'data': {'axis': 'x', 'value': dx}}, {'type': 'rel', 'data': {'axis': 'y', 'value': dy}}]); time.sleep(.02)
    # --- windows, as reported by the guest's own `windows` command ---
    def windows(self):
        r = []
        for m in re.finditer(r'^(\d+) pid=(\d+) (-?\d+),(-?\d+) (\d+)x(\d+) (.*?) "(.*)"$', self.sh('windows', 10), re.M):
            r.append(dict(zip(('id', 'pid', 'x', 'y', 'w', 'h'), map(int, m.groups()[:6])), state=m[7].split(), title=m[8]))
        return r
    def window(self, title, timeout=8):
        end = time.time() + timeout
        while True:
            for w in (ws := self.windows()):
                if title in w['title']: return w
            if time.time() > end: raise AssertionError('no window %r, open: %r' % (title, [w['title'] for w in ws]))
            time.sleep(.1)
    def still(self, title, timeout=8):
        """The window, as soon as what is on the screen has its final place and size."""
        end = time.time() + timeout
        while 'moving' in (w := self.window(title))['state'] and time.time() < end: time.sleep(.05)
        return w
    def gone(self, title, timeout=8):
        end = time.time() + timeout
        while any(title in w['title'] for w in self.windows()):
            if time.time() > end: return False
            time.sleep(.1)
        return True
    def move(self, x, y, pause=.03):
        self.qmp('input-send-event', events=[{'type': 'abs', 'data': {'axis': 'x', 'value': int((x+.5)*32768/self.size[0])}}, {'type': 'abs', 'data': {'axis': 'y', 'value': int((y+.5)*32768/self.size[1])}}]); time.sleep(pause)
    def wheel(self, up, n=1):
        for _ in range(n): self.button(True, 'wheel-up' if up else 'wheel-down'); self.button(False, 'wheel-up' if up else 'wheel-down')
    def button(self, down, b='left', pause=.03): self.qmp('input-send-event', events=[{'type': 'btn', 'data': {'down': down, 'button': b}}]); time.sleep(pause)
    last = (0, 0, 0)
    def click(self, x, y, b='left', n=1, gap=.03):
        if abs(x - self.last[0]) + abs(y - self.last[1]) < 12: time.sleep(max(0, self.last[2] + .5 - time.time())) # two clicks, not a double click
        self.move(x, y); self.last = x, y, time.time()
        for _ in range(n): self.button(True, b); self.button(False, b, gap)
    def drag(self, x0, y0, x1, y1, steps=8, pause=.03): # pause 0: a flick, which the guest gets all at once
        self.move(x0, y0); self.button(True, pause=pause)
        for i in range(1, steps+1): self.move(x0 + (x1-x0)*i//steps, y0 + (y1-y0)*i//steps, pause)
        self.button(False)
    # --- what is on the screen, as told by `windows -l`; clicks go to the place where a text really is ---
    def read(self, win=None, part=None):
        """-> [(x, y, w, h, text)]; win: None = active window, 0 = everything outside the windows, or an id.
        part: only bar, menu, dock, panel (Control Center, applications, calendar...), dialog, note, widget, desktop or buttons (of the active window)."""
        r = re.findall(r'^(-?\d+) (-?\d+) (\d+) (\d+) (.*)$', self.sh('windows -l' + (' 0' if part or win == 0 else '' if win is None else ' %d' % win), 10), re.M)
        r = [(int(a), int(b), int(c), int(d), t) for a, b, c, d, t in r]; out = []; on = not part
        for t in r:
            if t[4][0] == '=' and (part or win == 0):
                if part: on = t[4][1:] == part
            elif on: out.append(t)
        return out
    def texts(self, win=None, part=None): return [t[4] for t in self.read(win, part)]
    def find(self, text, win=None, part=None, timeout=5, nth=-1, where=lambda r: True):
        """Place of a text; a trailing * stands for anything. Waits until it is there; nth: which one, the last by default."""
        end = time.time() + timeout
        while True:
            all_ = self.read(win, part); hit = [r for r in all_ if (r[4].startswith(text[:-1]) if len(text) > 1 and text.endswith('*') else r[4] == text) and where(r)]
            if len(hit) > max(nth, 0): return hit[nth]
            if time.time() > end: raise AssertionError('%r is not on the screen; visible: %r' % (text, [r[4] for r in all_][-70:]))
            time.sleep(.05)
    def sees(self, text, win=None, part=None, timeout=5):
        try: return bool(self.find(text, win, part, timeout))
        except AssertionError: return False
    def unseen(self, text, win=None, part=None, timeout=5):
        """Wait until a text has disappeared."""
        end = time.time() + timeout
        while any(t == text for t in self.texts(win, part)):
            if time.time() > end: return False
            time.sleep(.05)
        return True
    def press(self, text, win=None, part=None, dx=0, dy=0, b='left', n=1, **kw):
        """Click the middle of a text, or a place dx, dy away from it."""
        r = self.find(text, win, part, **kw)
        for _ in range(12): # menus and dialogs glide into their place
            time.sleep(.04); o = r
            try: r = self.find(text, win, part, **{**kw, 'timeout': 0})
            except AssertionError: break
            if r[:2] == o[:2]: break
        self.click(r[0] + r[2]//2 + dx, r[1] + r[3]//2 + dy, b, n)
    def titles(self): return [t[4] for t in self.read(0, 'bar') if t[4][0] != ':' and t[0] < self.size[0] * 2 // 3]
    def menu(self, title, *entries):
        """Choose from the menu bar: menu('File', 'Save As…')"""
        self.press(title, part='bar', nth=0)
        for e in entries: self.press(e, part='menu')
    def context(self, *entries):
        """Choose from a menu that has just been opened."""
        for e in entries: self.press(e, part='menu')
    def dock(self, name, nth=-1, **kw):
        """Click an icon in the Dock, once the Dock has come to rest."""
        where = lambda r: r[3] >= 30 # the icon, not the name above it
        r = self.find(name, part='dock', where=where, nth=nth)
        for _ in range(20):
            time.sleep(.06); o, r = r, self.find(name, part='dock', where=where, nth=nth)
            if o == r: break
        self.click(r[0] + r[2]//2, r[1] + r[3]//2, **kw)
    def shot(self, path):
        path = os.path.abspath(path); self.qmp('screendump', filename=path, format='png'); return path
    def wait_exit(self, timeout=30):
        end = time.time() + timeout
        while self.p.poll() is None and time.time() < end: self.pump(.1)
        return self.p.poll() is not None
    def close(self):
        self.dog.cancel()
        try: self.p.kill(); self.p.wait(10)
        except Exception: pass
        for s in (self.ser, self.qs): s.close()
        for _ in range(20): # Windows may hold the file a moment longer than the process
            try:
                for f in (self.tmpvars, self.fwlog):
                    if f and os.path.exists(f): os.remove(f)
                break
            except OSError: time.sleep(.1)
    def __enter__(self): return self
    def __exit__(self, *a): self.close()
