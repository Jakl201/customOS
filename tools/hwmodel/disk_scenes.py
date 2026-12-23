"""What happens to the drivers for disks in the model: python tools/hwmodel/disk_scenes.py NAME prints one line of JSON for each check."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from disk_model import *

def disk(m, kind): return m.all(kind)[0]
def use(m, i, store, what='', rounds=1):
    """Write and read in all sizes, from memory that begins anywhere, here and there and at the very end."""
    per = store.block // 512; end = store.n * per; what = what and what + ': '
    sizes = [(per, 0), (2 * per, 512), (8, 0), (8, 512), (16, 0), (24, 2048), (40, 3584), (512, 0), (512, 512), (1024, 1536), (2048, 0)]
    for r in range(rounds):
        places = [end - n for n, _ in sizes[:3]] + [per * m.rng.randrange((end - 4096) // per) for _ in sizes[3:]]
        ok(what + 'everything can be written', all(m.put(i, l, n, o) == 0 for l, (n, o) in zip(places, sizes)))
        ok(what + 'and read again', all(m.right(i, store, max(0, l - per), min(n + 2 * per, end - max(0, l - per)), m.rng.choice((0, 512, 1024, 4 * m.rng.randrange(1024) if per == 1 else 2048))) for l, (n, _) in zip(places, sizes)))
    ok(what + 'the beginning of the drive', m.right(i, store, 0, 64)); eq(what + 'saving', m.flush(i), 0); ok(what + 'it is on the drive, and nothing else has changed', m.kept(i, store))
def quiet(m): return not [l for _, l in m.lines if 'answer' in l or 'fail' in l or 'error' in l]

# ---------------------------------------------------------------- NVMe
@drives('nvme', devices=lambda: [Nvme()])
@drives('nvme_4096_bytes', devices=lambda: [Nvme({1: (500_000, 12, 0)})])
@drives('nvme_short_commands', devices=lambda: [Nvme(longest=1)])
@drives('nvme_any_length', devices=lambda: [Nvme(longest=0)])
@drives('nvme_doorbells_apart', devices=lambda: [Nvme(stride=4, entries=64)])
@drives('nvme_msi', devices=lambda: [Nvme(msi='msi')])
@drives('nvme_msi32', devices=lambda: [Nvme(msi='msi32', cached=False)])
@drives('nvme_no_interrupts', devices=lambda: [Nvme(msi=None)])
@drives('nvme_no_vector', devices=lambda: [Nvme()], msi=False)
@drives('nvme_running', devices=lambda: [Nvme(state='running')])
@drives('nvme_starting', devices=lambda: [Nvme(state='starting', ready=2 * S)])
@drives('nvme_failed_before', devices=lambda: [Nvme(state='fatal')])
@drives('nvme_asleep', devices=lambda: [Nvme(asleep=True)])
@drives('nvme_asleep_remembers', devices=lambda: [Nvme(asleep=True, forgets=False)])
@drives('nvme_many_formats', devices=lambda: [Nvme(formats=19)])
@drives('nvme_17_formats', devices=lambda: [Nvme(formats=17)])
@drives('nvme_huge', devices=lambda: [Nvme({1: (20_000_000_000, 9, 0)})])
@drives('nvme_huge_4096_bytes', devices=lambda: [Nvme({1: (9_000_000_000, 12, 0)})])
@drives('nvme_behind_a_port', devices=lambda: [Port(Nvme(mps=1), at=(0x1B, 0), mps=1)])
def nvme(m):
    d = disk(m, Nvme); D = d.spaces[1]; ok('it is ready as soon as it can be', m.now < (3 if d.state != 'off' else 1) * d.ready_ns + d.stops + 100 * MS, m.now / MS); eq('nothing is left lying in memory', m.number('shim_heap'), 2 + len(m.all())); eq('the drive is found', m.drives(), [('nvme0', 'Model of an SSD', 'S0001', D.n * D.block // 512, D.block, 2)]); t = m.now; use(m, 0, D, rounds=2)
    eq('one start', d.starts, 1); ok('no more commands than needed', d.commands < 110 if d.longest > 4 or not d.longest else d.commands < 1200, d.commands); ok('without a complaint', quiet(m), m.lines); ok('it does not wait for longer than the drive', m.now - t < d.commands * (d.answer + 80 * US), (m.now - t) / MS)
    ok('interrupts are used', d.sent >= d.commands - 8 if d.msi and m.msi_on else not d.sent, (d.sent, d.commands))
    before = m.now; m.lib.shim_stop(0); eq('it is told that the power will go away', d.shst, 2); ok('and gets the time for it', m.now - before >= d.off); r, _ = m.move(0, 0, 8); ok('nothing is read after that', r < 0, r)
@drives(devices=lambda: [Nvme(model='A\x7f\x01~' + 'x' * 35 + '!', serial='1234567890 234567890')])
def nvme_names(m): eq('names are taken as they are, without control characters', m.drives()[0][1:3], ('A  ~' + 'x' * 35 + '!', '1234567890 234567890'))
@drives(devices=lambda: [Nvme(patience=40, ready=17 * S)])
def nvme_slow_start(m): d = disk(m, Nvme); eq('it gets the time that it asks for', len(m.drives()), 1); use(m, 0, d.spaces[1])
@drives(devices=lambda: [Nvme(patience=255, ready=200 * S, ready_said=500)])
def nvme_very_slow_start(m): d = disk(m, Nvme); eq('also when it needs more than the old field can say', len(m.drives()), 1); use(m, 0, d.spaces[1])
@drives(devices=lambda: [Nvme(off=20 * S, off_said=25_000_000)])
def nvme_slow_end(m): d = disk(m, Nvme); eq('writing', m.put(0, 80, 8), 0); m.lib.shim_stop(1); eq('it gets the time that it asks for', d.shst, 2); d.power_off(); ok('what was written is there', m.kept(0, d.spaces[1]))
@drives(devices=lambda: [Nvme(off=100 * S)])
def nvme_no_end(m): m.lib.shim_stop(0); ok('the computer is switched off all the same', 4 * S < m.now < 8 * S, m.now / S)
@drives(devices=lambda: [Nvme({1: (100_000, 9, 0), 3: (50_000, 12, 0), 4: (70_000, 9, 8), 5: (9_000, 9, 0)})])
def nvme_parts(m):
    d = disk(m, Nvme); eq('all parts that can be used are drives', [(x[0], x[3], x[4]) for x in m.drives()], [('nvme0', 100_000, 512), ('nvme0n3', 400_000, 4096), ('nvme0n5', 9_000, 512)]); ok('the other one is mentioned', m.said('part 4 is formatted')); use(m, 0, d.spaces[1], 'the first one'); use(m, 1, d.spaces[3], 'the second one'); use(m, 2, d.spaces[5], 'the last one')
@drives('nvme_large_pages', devices=lambda: [Nvme(page=2)])
@drives('nvme_pages_of_8_kb', devices=lambda: [Nvme(page=1)])
@drives('nvme_other_commands', devices=lambda: [Nvme(css=0x80)])
@drives('nvme_small_queues', devices=lambda: [Nvme(entries=16)])
@drives('nvme_nearly_enough', devices=lambda: [Nvme(entries=63)])
def nvme_refused(m): d = disk(m, Nvme); eq('no drive', m.drives(), []); ok('it says so', m.said('not supported'), m.lines); eq('it has not been touched', (d.starts, d.resets), (0, 0)); m.lib.shim_stop(0)
@drives('nvme_never_starts', devices=lambda: [mute('start')])
@drives('nvme_never_stops', devices=lambda: [mute('stop', state='running')])
@drives('nvme_breaks_at_the_start', devices=lambda: [mute('broken')])
def nvme_dead(m): d = disk(m, Nvme); eq('no drive', m.drives(), []); ok('it says so', m.said('does not s'), m.lines); ok('nobody waits for ever', m.now < (S if d.stubborn == 'broken' else 11 * S), m.now / S); eq('it does not use memory any more', d.cfg[4] >> 2 & 1, 0); m.lib.shim_stop(0); ok('nor at the end', m.now < 40 * S, m.now / S)
def mute(how, **k): d = Nvme(**k); d.stubborn = how; return d
@drives(devices=lambda: [Nvme()])
def nvme_errors(m):
    d = disk(m, Nvme); D = d.spaces[1]; t = d.trouble
    t.do('read', 1000, 2, 0x281); ok('a read that fails twice', m.right(0, D, 996, 8)); t.do('write', 2000, 1, 0x82); eq('a write that fails once', m.put(0, 1996, 8), 0)
    n = d.commands; t.do('read', 3000, 9, 0x4281); r, _ = m.move(0, 2996, 8); ok('a place that cannot be read is an error', r < 0, r); eq('and is not tried again if the drive says so', d.commands - n, 1); t.list.clear()
    n = d.commands; t.do('read', 3000, 9, 0x281); r, _ = m.move(0, 2996, 8); ok('or after three times', r < 0, r); eq('three', d.commands - n, 3); t.list.clear()
    t.do('write', 5000, 9, 0x4286); ok('a drive that refuses to write', m.put(0, 5000, 8) < 0); t.list.clear(); t.do('flush', None, 9, 0x4006); ok('saving can fail', m.flush(0) < 0); t.list.clear(); use(m, 0, D, 'afterwards'); eq('all with one start', d.starts, 1)
@drives(devices=lambda: [Nvme()])
def nvme_long_error(m):
    d = disk(m, Nvme); d.trouble.do('read', 5000, 9, 0x4281); r, got = m.move(0, 4000, 2048); ok('an error in the middle of a long read', r < 0, r); d.trouble.list.clear(); use(m, 0, d.spaces[1])
@drives('nvme_silent', devices=lambda: [Nvme()])
@drives('nvme_silent_no_interrupts', devices=lambda: [Nvme()], msi=False)
def nvme_silent(m):
    d = disk(m, Nvme); D = d.spaces[1]; t0 = m.now; d.trouble.do('read', 700, 1, 'silent'); ok('a read without an answer', m.right(0, D, 700, 200)); ok('takes half a minute', 29 * S < m.now - t0 < 32 * S, (m.now - t0) / S); eq('the controller has been started again', d.starts, 2); ok('it says so', m.said('no answer'))
    d.trouble.do('write', 900, 1, 'silent'); eq('a write without an answer', m.put(0, 896, 64), 0); use(m, 0, D, 'afterwards'); d.trouble.do('flush', None, 1, 'silent'); eq('saving without an answer', m.flush(0), 0); ok('it is on the drive', m.kept(0, D))
@drives(devices=lambda: [Nvme()])
def nvme_mute(m):
    d = disk(m, Nvme); use(m, 0, d.spaces[1]); d.trouble.do('read', None, 99, 'silent'); r, _ = m.move(0, 0, 8); ok('without any answer there is an error', r < 0, r); eq('after three attempts', d.starts, 4); ok('in finite time', m.now < 100 * S, m.now / S)
    d.trouble.list.clear(); use(m, 0, d.spaces[1], 'when it has come to its senses')
@drives('nvme_fatal', devices=lambda: [Nvme()])
@drives('nvme_fatal_no_interrupts', devices=lambda: [Nvme()], msi=False)
def nvme_fatal(m):
    d = disk(m, Nvme); D = d.spaces[1]; d.trouble.do('write', 400, 1, 'fatal'); eq('the controller fails in the middle of a write', m.put(0, 400, 16), 0); ok('it is started again', d.starts == 2 and m.said('no answer'), m.lines); use(m, 0, D, 'afterwards')
    d.trouble.do('write', 400, 1, 'fatal'); d.stubborn = 'broken'; ok('and when it stays broken', m.put(0, 400, 16) < 0); t = m.now; ok('there is only an error', m.put(0, 400, 16) < 0); ok('at once', m.now - t < MS); eq('it does not use memory any more', d.cfg[4] >> 2 & 1, 0); m.lib.shim_stop(0)
@drives(devices=lambda: [Nvme(), Nvme(serial='S0002', at=(5, 0))])
def nvme_pulled_out(m):
    a, b = m.all(Nvme); use(m, 0, a.spaces[1]); a.trouble.do('read', 100, 1, 'gone'); t = m.now; r, _ = m.move(0, 100, 8); ok('a drive that is pulled out is an error', r < 0 and m.now - t < 31 * S, (r, m.now / S)); t = m.now; ok('from now on at once', m.put(0, 100, 8) < 0 and m.flush(0) < 0 and m.now - t < MS); use(m, 1, b.spaces[1], 'the other one'); t = m.now; m.lib.shim_stop(0); ok('the end does not wait for it', m.now - t < S and b.shst == 2)
@drives('nvme_lost_interrupts', devices=lambda: [Nvme()])
def lost(m):
    d = disk(m, Nvme); d.lost = 3; t = m.now; eq('interrupts that get lost', m.put(0, 40, 8), 0); ok('cost a moment', m.now - t < 130 * MS, (m.now - t) / MS); d.lost = 2; ok('and nothing else', m.right(0, d.spaces[1], 40, 8)); use(m, 0, d.spaces[1]); ok('without a complaint', quiet(m), m.lines)
@drives(devices=lambda: [Nvme()])
def nvme_power_cut(m):
    d = disk(m, Nvme); D = d.spaces[1]; eq('writing', m.put(0, 640, 128), 0); eq('saving', m.flush(0), 0); keep = dict(m.want[0]); m.put(0, 640, 128); d.power_off(); m.want[0] = keep; ok('what has been saved survives when the power is cut', m.kept(0, D))
four = lambda: [Nvme(at=(4, 0)), Port(Nvme(serial='B', longest=3), at=(0x1C, 0)), Port(Nvme({1: (300_000, 12, 0)}, serial='C'), at=(0x1D, 0)), Ahci({1: Sata()})]
def memory(m):
    """One request for memory is not fulfilled. That can cost a drive, but not more."""
    by = {d.serial: d.spaces[1] for d in m.all(Nvme)}; by['WD-0001'] = disk(m, Ahci).drives[1].d; found = m.drives(); ok('at least three of four drives', len(found) >= 3, m.lines); eq('the request has been refused', m.number('shim_fail'), 0); [use(m, i, by[x[2]], x[2]) for i, x in enumerate(found)]; ok('nothing went to the wrong drive', all(m.kept(i, by[x[2]]) for i, x in enumerate(found))); m.lib.shim_stop(0)
for k in range(1, 37): drives('memory_%d' % k, devices=four, fail=k)(memory)
@drives(devices=four)
def several(m):
    eq('all are found', [(x[0], x[2]) for x in m.drives()], [('sata0', 'WD-0001'), ('nvme0', 'S0001'), ('nvme1', 'B'), ('nvme2', 'C')]); stores = [disk(m, Ahci).drives[1].d] + [d.spaces[1] for d in m.all(Nvme)]
    for i, D in enumerate(stores): use(m, i, D, m.drives()[i][0])
    ok('nothing went to the wrong drive', all(m.kept(i, D) for i, D in enumerate(stores))); m.lib.shim_stop(0); eq('all are told that the power will go away', ([d.shst for d in m.all(Nvme)], disk(m, Ahci).drives[1].standby), ([2, 2, 2], 1))
@drives(devices=lambda: [silent_parts()])
def nvme_broken_parts(m): eq('a part that does not say what it is is left out', [(x[0], x[3]) for x in m.drives()], [('nvme0', 100_000), ('nvme0n4', 70_000)])
def silent_parts(): d = Nvme({1: (100_000, 9, 0), 2: (50_000, 9, 0), 4: (70_000, 9, 0), 5: (60_000, 9, 0)}); d.broken = (2, 5); return d

# ---------------------------------------------------------------- SATA
@drives('sata', devices=lambda: [Ahci({0: Sata()})])
@drives('sata_4096_bytes', devices=lambda: [Ahci({0: Sata(700_000, 4096)})])
@drives('sata_huge', devices=lambda: [Ahci({0: Sata(40_000_000_000)})])
@drives('sata_huge_4096_bytes', devices=lambda: [Ahci({0: Sata(5_000_000_000, 4096)})])
@drives('sata_running', devices=lambda: [Ahci({0: Sata()}, state='running')])
@drives('sata_firmware', devices=lambda: [Ahci({0: Sata()}, state='running', handoff='quick')])
@drives('sata_firmware_busy', devices=lambda: [Ahci({0: Sata()}, state='running', handoff='busy')])
@drives('sata_firmware_stays', devices=lambda: [Ahci({0: Sata()}, state='running', handoff='never')])
@drives('sata_firmware_deaf', devices=lambda: [Ahci({0: Sata()}, state='running', handoff='deaf')])
@drives('sata_port_disabled', devices=lambda: [Ahci({0: Sata()}, state='running', disabled={0: 4, 2: 4})])
@drives('sata_port_in_reset', devices=lambda: [Ahci({0: Sata()}, state='running', disabled={0: 1})])
@drives('sata_asleep', devices=lambda: [Ahci({0: Sata()}, asleep=True)])
@drives('sata_asleep_remembers', devices=lambda: [Ahci({0: Sata()}, asleep=True, forgets=False)])
@drives('sata_slow', devices=lambda: [Ahci({0: Sata(boot=9 * S)})])
@drives('sata_switched_off', devices=lambda: [Ahci({0: Sata(rest=7 * S)}, sss=True)])
@drives('sata_no_vector', devices=lambda: [Ahci({0: Sata()})], msi=False)
@drives('sata_msi32', devices=lambda: [Ahci({0: Sata(cached=False)}, msi='msi32')])
@drives('sata_ports_not_said', devices=lambda: [Ahci({0: Sata()}, said=0)])
@drives('sata_first_command_fails', devices=lambda: [Ahci({0: shaky(('identify', None, 1, 0x0451))})])
@drives('sata_one_slot', devices=lambda: [Ahci({0: Sata()}, slots=1, ports=1)])
def sata(m):
    c = disk(m, Ahci); d = c.drives[0]; D = d.d; first = m.now; ok('it is ready as soon as it can be', m.now < max(d.boot, {'busy': 950 * MS, 'never': 2 * S, 'deaf': 50 * MS}.get(c.handoff, 0), d.rest if c.link[0].resets else 0) + 250 * MS, m.now / MS); eq('nothing is left lying in memory', m.number('shim_heap'), 1 + len(c.link) + len(m.all())); accesses = m.accesses; eq('the drive is found', m.drives(), [('sata0', 'Model of a hard disk', 'WD-0001', D.n * D.block // 512, D.block, 1)]); first = m.now; n = len(d.log); use(m, 0, D, rounds=2); used = len(d.log) - n
    ok('no more commands than needed', used < 100, used); ok('without a complaint', quiet(m) or d.trouble.list, m.lines); ok('it does not wait for longer than the drive', m.now - first < used * (d.answer + 200 * US), (m.now - first) / MS); eq('the controller is not reset', c.resets, 0)
    ok('interrupts are used', c.sent >= used and m.accesses - accesses < 40 * used if m.msi_on else not c.sent, (c.sent, m.accesses - accesses, used))
    m.lib.shim_stop(0); eq('the heads are parked when the computer is switched off', d.standby, 1); r, _ = m.move(0, 0, 8); ok('nothing is read after that', r < 0, r); eq('the port is at rest', c.link[0].cmd & 17, 0)
@drives('sata_last_port', devices=lambda: [Ahci({5: Sata()}, sss=True, comes=9 * MS)])
@drives('sata_ports_not_said_3', devices=lambda: [Ahci({5: Sata()}, said=0)])
@drives('sata_few_registers', devices=lambda: [Ahci({5: Sata()}, ports=8, size=0x400)])
def sata_port_5(m): eq('it is found', len(m.drives()), 1); use(m, 0, disk(m, Ahci).drives[5].d)
@drives(devices=lambda: [Ahci({0: Sata(serial='A')}), Ahci({1: Sata(serial='B')}, at=(0x18, 0))])
def sata_two_controllers(m):
    both = [d for c in m.all(Ahci) for d in c.drives.values()]; eq('both are found', [x[2] for x in m.drives()], ['A', 'B']); [use(m, i, d.d) for i, d in enumerate(both)]; ok('nothing went to the wrong drive', all(m.kept(i, d.d) for i, d in enumerate(both))); m.lib.shim_stop(0); eq('both are parked', [d.standby for d in both], [1, 1])
@drives(devices=lambda: [Ahci({0: Sata(model='A\x7f\x01~' + 'x' * 35 + '!', serial='1234567890 234567890')})])
def sata_names(m): eq('names are taken as they are, without control characters', m.drives()[0][1:3], ('A  ~' + 'x' * 35 + '!', '1234567890 234567890'))
def shaky(*troubles, **k): d = Sata(**k); [d.trouble.do(*t) for t in troubles]; return d
@drives(devices=lambda: [Ahci({0: Sata()})])
def sata_restart(m): d = disk(m, Ahci).drives[0]; m.put(0, 8, 8); m.flush(0); m.lib.shim_stop(1); eq('the disk goes on turning when the computer only starts again', d.standby, 0)
@drives(devices=lambda: [Ahci({0: Sata(serial='A'), 1: Sata(kind='cd'), 3: Sata(serial='B', block=4096, sectors=300_000), 4: Sata(kind='multiplier'), 5: Sata(serial='C', old=True)}, state='running')])
def sata_ports(m):
    c = disk(m, Ahci); eq('two drives of five', [(x[0], x[2]) for x in m.drives()], [('sata0', 'A'), ('sata1', 'B')]); ok('the others are mentioned', m.said('port 5: this kind of drive is not supported') and m.said('port 4: not a drive'), m.lines); use(m, 0, c.drives[0].d, 'the first one'); use(m, 1, c.drives[3].d, 'the second one'); ok('nothing went to the wrong drive', m.kept(0, c.drives[0].d) and m.kept(1, c.drives[3].d)); eq('the CD drive was left alone', c.drives[1].log, [])
@drives(devices=lambda: [Ahci({0: Sata(words={0: 0x848A}), 1: Sata(words={106: 0x5000, 117: 256, 118: 1}), 2: Sata(words={106: 0x5000, 117: 260, 118: 0}), 3: Sata(serial='', model='', words={106: 0xFFFF})})])
def sata_strange_drives(m): eq('only what can be understood is a drive', [(x[0], x[1], x[2], x[4]) for x in m.drives()], [('sata0', '', '', 512)]); use(m, 0, disk(m, Ahci).drives[3].d)
@drives(devices=lambda: [Ahci({}), Ahci({0: Sata()}, at=(0x18, 0), wide=False)])
def sata_nothing(m): eq('no drive', m.drives(), []); ok('a controller that reaches only a part of the memory is not used', m.said('cannot reach all memory')); ok('nobody waits', m.now < 200 * MS, m.now / MS)
@drives(devices=lambda: [Ahci({0: Sata()}, wide=False)], small=True)
def sata_narrow(m): eq('it is used when all memory can be reached', len(m.drives()), 1); use(m, 0, disk(m, Ahci).drives[0].d)
@drives('sata_hangs', devices=lambda: [stuck('commands', {0: Sata()}, state='running')])
@drives('sata_hangs_badly', devices=lambda: [stuck('messages', {0: Sata()}, state='running')])
def sata_hangs(m): c = disk(m, Ahci); eq('the drive is found', len(m.drives()), 1); eq('after a reset', c.resets, 1); use(m, 0, c.drives[0].d)
def stuck(how, drives, reset=True, **k): c = Ahci(drives, **k); c.link[0].stuck = how; c.stuck = False if reset else 'for ever'; return c
@drives(devices=lambda: [stuck('messages', {0: Sata()}, reset=False, state='running')])
def sata_hopeless(m): c = disk(m, Ahci); eq('no drive', m.drives(), []); ok('it says so', m.said('the controller does not stop')); eq('it does not use memory any more', c.cfg[4] >> 2 & 1, 0); ok('in finite time', m.now < 5 * S, m.now / S); m.lib.shim_stop(0)
@drives('sata_errors', devices=lambda: [Ahci({0: Sata()})])
@drives('sata_errors_no_interrupts', devices=lambda: [Ahci({0: Sata()})], msi=False)
def sata_errors(m):
    e = disk(m, Ahci).drives[0]
    for what, name in ((0x8451, 'data that the drive has not accepted'), ('garbled', 'data that the cable has spoiled'), ('fault', 'a fault inside the drive')):
        e.trouble.do('read', 700, 2, what); ok('%s, while reading' % name, m.right(0, e.d, 696, 8)); e.trouble.do('write', 700, 2, what); eq('%s, while writing' % name, m.put(0, 696, 8), 0); e.trouble.do('write', 700, 9, what); ok('%s, again and again' % name, m.put(0, 696, 8) < 0); e.trouble.list.clear(); eq('afterwards', m.put(0, 696, 8), 0); ok('and it is there', m.right(0, e.d, 690, 20))
    links = disk(m, Ahci).link[0].resets; ok('a drive that is still waiting for its data gets a new link', links >= 5, links)
    c = disk(m, Ahci); d = c.drives[0]; t = d.trouble; t.do('read', 1000, 2, 0x4051); ok('a read that fails twice', m.right(0, d.d, 996, 8)); t.do('write', 2000, 1, 0x0471); eq('a write that fails once', m.put(0, 1996, 8), 0)
    n = len(d.log); t.do('read', 3000, 9, 0x4051); r, _ = m.move(0, 2996, 8); ok('a place that cannot be read is an error', r < 0, r); eq('after three attempts', len(d.log) - n, 3); t.list.clear(); t.do('write', 5000, 9, 0x0471); ok('a drive that refuses to write', m.put(0, 5000, 8) < 0); t.list.clear(); t.do('flush', None, 9, 0x0451); ok('saving can fail', m.flush(0) < 0); t.list.clear()
    use(m, 0, d.d, 'afterwards'); eq('no new link was needed', c.link[0].resets, links); ok('it says so', m.said('failed'))
@drives('sata_silent', devices=lambda: [Ahci({0: Sata()})])
@drives('sata_silent_no_interrupts', devices=lambda: [Ahci({0: Sata()})], msi=False)
def sata_silent(m):
    c = disk(m, Ahci); d = c.drives[0]; t0 = m.now; d.trouble.do('read', 700, 1, 'silent'); ok('a read without an answer', m.right(0, d.d, 700, 200)); ok('takes half a minute', 29 * S < m.now - t0 < 32 * S, (m.now - t0) / S); eq('the drive has got a new link', c.link[0].resets, 1)
    d.trouble.do('write', 900, 1, 'busy'); eq('a write that hangs', m.put(0, 896, 64), 0); use(m, 0, d.d, 'afterwards'); ok('all the time it is the same drive', not m.said('gone'))
@drives(devices=lambda: [Ahci({0: Sata()})])
def sata_mute(m):
    c = disk(m, Ahci); d = c.drives[0]; use(m, 0, d.d); d.trouble.do('write', 900, 1, 'busy for ever'); ok('a drive that never answers again', m.put(0, 900, 8) < 0); ok('in finite time', m.now < 100 * S, m.now / S); t = m.now; ok('from now on at once', m.put(0, 900, 8) < 0 and m.flush(0) < 0 and m.now - t < 5 * MS, (m.now - t) / MS); m.lib.shim_stop(0); ok('the end does not wait for it', m.now - t < 2 * S)
@drives('sata_pulled_out', devices=lambda: [Ahci({0: Sata(), 1: Sata(serial='B')})])
@drives('sata_pulled_out_no_interrupts', devices=lambda: [Ahci({0: Sata(), 1: Sata(serial='B')})], msi=False)
def sata_pulled_out(m):
    c = disk(m, Ahci); d = c.drives[0]; use(m, 0, d.d); t = m.now; d.trouble.do('read', 700, 1, 'gone'); r, _ = m.move(0, 700, 8); ok('pulled out while it reads', r < 0, r); ok('is noticed soon', m.now - t < 3 * S, (m.now - t) / S); t = m.now; ok('from now on at once', m.put(0, 100, 8) < 0 and m.flush(0) < 0 and m.now - t < 20 * MS, (m.now - t) / MS)
    m.sleep(3 * S); use(m, 1, c.drives[1].d, 'the other one'); eq('and the first one has got nothing more', d.d.cache, {})
@drives('sata_exchanged', devices=lambda: [Ahci({0: Sata()})])
@drives('sata_exchanged_no_interrupts', devices=lambda: [Ahci({0: Sata()})], msi=False)
def sata_exchanged(m):
    """Somebody pulls out the drive and puts in another one of the same kind. It must not get what was meant for the first."""
    c = disk(m, Ahci); l = c.link[0]; use(m, 0, c.drives[0].d); other = Sata(serial='WD-0002'); m.at(m.now + 50 * MS, l.unplug); m.at(m.now + 2 * S, l.plug, other); m.sleep(4 * S)
    ok('writing to it is an error', m.put(0, 64, 8) < 0 and m.put(0, 64, 8) < 0 and m.flush(0) < 0); eq('the new drive was only asked who it is', [x[0] for x in other.log if x[0] != 0xEC], []); ok('it says so', m.said('the drive has gone'), m.lines[-3:]); r, _ = m.move(0, 0, 8); ok('nor is anything read from it', r < 0); m.lib.shim_stop(0); eq('nor is it put to sleep', other.standby, 0)
@drives('sata_exchanged_at_work', devices=lambda: [Ahci({0: Sata()})])
@drives('sata_exchanged_at_work_no_interrupts', devices=lambda: [Ahci({0: Sata()})], msi=False)
def sata_exchanged_at_work(m):
    c = disk(m, Ahci); l = c.link[0]; other = Sata(serial='WD-0002'); m.at(m.now + 400 * MS, l.unplug); m.at(m.now + 900 * MS, l.plug, other); r = 0; n = 0
    while m.now < 5 * S and not r: r = m.put(0, 64 + 8 * n, 8); n += 1
    ok('exchanged while it writes', r < 0, r); eq('the new drive was only asked who it is', [x[0] for x in other.log if x[0] != 0xEC], []); ok('before that everything arrived', n > 100, n)
@drives('sata_loose_cable', devices=lambda: [Ahci({0: Sata()})])
@drives('sata_loose_cable_no_interrupts', devices=lambda: [Ahci({0: Sata()})], msi=False)
def sata_loose_cable(m):
    c = disk(m, Ahci); d = c.drives[0]; l = c.link[0]; m.at(m.now + 50 * MS, l.unplug); m.at(m.now + 90 * MS, l.plug, d); m.sleep(S); ok('the same drive after a short break', m.right(0, d.d, 64, 8), m.lines[-3:]); m.at(m.now + 20 * MS, l.unplug); m.at(m.now + 60 * MS, l.plug, d); bad = [r for r in (m.put(0, 64 + 8 * k, 8) for k in range(300)) if r]
    eq('and a break during work', bad, []); use(m, 0, d.d, 'afterwards'); ok('it is still the same', not m.said('gone'), m.lines[-3:])
@drives('sata_lost_interrupts', devices=lambda: [Ahci({0: Sata()})])
def sata_lost(m): c = disk(m, Ahci); d = c.drives[0]; c.lost = 3; t = m.now; eq('interrupts that get lost', m.put(0, 40, 8), 0); ok('cost a moment', m.now - t < 130 * MS, (m.now - t) / MS); use(m, 0, d.d); ok('without a complaint', quiet(m), m.lines)
@drives(devices=lambda: [Ahci({0: Sata()})])
def sata_power_cut(m):
    d = disk(m, Ahci).drives[0]; eq('writing', m.put(0, 640, 128), 0); eq('saving', m.flush(0), 0); keep = dict(m.want[0]); m.put(0, 640, 128); d.d.cache.clear(); m.want[0] = keep; ok('what has been saved survives when the power is cut', m.kept(0, d.d))

# ---------------------------------------------------------------- behind a VMD controller
@drives('vmd', devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0)), Port(Nvme(), at=(0x1A, 0)), at=(0xE, 0))])
@drives('vmd_from_128', devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0)), Port(Nvme(), at=(0x1A, 0)), at=(0xE, 0), setting=1)])
@drives('vmd_from_224', devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0)), Port(Nvme(), at=(0x1A, 0)), at=(0xE, 0), setting=2)])
@drives('vmd_asleep', devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0), asleep=True), Port(Nvme(asleep=True), at=(0x1A, 0), asleep=True), at=(0xE, 0), asleep=True)])
@drives('vmd_running', devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0), state='running'), Port(Nvme(state='running'), at=(0x1A, 0)), at=(0xE, 0))])
@drives('vmd_lengths', devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0), mps=1), Port(Nvme(mps=2), at=(0x1A, 0), mps=1), at=(0xE, 0))])
def vmd(m):
    d, c = disk(m, Nvme), disk(m, Ahci); eq('both drives are found', [(x[0], x[2]) for x in m.drives()], [('sata0', 'WD-0001'), ('nvme0', 'S0001')]); use(m, 0, c.drives[4].d, 'SATA'); use(m, 1, d.spaces[1], 'NVMe'); ok('nothing went to the wrong drive', m.kept(0, c.drives[4].d) and m.kept(1, d.spaces[1])); ok('without a complaint', quiet(m), m.lines)
    eq('no interrupts', (d.sent, c.sent), (0, 0)); m.lib.shim_stop(0); eq('the end', (d.shst, c.drives[4].standby), (2, 1))
@drives('vmd_functions', devices=lambda: [Vmd(Dev(0x7AF88086, 0x118000, at=(0x17, 0), multi=True), Ahci({4: Sata()}, at=(0x17, 2), old=True, multi=True), Port(Dev(0x00011AF4, 0x020000, at=(0, 0), multi=True, bars={0: (0x20000, M32)}), Nvme(at=(0, 5), multi=True), at=(0x1D, 0), multi=True), Port(Nvme(serial='S0002'), at=(0x1D, 7), multi=True), at=(0xE, 0))])
@drives('vmd_answers_everywhere', devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0), ghost=True, old=True), Port(Nvme(ghost=True), at=(0x1A, 0), ghost=True), at=(0xE, 0))])
def vmd_numbers(m):
    two = len(m.all(Nvme)) - 1; eq('every drive is found once', [x[2] for x in m.drives()], ['WD-0001', 'S0001', 'S0002'][:2 + two]); use(m, 0, disk(m, Ahci).drives[4].d, 'SATA'); [use(m, 1 + i, d.spaces[1], 'NVMe') for i, d in enumerate(m.all(Nvme))]
@drives(devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0)), Port(Nvme(), at=(0x1A, 0)), at=(0xE, 0)), Vmd(Ahci({1: Sata(serial='WD-0002')}, at=(0x17, 0)), Port(Nvme(serial='S0002'), at=(0x1A, 0)), at=(0xF, 0), id=0x201D)])
def vmd_two(m):
    by = {**{d.serial: d.spaces[1] for d in m.all(Nvme)}, **{x.serial: x.d for c in m.all(Ahci) for x in c.drives.values()}}; eq('drives behind both controllers', sorted(x[2] for x in m.drives()), sorted(by)); [use(m, i, by[x[2]], x[2]) for i, x in enumerate(m.drives())]; ok('nothing went to the wrong drive', all(m.kept(i, by[x[2]]) for i, x in enumerate(m.drives())))
@drives(devices=lambda: [Vmd(Port(Nvme(serial='B', more={2: (1 << 40, P64)}), at=(1, 0)), Port(Nvme(serial='C', more={2: (1 << 63, P64)}), at=(2, 0)), Port(Nvme(serial='D', more={2: (1 << 20, P64)}), at=(3, 0)), Ahci({4: Sata()}, at=(0x17, 0)), at=(0xE, 0))])
def vmd_large_registers(m): eq('those with room', [x[2] for x in m.drives()], ['WD-0001', 'D']); ok('the others are mentioned', sum('no room' in l for _, l in m.lines) == 2, m.lines); use(m, 1, next(d for d in m.all(Nvme) if d.serial == 'D').spaces[1])
for k in range(12): drives('vmd_leftovers_%d' % k, devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0), old=True), *many(2), Port(Port(Port(Nvme(serial='X'), at=(1, 0), kind=6), at=(0, 0), kind=5, bars={0: (0x20000, M32)}), at=(9, 0)), at=(0xE, 0))], seed=100 + k)(lambda m: vmd_leftovers(m))
def vmd_leftovers(m):
    by = {**{d.serial: d.spaces[1] for d in m.all(Nvme)}, 'WD-0001': disk(m, Ahci).drives[4].d}; eq('whatever the firmware has left behind', sorted(x[2] for x in m.drives()), ['P0', 'P1', 'WD-0001', 'X']); [(ok('writing', m.put(i, 100, 64) == 0 and m.flush(i) == 0), ok('reading', m.right(i, by[x[2]], 96, 72))) for i, x in enumerate(m.drives())]
def many(n, first=1): return [Port(Nvme(serial='P%d' % k), at=(first + k, 0)) for k in range(n)]
@drives(devices=lambda: [Vmd(*many(3), Port(Port(Port(Nvme(serial='X'), at=(0, 0), kind=6), Port(Nvme(serial='Y'), at=(3, 0), kind=6), Port(at=(5, 0), kind=6), at=(0, 0), kind=5, bars={0: (0x20000, M32)}), at=(9, 0)), Ahci({0: Sata()}, at=(0x17, 0)), at=(0xE, 0)), Nvme(serial='Z', at=(4, 0))])
def vmd_switch(m):
    eq('drives on every level', sorted(x[2] for x in m.drives()), ['P0', 'P1', 'P2', 'WD-0001', 'X', 'Y', 'Z']); by = {d.serial: d.spaces[1] for d in m.all(Nvme)}; by['WD-0001'] = disk(m, Ahci).drives[0].d
    for i, x in enumerate(m.drives()): use(m, i, by[x[2]], x[2])
    ok('nothing went to the wrong drive', all(m.kept(i, by[x[2]]) for i, x in enumerate(m.drives())))
@drives(devices=lambda: [Vmd(*many(6), at=(0xE, 0), window=4 << 20)])
def vmd_little_room(m): n = len(m.drives()); ok('what fits is used', 2 <= n < 6, n); ok('the rest is mentioned', m.said('no room'), m.lines); [use(m, i, next(d for d in m.all(Nvme) if d.serial == x[2]).spaces[1], x[2]) for i, x in enumerate(m.drives())]
@drives(devices=lambda: [Vmd(*many(6), at=(0xE, 0), buses=4)])
def vmd_few_buses(m): eq('there are numbers for three', len(m.drives()), 3); use(m, 2, next(d for d in m.all(Nvme) if d.serial == m.drives()[2][2]).spaces[1])
@drives('vmd_high', devices=lambda: [Vmd(*many(2), at=(0xE, 0), high=True)])
@drives('vmd_strange_setting', devices=lambda: [Vmd(*many(2), at=(0xE, 0), setting=3)])
def vmd_refused(m): eq('no drive', m.drives(), []); ok('it says so', m.said('vmd: '), m.lines)
@drives(devices=lambda: [Vmd(at=(0xE, 0)), Nvme(at=(4, 0))])
def vmd_empty(m): eq('a drive beside it', len(m.drives()), 1); use(m, 0, disk(m, Nvme).spaces[1])
@drives(devices=lambda: [Vmd(Ahci({4: Sata()}, at=(0x17, 0)), Port(Nvme(), at=(0x1A, 0)), at=(0xE, 0))])
def vmd_faults(m):
    d, c = disk(m, Nvme), disk(m, Ahci); s = c.drives[4]; d.trouble.do('write', 100, 1, 'silent'); d.trouble.do('read', 9000, 2, 0x281); s.trouble.do('write', 100, 1, 'busy'); s.trouble.do('read', 9000, 2, 0x4051); eq('both drives hang and come back', (m.put(0, 96, 64), m.put(1, 96, 64)), (0, 0)); ok('and have errors', m.right(0, s.d, 9000, 8) and m.right(1, d.spaces[1], 9000, 8)); use(m, 0, s.d, 'SATA'); use(m, 1, d.spaces[1], 'NVMe')

if __name__ == '__main__': main(Computer)
