"""What happens to the USB driver in the model: python tools/hwmodel/usb_scenes.py NAME prints one line of JSON for each check."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from usb_model import *

A, B, C, X, SHIFT, CAPS, CTRL, VOLUP, MUTE = 0x1E, 0x30, 0x2E, 0x2D, 0x2A, 0x3A, 0x1D, 0x73, 0x71
def num(m, name): return m.number(name)
def said(m, text): return m.said(text)
def keys(mod=0, *k): return bytes([mod, 0, *k] + [0] * (6 - len(k)))
def move(buttons=0, dx=0, dy=0, wheel=0, pan=0): return struct.pack('<Bhhbb', buttons, dx, dy, wheel, pan)
def took(m, what, want): # what has arrived since the last time
    def f(): got, m.inputs[:] = list(m.inputs), []; eq(what, got, want)
    return f

@scene()
def computer(m):
    """Sockets and devices as in a real desktop computer: a hub that translates for a slow keyboard, two mice, a radio, a fast stick."""
    k, h, g, e = keyboard(), hub(4), gaming_mouse(), mouse(); h.ports[4].dev = k; base = {}
    stick = Dev('camera', SUPER, (0, 0x1009, 9), config((14, 1, 0, None, [(0x81, 2, 1024, 0, 7)]))[0])
    m.connect(20, stick)
    def plug_all(): base.update(pages=num(m, 'shim_pages'), heap=num(m, 'shim_heap')); m.connect(9, g); m.connect(10, e); m.connect(11, h); m.connect(14, radio())
    def found():
        for t in ('port 9: 1003:0003, full speed, mouse', 'port 10: 1002:0002, low speed, mouse', 'port 11: 1005:0005, high speed, hub with 4 ports', 'port 11.4: 1001:0001, low speed, keyboard', 'port 14: 1004:0004, full speed, no driver'): ok('found: ' + t, said(m, t), m.lines)
        eq('one keyboard and two mice are counted', (num(m, 'shim_keyboards'), num(m, 'shim_mice')), (1, 2)); eq('the lights are set at the start: num lock', k.leds, b'\1')
        eq('each device uses its own reports, not the simple ones', (k.protocol, e.protocol, g.protocol), ({0: 1}, {0: 1}, {})); m.inputs.clear()
    t = do(m, 1 * S, 1.6 * S, plug_all, found)
    t = do(m, t, 30 * MS,
        lambda: m.send(k, 0x81, keys(2, 4)), took(m, 'shift and a in one report: shift comes first', [(SHIFT, 1), (A, 1)]), lambda: m.send(k, 0x81, keys(2, 4, 5)), lambda: m.send(k, 0x81, keys(0, 5)), took(m, 'more keys and releases', [(B, 1), (A, 0), (SHIFT, 0)]),
        lambda: m.send(k, 0x81, keys(0, 1, 1, 1, 1, 1, 1)), took(m, 'too many keys at once: nothing changes', []), lambda: m.send(k, 0x81, keys()), took(m, 'all keys released', [(B, 0)]),
        lambda: m.send(g, 0x85, b'\1' + move(1, -5, 300, 1)), took(m, 'a mouse with numbered reports', [(-5, 300, 1, 1, 0, 0, 0)]), lambda: m.send(e, 0x81, move(2, 32767, -32767, -1)), took(m, 'a second mouse: the buttons of both count', [(32767, -32767, -1, 3, 0, 0, 0)]),
        lambda: m.send(g, 0x85, b'\1' + move(0)), lambda: m.send(e, 0x81, move(0)), took(m, 'buttons released', [(0, 0, 0, 2, 0, 0, 0), (0, 0, 0, 0, 0, 0, 0)]), lambda: m.send(e, 0x81, move(0)), took(m, 'a report without news is no event', []),
        lambda: m.send(g, 0x85, b'\2' + move(0, 9, 9)), took(m, 'a report with an unknown number is left alone', []), lambda: m.send(g, 0x81, bytes(64)),
        lambda: m.send(k, 0x81, keys(0, 0x39)), lambda: m.send(k, 0x81, keys()), lambda: eq('the light of caps lock goes on', k.leds, b'\3'), lambda: m.send(k, 0x81, keys(0, 0x39)), lambda: m.send(k, 0x81, keys()), lambda: eq('and off', k.leds, b'\1'), took(m, 'caps lock', [(CAPS, 1), (CAPS, 0)] * 2))
    t = do(m, t, 5 * MS, *[lambda: m.send(g, 0x85, b'\1' + move(0, 1, 1, 1))] * 4, m.inputs.clear, lambda: m.send(g, 0x85, b'\1' + move(0, 2, 2)[:5]), took(m, 'a short report: nothing is left of the one before', [(2, 2, 0, 0, 0, 0, 0)]))
    for i in range(700): m.at(t + i * 4.2 * MS, m.send, g, 0x85, b'\1' + move(0, 1, -1)) # more than two rounds through its ring
    t = do(m, t + 3000 * MS, 50 * MS, lambda: eq('700 fast movements arrive one by one', (len(m.inputs), sum(i[0] for i in m.inputs)), (700, 700)), m.inputs.clear)
    t = do(m, t, 600 * MS, lambda: m.send(k, 0x81, keys(1, 6)), lambda: m.pull(h, 4), took(m, 'keyboard pulled out: its keys are let go', [(CTRL, 1), (C, 1), (C, 0), (CTRL, 0)]), lambda: m.plug(h, 2, k), lambda: ok('and plugged into another port', said(m, 'port 11.2: 1001:0001'), m.lines[-3:]),
        lambda: m.send(k, 0x81, keys(0, 4)), took(m, 'it works there', [(A, 1)]), lambda: [m.send(g, 0x85, b'\1' + move(4)), m.disconnect(11)], took(m, 'the whole hub pulled out', [(A, 0), (0, 0, 0, 4, 0, 0, 0)]),
        lambda: [m.disconnect(p) for p in (9, 10, 14)], took(m, 'the button of a mouse is let go too', [(0, 0, 0, 0, 0, 0, 0)]),
        lambda: eq('no memory is lost', (num(m, 'shim_pages'), num(m, 'shim_heap')), (base['pages'], base['heap'])), lambda: eq('nothing is left to work with', (num(m, 'shim_keyboards'), num(m, 'shim_mice')), (0, 0)),
        lambda: m.connect(11, h), lambda: None, lambda: None, lambda: m.send(k, 0x81, keys(0, 5)), took(m, 'hub and keyboard plugged in again', [(B, 1)]))
    return t

@scene(stubborn=True, power=False)
def stubborn(m):
    """Firmware that does not let go, ports without power, and devices that are less well made."""
    a = keyboard('mute', FULL, 0x2001, mute=True); b = keyboard('without words', LOW, 0x2002, no_text=True, no_idle=True, no_protocol=True); c = mouse('ask first', FULL, 0x2003, mps=8, ask_first=True)
    d = keyboard('packets of 32', FULL, 0x2004, mps0=32); e = mouse('without words', LOW, 0x2005, mps=8, no_text=True); f = keyboard('deaf', LOW, 0x2006, deaf=True); g = keyboard('flaky', LOW, 0x2007, flaky=9)
    for p, x in enumerate((a, b, c, d, e, f, g), 1): m.connect(p, x)
    def found():
        ok('the firmware is told that the controller is taken', said(m, 'does not let go'), m.lines); eq('ports are switched on', all(m.portsc[p] >> 9 & 1 for p in range(1, 17)), True)
        for t in ('port 2: 2002:0001, low speed, keyboard', 'port 3: 2003:0002, full speed, mouse', 'port 4: 2004:0001, full speed, keyboard', 'port 5: 2005:0002, low speed, mouse', 'port 7: 2007:0001, low speed, keyboard', 'port 1 does not answer', 'port 6 does not answer'): ok('found: ' + t, said(m, t), m.lines)
        first = {t: next((w for w, l in m.lines if t in l), 99) for t in ('2002:', '2004:', '2005:')}; ok('devices that do not answer hold the others up for less than three seconds', max(first.values()) < 3.5, first)
        eq('simple reports for those that do not describe their own', (b.protocol, e.protocol), ({0: 0}, {0: 0})); m.inputs.clear()
    t = do(m, 22 * S, 50 * MS, found, lambda: m.send(b, 0x81, keys(0, 4)), lambda: m.send(e, 0x81, b'\1\xfb\7'), took(m, 'simple keyboard and mouse reports', [(A, 1), (-5, 7, 0, 1, 0, 0, 0)]), lambda: m.send(d, 0x81, keys(0, 5)), lambda: m.send(c, 0x81, move(1, 2, 3)), took(m, 'the others', [(B, 1), (2, 3, 0, 1, 0, 0, 0)]))
    return t

@scene(usb2=2, usb3=2, pads=1)
def hubs(m):
    """Hubs behind hubs, and errors on the way."""
    outer, inner, slow = hub(4), hub(4, FULL), hub(7, multi=False); k, e, n = keyboard(), mouse('mouse', FULL, 0x1002, MOUSE, 8), keyboard('fast keyboard', HIGH, 0x3001)
    outer.ports[3].dev = inner; inner.ports[2].dev = k; inner.ports[1].dev = e; outer.ports[1].dev = slow; slow.ports[7].dev = n
    chain = [hub(2) for _ in range(6)]; last = mouse('too far away', LOW, 0x3002)
    for i in range(5): chain[i].ports[1].dev = chain[i + 1]
    chain[4].ports[2].dev = far = mouse('at the end', LOW, 0x3003); chain[5].ports[1].dev = last
    m.connect(1, outer); m.connect(2, chain[0])
    def found():
        for t in ('port 1.3: 1005:0005, full speed, hub', 'port 1.3.2: 1001:0001, low speed, keyboard', 'port 1.3.1: 1002:0002, full speed, mouse', 'port 1.1.7: 3001:0001, high speed, keyboard', 'port 2.1.1.1.1: 1005:0005, high speed, hub', 'port 2.1.1.1.1.2: 3003:0002, low speed, mouse', 'port 2.1.1.1.1.1: 1005:0005, high speed, hub'): ok('found: ' + t, said(m, t), m.lines)
        ok('a device behind a sixth hub is out of reach', not said(m, '3002:') and said(m, 'does not answer'), m.lines[-3:]); m.inputs.clear()
    def fail(d, n, **q): d.eps[0x81].errors = n; d.q.update(q); m.wake(d)
    t = do(m, 6 * S, 100 * MS, found, lambda: m.send(k, 0x81, keys(0, 4)), lambda: m.send(far, 0x81, move(0, 1, 1)), took(m, 'reports through several hubs', [(A, 1), (1, 1, 0, 0, 0, 0, 0)]),
        lambda: fail(k, 1), lambda: m.send(k, 0x81, keys()), lambda: None, took(m, 'after an error nothing is lost', [(A, 0)]), lambda: m.send(e, 0x81, move(1)), lambda: fail(e, 2, stall=True), lambda: m.send(e, 0x81, move(0, 3)), lambda: None, lambda: None, took(m, 'the same after two refusals', [(0, 0, 0, 1, 0, 0, 0), (3, 0, 0, 0, 0, 0, 0)]),
        lambda: outer.q.update(hub_change=3) or m.wake(outer), lambda: None, lambda: None, lambda: None, lambda: eq('the hub is asked about itself', outer.q['hub_change'], 0), lambda: m.send(k, 0x81, keys(0, 5)), took(m, 'one more key', [(B, 1)]), lambda: fail(k, 40))
    t = do(m, t + 5 * S, 300 * MS, lambda: ok('too many errors: the device is started again', said(m, 'port 1.3.2: too many errors') and sum('port 1.3.2: 1001' in l for _, l in m.lines) == 2, m.lines[-4:]), took(m, 'and its key let go', [(B, 0)]), lambda: k.eps[0x81].clear(), lambda: m.disconnect(1), lambda: m.connect(1, outer))
    t = do(m, t + 3 * S, 100 * MS, m.inputs.clear, lambda: m.send(n, 0x81, keys(0, 6)), took(m, 'after plugging the hubs in again', [(C, 1)]))
    return do(m, t, 2 * S, lambda: m.overcurrent(outer, 1), lambda: ok('a port that the hub has switched off gets its power back', sum('port 1.1.7: 3001' in l for _, l in m.lines) == 3, m.lines[-5:]), lambda: m.send(n, 0x81, keys(0, 4)), took(m, 'and its keyboard works again', [(C, 0), (A, 1)]))

@scene()
def neighbours(m):
    """A device that does not take an address, and others behind the same hub."""
    h, f = hub(4), hub(4, FULL); a, b, c, d = keyboard('deaf', HIGH, 0x5001, deaf=True), keyboard('good', HIGH, 0x5002), keyboard('deaf and slow', LOW, 0x5003, deaf=True), mouse('good and slow', LOW, 0x5004)
    h.ports[1].dev, h.ports[2].dev, h.ports[3].dev, f.ports[1].dev, f.ports[2].dev = a, b, f, c, d; m.connect(3, h)
    return do(m, 9 * S, 40 * MS, lambda: ok('the good ones are found', said(m, 'port 3.2: 5002:') and said(m, 'port 3.3.2: 5004:'), m.lines), lambda: eq('the others are not', sum('does not answer' in l for _, l in m.lines), 2), m.inputs.clear, lambda: m.send(b, 0x81, keys(0, 4)), lambda: m.send(d, 0x81, move(1)), took(m, 'and they work', [(A, 1), (0, 0, 0, 1, 0, 0, 0)]),
        lambda: ok('translators are cleaned after a broken transfer', getattr(m, 'tt_clears', 0) == 0, m.tt_clears if hasattr(m, 'tt_clears') else ''))

@scene()
def slow(m):
    """A device that thinks for two seconds about every question."""
    k = keyboard('thinker', FULL, 0x6001, thinks=2000, mps0=64); m.connect(2, k)
    return do(m, 60 * S, 5 * S, lambda: ok('it is found', said(m, 'port 2: 6001:0001'), m.lines), m.inputs.clear, lambda: m.send(k, 0x81, keys(0, 4)), took(m, 'and works', [(A, 1)]))

@scene()
def off(m):
    """The computer is switched off or started again: afterwards the controller must not touch memory any more."""
    k = keyboard(); m.connect(5, k)
    def stop(): m.lib.shim_stop(); eq('the controller has been stopped and reset', (m.halted, m.cmd, bool(m.dcbaap)), (True, 0, False)); m.wrote = m.events; m.send(k, 0x81, keys(0, 4))
    return do(m, 2 * S, 1 * S, stop, lambda: eq('and stays that way', (m.halted, m.events), (True, m.wrote)))

@scene()
def garbage(m):
    """Descriptions that make no sense: anything may happen to such a device, but nothing to the rest."""
    import random
    r = random.Random(7); good = keyboard(); base = {}; t = 3 * S
    m.connect(1, good); m.at(t - 1, lambda: base.update(pages=num(m, 'shim_pages'), heap=num(m, 'shim_heap'), kinds=(num(m, 'shim_keyboards'), num(m, 'shim_mice'))))
    def spoil(b, n):
        b = bytearray(b)
        for _ in range(n):
            i = r.randrange(len(b)); k = r.randrange(4)
            if k == 0: b[i] = r.choice((0, 1, 0x7F, 0x80, 0xFF, r.randrange(256)))
            elif k == 1: b[i] ^= 1 << r.randrange(8)
            elif k == 2 and len(b) > 12: del b[i]
            else: b.insert(i, r.randrange(256))
        return bytes(b)
    h = bytes.fromhex; full = [ # one for each limit of the driver; the last number is what is found in the end
        ('usages', h('05010902a101') + h('0930') * 40 + h('0931 15812 57f 7508 9502 8106 c0'.replace(' ', '')), 2), ('ranges', h('05010906a101 0507 1500 2565 7508') + (h('1904 2927') * 30 + h('9501 8100')) * 3 + h('c0'), 1),
        ('depth', h('05010902a101') + h('a100') * 40 + h('0930 0931 1581 257f 7508 9502 8106') + h('c0') * 60, 2), ('saved', h('05010902a101') + h('a4') * 9 + h('0930 0931 1581 257f 7508 9502 8106') + h('b4') * 20 + h('c0'), 2),
        ('no bits', h('05010902a101 0930 7500 9501 8106 0931 9500 7508 8106 0509 1901 2903 7501 9503 8102 c0'), 0), ('many reports', h('05010902a101') + b''.join(h('85%02x 0930 0931 1581 257f 7508 9502 8106' % i) for i in range(1, 60)) + h('c0'), 2),
        ('long lights', h('05010906a101 0507 19e0 29e7 1500 2501 7501 9508 8102 0508 7508 9550 9101 1901 2905 7501 9508 9102 c0'), 1), ('32 bits', h('05010902a101 0930 0931 1700000080 27ffffff7f 7520 9502 8106 0938 7521 9501 8106 c0'), 2), ('huge', h('05010902a101 0930 751f 97ffffff7f 8106 c0'), 0), ('cut off', KEYBOARD[:-3] + b'\x97\1', 1), ('long item', h('05010902a101 fe05ff 0102030405 0930 0931 1581 257f 7508 9502 8106 fef0'), 2)]
    names = {0: 'no driver', 1: 'keyboard', 2: 'mouse'}
    for i, (what, text, kind) in enumerate(full):
        d = Dev(what, FULL, (0, 0x6100 + i, 1), *config((3, 0, 0, text, [(0x81, 3, 64, 1)])), mps0=64); m.at(t, m.connect, 2, d)
        for k in range(8): m.at(t + 700 * MS + k * 3 * MS, m.send, d, 0x81, bytes(r.randrange(256) for _ in range(r.choice((1, 3, 20, 64)))))
        m.at(t + 790 * MS, lambda i=i, what=what, kind=kind: ok('found: ' + what, said(m, '%04x:0001, full speed, %s' % (0x6100 + i, names[kind])), m.lines[-2:])); m.at(t + 800 * MS, m.disconnect, 2); t += 1.2 * S
    many = Dev('twelve interfaces', FULL, (0, 0x6200, 1), *config(*[(3, 1, 1, KEYBOARD, [(0x81 + i, 3, 8, 8)]) for i in range(12)]), mps0=64); m.at(t, m.connect, 2, many); m.at(t + S, lambda: ok('found: twelve interfaces', said(m, '6200:0001, full speed, keyboard'), m.lines[-2:])); m.at(t + S, m.disconnect, 2); t += 1.5 * S
    for i in range(260):
        text = spoil(r.choice((KEYBOARD, MOUSE, MOUSE_ID, NKRO, TABLET, PACKED)), r.randrange(1, 9)) if i % 5 else bytes(r.randrange(256) for _ in range(r.randrange(1, 300)))
        d = Dev('odd', FULL, (0, 0x7000 + i, 1), *config((3, i & 1, 1 + (i >> 1 & 1), text, [(0x81, 3, r.choice((1, 8, 64)), 1)])), mps0=64); m.at(t, m.connect, 2, d)
        if i % 3 == 0: d.config = d.config[:2] + spoil(d.config, r.randrange(1, 6))[2:]; m.at(t, setattr, m, 'lenient', True)
        for k in range(12): m.at(t + 700 * MS + k * 3 * MS, m.send, d, 0x81, bytes(r.randrange(256) for _ in range(r.randrange(1, 65))))
        m.at(t + 800 * MS, m.disconnect, 2); t += 6 * S if i % 3 == 0 else 1.2 * S; m.at(t - 1, setattr, m, 'lenient', False)
    return do(m, t, 40 * MS, lambda: eq('nothing is lost or left over', (num(m, 'shim_pages'), num(m, 'shim_heap'), (num(m, 'shim_keyboards'), num(m, 'shim_mice'))), (base['pages'], base['heap'], base['kinds'])), lambda: ok('most of them were tried', sum(': 7' in l for _, l in m.lines) > 200, len(m.lines)),
        m.inputs.clear, lambda: m.send(good, 0x81, keys(0, 4)), lambda: ok('the good keyboard still works', m.inputs[-1:] == [(A, 1)], m.inputs))

@scene()
def remapping(m):
    """The firmware has left DMA and interrupt remapping on. Four units: everything on, nothing on, not there, one that does not obey."""
    unit = lambda at: struct.pack('<HHBBHQ', 0, 24, 0, 0, 0, at) + struct.pack('<BBHBBBB', 1, 8, 0, 0, 0, 2, 0)
    reserved = struct.pack('<HHHHQQ', 1, 24, 0, 0, 0x7A000000, 0x7A0FFFFF); body = unit(0xFED90000) + reserved + unit(0xFED91000) + unit(0xFED92000) + unit(0xFED93000)
    table = ctypes.create_string_buffer(b'DMAR' + struct.pack('<IBB', 48 + len(body), 1, 0) + b'MODEL MODEL   ' + bytes(12) + bytes([38, 5]) + bytes(10) + body)
    u = [Unit(m, 0xC7000000, 0x80000001), Unit(m, 0x44000000), Unit(m, 0xFFFFFFFF), Unit(m, 0x80000000, 0, 1 << 31)]; m.units = {0xFED90 + i: x for i, x in enumerate(u)}
    def check():
        m.lib.shim_remapping(table); eq('all of it is off, the rest as it was', (u[0].status, u[0].regions, u[0].writes), (0x45000000, 0, 3)); eq('what is off or missing is left alone', (u[1].writes, u[2].writes), (0, 0))
        eq('the log tells', [l for _, l in m.lines if 'dmar' in l], ['dmar: switched off: DMA remapping interrupt remapping protected memory', 'dmar: does not switch off: DMA remapping'])
    return do(m, 1 * S, 1 * S, check)

@scene(msi=False)
def silent(m):
    """No interrupts at all."""
    k, e = keyboard(), mouse(); m.connect(3, k); m.connect(4, e)
    t = do(m, 4 * S, 30 * MS, lambda: ok('found', said(m, 'keyboard') and said(m, 'mouse'), m.lines), m.inputs.clear, lambda: m.send(k, 0x81, keys(0, 4)), took(m, 'a key', [(A, 1)]), lambda: m.send(e, 0x81, move(0, 4, 5)), took(m, 'a movement', [(4, 5, 0, 0, 0, 0, 0)]), lambda: eq('interrupts', m.raises > 0 and num(m, 'shim_msi'), 0))
    return t

@scene()
def failure(m):
    """The controller breaks down and is started again; when that happens too often it is given up."""
    k, h = keyboard(), hub(4); h.ports[1].dev = k; m.connect(5, h); base = {}
    def hold(): base.update(pages=num(m, 'shim_pages'), heap=num(m, 'shim_heap')); m.inputs.clear(); m.send(k, 0x81, keys(0, 4))
    t = do(m, 2 * S, 1.5 * S, hold, m.error, took(m, 'the key is let go', [(A, 1), (A, 0)]), lambda: m.send(k, 0x81, keys(0, 5)), took(m, 'everything works again', [(B, 1)]), lambda: eq('no memory is lost', (num(m, 'shim_pages'), num(m, 'shim_heap')), (base['pages'], base['heap'])))
    for i in range(6): t = do(m, t, 1.5 * S, m.error)
    def gone(): m.dead = True
    t = do(m, t, 1.5 * S, lambda: ok('given up after too many failures', said(m, 'out of order') and num(m, 'shim_ended'), m.lines[-4:]), lambda: eq('and stopped', (m.halted, m.cmd & 1), (True, 0)))
    return t

@scene()
def vanished(m):
    """All registers read as ones, as after a controller has lost its power."""
    k = keyboard(); m.connect(5, k)
    def gone(): m.dead = True; m.interrupt()
    return do(m, 2 * S, 12 * S, lambda: (m.inputs.clear(), m.send(k, 0x81, keys(0, 4))), gone, lambda: ok('the driver notices and ends', said(m, 'out of order') and num(m, 'shim_ended'), m.lines[-4:]), took(m, 'the key is let go', [(A, 1), (A, 0)]))

@scene(pads=0, legacy=False)
def reports(m):
    """Descriptions of many kinds."""
    n, p, g, t_, both = Dev('all keys', FULL, (0, 0x4001, 1), *config((3, 0, 0, NKRO, [(0x81, 3, 32, 1)])), mps0=64), mouse('packed', FULL, 0x4002, PACKED, 8), Dev('game pad', FULL, (0, 0x4003, 3), *config((3, 0, 0, PAD, [(0x81, 3, 8, 10)]))), mouse('tablet', FULL, 0x4004, TABLET, 8), Dev('receiver', FULL, (0, 0x4005, 5), *config((3, 1, 1, KEYBOARD, [(0x81, 3, 8, 8)]), (3, 1, 2, MOUSE_ID, [(0x82, 3, 5, 2)])), mps0=16)
    broken = mouse('broken text', FULL, 0x4006, MOUSE[:30] + b'\x95', 8); endless = mouse('huge numbers', FULL, 0x4007, bytes.fromhex('05010902a101 0930 751f 97ffffff7f 8106 c0'), 8)
    for i, d in enumerate((n, p, g, t_, both, broken, endless), 1): m.connect(i, d)
    bits = lambda *u: bytes([1, 0]) + bytes(sum(1 << (x - 4 & 7) for x in u if x - 4 >> 3 == i) for i in range(15))
    def found():
        for t in ('4001:0001, full speed, keyboard', '4002:0002, full speed, mouse', '4003:0003, full speed, no driver', '4004:0002, full speed, mouse', '4005:0005, full speed, keyboard and mouse', '4006:0002, full speed, mouse', '4007:0002, full speed, mouse'): ok('found: ' + t, said(m, t), m.lines)
        eq('broken descriptions: the simple reports are used', (broken.protocol, endless.protocol), ({0: 0}, {0: 0})); m.inputs.clear()
    return do(m, 4 * S, 30 * MS, found, lambda: m.send(n, 0x81, bits(4, 5, 6, 0x1B, 0x28)), took(m, 'a keyboard with one bit for each key', [(0x1C, 1), (A, 1), (X, 1), (C, 1), (B, 1)]), lambda: m.send(n, 0x81, b'\1\2' + bits(4)[2:]), took(m, 'its modifiers', [(0x1C, 0), (X, 0), (C, 0), (B, 0), (SHIFT, 1)]),
        lambda: m.send(n, 0x81, b'\2\xe9\0'), took(m, 'louder, while the letter is still held', [(VOLUP, 1)]), lambda: m.send(n, 0x81, b'\2\0\0'), lambda: m.send(n, 0x81, bits()), took(m, 'both released', [(VOLUP, 0), (A, 0), (SHIFT, 0)]),
        lambda: m.send(p, 0x81, bytes([0xF9, 0xFE, 0x7F, 0x00, 0xFF])), took(m, 'axes of 12 bits', [(-2, 7, -1, 1, 0, 0, 0)]), lambda: m.send(t_, 0x81, struct.pack('<BHHb', 0, 0x4000, 0x7FFF, 0)), took(m, 'an absolute position', [(0, 0, 0, 1, 1, 0x4000, 0x7FFF)]),
        lambda: m.send(both, 0x81, keys(0, 4)), lambda: m.send(both, 0x82, b'\1' + move(2, 1, 1)), took(m, 'keyboard and mouse in one receiver, reports longer than a packet', [(A, 1), (1, 1, 0, 3, 0, 0, 0)]), lambda: m.send(g, 0x81, b'\1\2\3'), took(m, 'a game pad is no mouse', []))

@scene()
def bounce(m):
    """Plugs that bounce, devices that go away while they are being asked, and one that is changed for another."""
    k, h, e = keyboard(), hub(4), mouse(); base = {}
    m.at(2 * S - 1, lambda: base.update(pages=num(m, 'shim_pages'), heap=num(m, 'shim_heap'))); m.at(2 * S, m.connect, 7, k)
    for i in range(1, 6): m.at(2 * S + i * 40 * MS, m.disconnect, 7); m.at(2 * S + i * 40 * MS + 15 * MS, m.connect, 7, k)
    def later(): eq('a bouncing plug is one device, reset once', (sum('port 7: 1001' in l for _, l in m.lines), k.resets), (1, 1)); k.eps[0x81].clear(); m.disconnect(7); m.connect(7, e)
    m.at(4 * S, later); m.at(5 * S, lambda: ok('another device in its place', said(m, 'port 7: 1002:0002, low speed, mouse'), m.lines)); t = 6 * S
    h.ports[1].dev = k
    for i in range(24): # pulled out at any moment of the greeting
        d = (30 + i * 23) * MS; m.at(t, m.connect, 8, h); m.at(t + d, m.disconnect, 8); t += d + 900 * MS
    m.at(t, m.connect, 8, h); t += 2 * S
    return do(m, t, 40 * MS, lambda: ok('found in the end', m.lines[-1][1].endswith('port 8.1: 1001:0001, low speed, keyboard'), m.lines[-4:]), m.inputs.clear, lambda: m.send(k, 0x81, keys(0, 4)), took(m, 'and it works', [(A, 1)]), lambda: eq('nothing is counted twice', (num(m, 'shim_keyboards'), num(m, 'shim_mice')), (1, 1)), lambda: [m.disconnect(p) for p in (7, 8)], *[lambda: None] * 5, lambda: eq('no memory is lost', (num(m, 'shim_pages'), num(m, 'shim_heap')), (base['pages'], base['heap'])))

# ---------------------------------------------------------------- sticks
def reads(m, what, name, disk, lba, n, lun=0): return lambda: m.job('read', name, lba, n), lambda: eq(what, (m.result()[1], m.result(n)[2] == bytes(disk.luns[lun].data[lba * 512:(lba + n) * 512])), (0, True))
def writes(m, what, name, disk, lba, n, seed, lun=0):
    d = bytes((i * seed + (i >> 9)) & 255 for i in range(n * 512)); return lambda: m.job('write', name, lba, n, d), lambda: eq(what, (m.result()[1], bytes(disk.luns[lun].data[lba * 512:(lba + n) * 512]) == d), (0, True))
def fails(m, what, op, name, want, lba=0, n=8): return lambda: m.job(op, name, lba, n), lambda: eq(what, m.result()[1], want)
EIO, ENODEV, EROFS = -5, -19, -30

@scene()
def sticks(m):
    """Sticks of three speeds, a drive with blocks of 4 KB, one with more than two billion of them; used, ejected and pulled out."""
    a, b, c, d, e = Disk(), Disk('high', HIGH, no_luns=True, no_sync=True, serial=''), Disk('full', FULL), Disk('drive', luns=[Lun(block=4096, removable=False)]), Disk('large', blocks=(1 << 32) + 8192); base = {}
    m.at(S, lambda: base.update(pages=num(m, 'shim_pages'), heap=num(m, 'shim_heap')))
    for i, (p, x) in enumerate(((17, a), (1, b), (2, c), (18, d), (19, e))): m.at((2 + i) * S, m.connect, p, x)
    t = do(m, 8 * S, 700 * MS, lambda: ok('found', said(m, 'port 17: 1009:0009, super speed, storage') and said(m, 'port 1: 1009:0009, high speed, storage') and said(m, 'port 2: 1009:0009, full speed, storage'), m.lines), lambda: eq('as disks', [l for _, l in m.lines if l.startswith('disk')], ['disk: usb0 “ACME Model Stick” no. ABC123, 8192 sectors, blocks of 512', 'disk: usb1 “ACME Model Stick” no. , 8192 sectors, blocks of 512', 'disk: usb2 “ACME Model Stick” no. ABC123, 8192 sectors, blocks of 512', 'disk: usb3 “ACME Model Stick” no. ABC123, 8192 sectors, blocks of 4096', 'disk: usb4 “ACME Model Stick” no. ABC123, 4294975488 sectors, blocks of 512']),
        *[f for n, x in (('usb0', a), ('usb1', b), ('usb2', c), ('usb3', d)) for f in (*reads(m, n + ': read', n, x, 0, 8), *writes(m, n + ': write', n, x, 800, 400, 7), *reads(m, n + ': read again', n, x, 704, 600), *fails(m, n + ': flush', 'flush', n, 0))],
        lambda: m.job('read', 'usb4', (1 << 32) + 8, 128), lambda: eq('beyond two terabytes', (m.result()[1], m.result(128)[2] == bytes(e.luns[0].data[8 * 512:136 * 512]), e.ops[-1] in (0x88, 0)), (0, True, True)))
    for i in range(300): m.at(t + i * 20 * MS, m.job, 'read', 'usb0', i * 8, 128) # more than once round the ring
    t = do(m, t + 6500 * MS, 3 * S, lambda: eq('three hundred times in a row', m.result()[:2], (17 + 300, 0)), lambda: m.job('eject', 'usb0'), lambda: m.job('eject', 'usb1'), lambda: m.job('eject', 'usb3'), lambda: eq('ejected: stopped, and no disk any more', (a.luns[0].stopped, b.luns[0].stopped, d.luns[0].stopped, num(m, 'shim_disks')), (True, True, True, 2)), lambda: [m.disconnect(p) for p in (17, 1, 2, 18, 19)], lambda: eq('all gone', num(m, 'shim_disks'), 0))
    return do(m, t, 3 * S, lambda: eq('no memory is lost', (num(m, 'shim_pages'), num(m, 'shim_heap')), (base['pages'], base['heap'])), lambda: m.connect(17, a), lambda: a.luns[0].__setattr__('stopped', False), lambda: None, *reads(m, 'plugged in again', 'usb0', a, 16, 8))

@scene()
def grumpy(m):
    """Everything that sticks do and that virtual ones never do."""
    kinds = {'stall': 'refuses once', 'stall csw': 'refuses to say how it went', 'hang': 'does not answer for half a minute', 'dead': 'swallows a command', 'tag': 'answers something else', 'phase': 'has lost the thread', 'short': 'answers half'}; t = 1 * S; port = 0
    for speed in (SUPER, HIGH):
        for k, text in kinds.items():
            port += 1; p = 16 + port if speed == SUPER else port; x = Disk(k, speed, vid=0x1100 + port); what = '%s, %s speed: ' % (text, 'super' if speed == SUPER else 'high'); m.at(t, m.connect, p, x)
            def later(x=x, k=k): x.script[x.count + 1] = k # the next command that comes along; for the disk's own look or for a program, both have to do
            t = do(m, t + 2 * S, 90 * S if k == 'hang' else 3 * S, *reads(m, what + 'it works', 'usb0', x, 0, 64), later, *reads(m, what + 'reading goes on', 'usb0', x, 64, 256), later, *writes(m, what + 'writing goes on', 'usb0', x, 64, 256, 5), later, *fails(m, what + 'flushing', 'flush', 'usb0', 0), *reads(m, what + 'and all is well', 'usb0', x, 0, 512), lambda p=p: m.disconnect(p), lambda: None)
    return t

@scene()
def refusing(m):
    """Bad places, write protection, drives that need time to start, and one that never works."""
    a, b, c, d, e = Disk('bad place', bad=100), Disk('protected', luns=[Lun(ro=True)]), Disk('late', luns=[Lun(removable=False)]), Disk('odd blocks', luns=[Lun(block=2048)]), Disk('no answers', stalls=False, no_mode=True); c.luns[0].soon = 9 * S
    for i, x in enumerate((a, b, c, d, e)): m.at((1 + i) * S / 2, m.connect, 17 + i, x)
    t = do(m, 6 * S, 3 * S, lambda: ok('blocks of 2048 bytes', said(m, 'blocks of 2048 bytes, which is not supported') or said(m, 'of 2048 bytes'), m.lines), *fails(m, 'a bad place', 'read', 'usb0', EIO, 96), *reads(m, 'the places next to it', 'usb0', a, 104, 64), *fails(m, 'write protection', 'write', 'usb1', EROFS))
    return do(m, t, 3 * S, lambda: ok('a drive that needed time', sum(l.startswith('disk') for _, l in m.lines) == 4, m.lines), *reads(m, 'one that never refuses aloud', 'usb2', e, 0, 8), *reads(m, 'the late one', 'usb3', c, 0, 64), lambda: ok('write protection is seen', said(m, 'read-only'), m.lines))

@scene()
def cards(m):
    """A card reader with four slots: cards come and go."""
    x = Disk('reader', HIGH, luns=[Lun(seed=i) for i in range(4)])
    for l in x.luns[1:]: l.there = False
    def put(i, seed=None):
        if seed: x.luns[i] = Lun(seed=seed)
        x.luns[i].there = True; x.luns[i].sense = (6, 0x28, 0)
    def take(i): x.luns[i].there = False
    m.at(1 * S, m.connect, 3, x)
    return do(m, 4 * S, 5 * S, lambda: eq('one card', num(m, 'shim_disks'), 1), lambda: put(2), lambda: eq('two cards', num(m, 'shim_disks'), 2), *reads(m, 'the second one', 'usb1', x, 0, 64, 2), lambda: take(0), lambda: eq('one taken out', (num(m, 'shim_disks'), said(m, 'usb0 has been taken out')), (1, True)), *fails(m, 'it is not there any more', 'read', 'usb0', -2), lambda: put(2, 77), lambda: None, *reads(m, 'one changed for another', 'usb0', x, 0, 64, 2), lambda: m.job('eject', 'usb0'), lambda: eq('ejected', num(m, 'shim_disks'), 0), lambda: take(2), lambda: [setattr(x.luns[2], 'stopped', False), put(2)], lambda: None, *reads(m, 'and put in again', 'usb0', x, 8, 8, 2), lambda: m.disconnect(3), lambda: eq('the reader is gone', num(m, 'shim_disks'), 0))

@scene()
def pulled(m):
    """Sticks that are pulled out at any moment, also while they are being read and written."""
    base = {}; t = 2 * S; m.at(t - 1, lambda: base.update(pages=num(m, 'shim_pages'), heap=num(m, 'shim_heap')))
    for i in range(60):
        speed = SUPER if i % 2 else HIGH; x = Disk('pulled', speed); p = 20 if i % 2 else 4; d = int((5 + i * 13.37) * MS) if i < 30 else int(1500 * MS + (i - 30) * 0.31 * MS); m.at(t, m.connect, p, x)
        if i >= 30: m.at(t + 1500 * MS, m.job, 'write' if i % 3 else 'read', 'usb0', 0, 2000)
        m.at(t + d, m.disconnect, p); t += d + 2 * S
    return do(m, t, 2 * S, lambda: eq('no disk is left', num(m, 'shim_disks'), 0), lambda: eq('all programs have got their answer', m.result()[0], 30), lambda: eq('no memory is lost', (num(m, 'shim_pages'), num(m, 'shim_heap')), (base['pages'], base['heap'])), lambda: m.connect(4, Disk('last')) if 0 else m.connect(20, setattr(m, 'last', Disk('last')) or m.last), lambda: m.job('read', 'usb0', 0, 64), lambda: eq('the next one works', (m.result()[1], m.result(64)[2] == bytes(m.last.luns[0].data[:32768])), (0, True)))

@scene()
def fast(m):
    """The USB 3 side: links that hang, hubs, and a controller that breaks down in the middle of the work."""
    a, b, h, inner, c, d = Disk('inactive', stuck=6), Disk('compliance', stuck=10), hub3(4), hub3(2), Disk('behind hubs'), Disk('in a hub'); h.ports[2].dev = inner; inner.ports[1].dev = c; h.ports[4].dev = d
    m.connect(17, a); m.connect(18, b); m.at(2 * S, m.connect, 19, h)
    t = do(m, 9 * S, 2 * S, lambda: ok('links that hang are made anew', said(m, 'port 17: 1009') and said(m, 'port 18: 1009'), m.lines), lambda: ok('hubs of USB 3', said(m, 'port 19: 1006:0006, super speed, hub with 4 ports') and said(m, 'port 19.2.1: 1009') and said(m, 'port 19.4: 1009'), m.lines), lambda: eq('four disks', num(m, 'shim_disks'), 4), lambda: eq('each hub knows its place', (h.depth, inner.depth), (0, 1)))
    for i, n in enumerate(('usb0', 'usb1', 'usb2', 'usb3')): t = do(m, t, 2 * S, lambda n=n: m.job('read', n, 0, 128), lambda n=n: eq(n + ' can be read', m.result()[1], 0))
    m.at(t, m.job, 'write', 'usb2', 0, 2000, bytes(2000 * 512)); m.at(t + MS, m.error)
    t = do(m, t + 9 * S, 2 * S, lambda: ok('the program hears about it', m.result()[1] in (ENODEV, EIO), m.result()[:2]), lambda: eq('all of them are found again', num(m, 'shim_disks'), 4), lambda: m.job('read', 'usb3', 0, 128), lambda: eq('and work', m.result()[1], 0), lambda: m.pull(h, 2), lambda: eq('a hub pulled out with what is behind it', num(m, 'shim_disks'), 3), lambda: m.disconnect(19), lambda: eq('and the other one', num(m, 'shim_disks'), 2))
    return t

if __name__ == '__main__': main(Model)
