"""What happens to the network driver in the model: python tools/hwmodel/nic_scenes.py NAME prints one line of JSON for each check."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nic_model import *

ME = bytes.fromhex('A0A2A3A4A5A6'); PEER = bytes.fromhex('020000000009'); ALL_OF_US = b'\xFF' * 6; PATTERN = bytes(range(256)) * 24
def frame(i, n=100, to=ME): return to + PEER + b'\x08\x00' + struct.pack('<I', i) + PATTERN[i & 255:][:n - 18]
def sizes(n): return [60 + i * 397 % 1455 for i in range(n)]
def same(what, got, want):
    first = next((i for i, (a, b) in enumerate(zip(got, want)) if a != b), min(len(got), len(want)))
    ok(what, got == want, '%d instead of %d, the first difference is at %d: %r, %r' % (len(got), len(want), first, got[first:first + 1], want[first:first + 1]))
def talk(m, t, what, n=300, speed=1000):
    """n frames in each direction; every one has to get through, unharmed and in order."""
    gap = 20_000 * 1000 // speed; into = [frame(i, k) for i, k in enumerate(sizes(n))]; out = [frame(i + 7000, k, PEER) for i, k in enumerate(sizes(n)[::-1])]; drops = []
    def begin(): m.received.clear(); m.sent.clear(); drops.append(m.state()['dropped']); m.net(m.pump, list(out))
    def end(): same(what + ': frames arrive', m.received, into); same(what + ': frames are sent', [d for _, d in m.sent], out); eq(what + ': nothing is lost', m.state()['dropped'] - drops[0], 0)
    m.at(t, begin); [m.at(t + MS + i * gap, m.arrive, f) for i, f in enumerate(into)]; end_at = int(t + MS + 2 * n * gap + 100 * MS); m.at(end_at, end)
    return end_at + MS
def prompt(m, t, within=MS):
    """A single frame does not have to wait."""
    return do(m, t, within, m.received.clear, lambda: m.arrive(frame(77)), lambda: eq('a frame is handed on at once', m.received, [frame(77)]))
def knows(m, what): return lambda: ok('the network thread is told', any(0 <= t / 1e9 - l < .001 for l in again(m, what) for t in m.turns), (again(m, what), m.turns[-5:]))
def again(m, what): return [t for t, l in m.lines if what in l]
def linked(m, what='there is a link', speed=1000): return lambda: eq(what, m.link(), speed)

# ---------------------------------------------------------------- everything is in order
@scene('computer')
@scene('without_firmware', firmware=False)
@scene('second_generation', gen=2)
@scene('first_generation', gen=1)
def computer(m):
    def started(): eq('only the controller is reset, the link stays', (m.resets, m.phy_resets, m.powers, m.restarts), (1, 0, 0, 0)); eq('address', m.state()['mac'], ME); eq('driver', m.lib.shim_driver(), b'e1000e'); ok('quickly', m.lines[2][0] < .055, m.lines)
    def told(): ok('what it says', m.said('I219, PHY 015400a6' + ', with firmware' * m.firmware) and not m.said('woken') and m.said('eth0: link up, 1000 Mbit/s, full duplex') and len(m.lines) == 4, m.lines)
    t = do(m, 300 * MS, MS, linked(m, 'the link is there at once'), started)
    t = talk(m, t, 'gigabit'); [m.at(t + k * 400 * MS, m.arrive, frame(k)) for k in range(24)]; t = do(m, prompt(m, t + 10 * S), 0, m.sent.clear)
    return do(m, talk(m, t, 'ten seconds later'), MS, linked(m, 'still a link'), lambda: eq('nothing was started again', m.resets, 1), told)
@scene('ten_half', cable=(10,), duplex=False)
@scene('ten_full', cable=(10,))
@scene('hundred_half', cable=(10, 100), duplex=False)
@scene('hundred_full', cable=(10, 100))
@scene('old_hundred_full', gen=1, cable=(10, 100))
def speeds(m):
    top = max(m.cable); speed = top if m.duplex else -top
    t = do(m, 300 * MS, MS, linked(m, 'the link is there at once', speed)); t = talk(m, t, 'at the start', 100, top)
    t = do(m, 16 * S, MS, linked(m, 'still a link', speed), lambda: eq('only a very slow link is worth another start', m.phy_resets, int(top == 10))) # the settings of the PHY could be missing
    t = do(m, talk(m, t, 'later', 100, top) + 60 * S, MS, linked(m, 'a minute later', speed), lambda: eq('which happens once', m.phy_resets, int(top == 10)))
    t = do(m, t, 4 * S, m.unplug, m.plug, linked(m, 'another cable')); return talk(m, t, 'another cable')

# ---------------------------------------------------------------- cables
@scene(cable=None)
def plugged_in(m):
    """The cable is plugged in after the start, then pulled and plugged in somewhere else."""
    t = do(m, 2 * S, MS, linked(m, 'no cable, no link', 0), lambda: eq('the adapter is there', m.state()['known'], 1), lambda: eq('nothing can be sent', m.out(frame(1, 100, PEER)), -1), m.plug); t = do(m, t + 2700 * MS, 0, linked(m))
    t = talk(m, t, 'after plugging in'); t = do(m, t, 40 * MS, m.unplug, linked(m, 'pulled out', 0), lambda: ok('it says so', m.lines[-1][1] == 'eth0: link down', m.lines), knows(m, 'link down'), knows(m, 'link up')); t = do(m, t + 3 * S, 1800 * MS, lambda: m.plug(10, 100), linked(m, 'at a slow switch', 100))
    t = talk(m, t, 'at a slow switch', 100, 100); t = do(m, t, 1800 * MS, lambda: m.plug(10, full=False), linked(m, 'at an old hub', -10)); t = talk(m, t, 'at an old hub', 60, 10)
    t = do(m, t, 2700 * MS, m.plug, linked(m, 'at the first one again')); return do(m, talk(m, t, 'at the first one again'), 0, lambda: eq('no new start was needed', (m.resets, m.phy_resets), (1, 0)))
@scene(cable=None)
def much_later(m):
    t = do(m, 20 * S, 0, lambda: eq('without a link the PHY is started as well', m.phy_resets, 1)); t = do(m, 600 * S, 2700 * MS, lambda: eq('but only once', m.phy_resets, 1), m.plug, linked(m)); return talk(m, t, 'after ten minutes')
@scene(cable=None, gen=1)
def gone_at_once(m):
    """The cable is pulled out while the driver is setting up the new link."""
    t = do(m, 1 * S, 2632 * MS, m.plug, m.unplug); return do(m, t - 2500 * MS, 1 * S, linked(m, 'it does not miss that', 0), linked(m, 'and nothing changes', 0))
@scene()
def loose_contact(m):
    t = 1 * S
    for i in range(40): m.at(t, m.unplug); m.at(t + (3 + i * 7 % 50) * MS, m.plug); t += (60 + i * 331 % 900) * MS
    t = do(m, t + 2700 * MS, 0, linked(m, 'a link in the end')); return do(m, talk(m, t, 'in the end'), 0, lambda: eq('no new start was needed', m.resets, 1))
@scene(cable=(10, 100))
def pulled_while_sending(m):
    a = [frame(i, 1514, PEER) for i in range(400)]; b = [frame(i, 1514, PEER) for i in range(1000, 1100)]; waiting = []
    def pulled(): waiting.append(len(m.sent))
    def end():
        got = [d for _, d in m.sent]; ok('no frame is sent twice or out of order', got == sorted(got, key=lambda d: d[14:18][::-1]) and len(set(got)) == len(got))
        ok('what was waiting is sent afterwards', got[-100:] == b and got[:-100] == a[:len(got) - 100] and len(got) - 100 > waiting[0] + 10, (len(got), waiting))
    m.at(1 * S, m.net, m.pump, list(a), 9); m.at(1 * S + 45 * MS, pulled); t = do(m, 1 * S + 3 * MS, 5 * S, m.unplug, lambda: m.plug(10, 100), lambda: m.net(m.pump, list(b)), end, linked(m, speed=100)); return talk(m, t, 'afterwards', 100, 100)

# ---------------------------------------------------------------- the PHY is not ready
def wakes(m, t, what='woken up', speed=1000): return talk(m, do(m, t, 0, linked(m, what, speed)), what, 100, speed)
def untouched(m, *but): # what the PHY has to look like after it was started from scratch
    want = dict(PHY); want.update({(0, 0): 0x1140, (0, 18): 0x0450, (0, 22): 0x8C60, (768, 25): 8, (768, 26): 0x02C8, (768, 30): 0xA5C3, (769, 17): 5, (770, 17): 0x4E31 if 'k1' in but else 0x0E31, (772, 20): 0x0090, (772, 28): 0x30FA, (776, 20): 0x0063, (0, 16): 0xB20C, (0, 17): 1})
    skip = {(779, 16), (0, 16), (0, 17)}; return lambda: (eq('settings of the PHY', {k: '%x' % v for k, v in m.phy.items() if k not in skip and v != want[k]}, {}), eq('stored settings', m.written, stored()))
@scene('asleep', asleep=True, firmware=False)
@scene('asleep_old', asleep=True, firmware=False, gen=1)
@scene('asleep_silent', asleep=True, firmware=False, silent='never')
@scene('asleep_garbage', asleep=True, firmware=False, silent='ones')
@scene('asleep_slow_power', asleep=True, firmware=False, power_time=95)
def asleep(m):
    """Windows sends the PHY to sleep if no cable is plugged in, and it is still asleep when the computer starts again."""
    t = wakes(m, 5 * S); return do(m, t, 0, untouched(m), lambda: eq('sleep is switched off', m.phy[779, 16] & 0x1D74, 0), lambda: eq('one start was enough', (m.phy_resets, m.powers), (1, 1)))
@scene('asleep_firmware', asleep=True)
@scene('asleep_firmware_slow', asleep=True, wake_ms=2300)
def asleep_firmware(m): t = wakes(m, 7 * S); return do(m, t, 0, untouched(m), lambda: eq('the firmware has woken it', (m.v['H2ME'] & 0x1800, m.asleep), (0, False)), lambda: eq('one start was enough', (m.phy_resets, m.powers), (1, 0)))
@scene('asleep_no_cable', asleep=True, cable=None)
@scene('asleep_no_cable_no_firmware', asleep=True, cable=None, firmware=False)
def asleep_no_cable(m): return wakes(m, do(m, 30 * S, 2700 * MS, linked(m, 'no cable, no link', 0), m.plug), 'plugged in half a minute later')
@scene('asleep_unknown_to_firmware', asleep='ulp')
def asleep_unknown(m): return do(m, wakes(m, 7 * S), 0, untouched(m), lambda: eq('one start was enough', (m.phy_resets, m.powers), (1, 1)))
@scene(asleep=True, firmware=False, lose=1)
def switch_lost(m): return do(m, wakes(m, 5 * S, 'the PHY misses the command to change over'), 0, lambda: eq('one start was enough', (m.phy_resets, m.powers), (1, 1)))
@scene('smbus', smbus=True, firmware=False)
@scene('smbus_firmware', smbus=True)
def smbus(m): return do(m, wakes(m, 5 * S, 'back to the fast connection'), 0, lambda: eq('no detours', (m.phy[769, 23] & 1, m.v['CTRL_EXT'] >> 11 & 1), (0, 0)), untouched(m))
@scene(asleep=True, allowed=False)
def blocked(m): return do(m, wakes(m, 7 * S), 0, lambda: eq('the PHY is not reset without permission', (m.phy_resets, m.powers), (0, 0)))
@scene(settled=False)
def half_set_up(m): t = do(m, 2500 * MS, 0, linked(m, 'without its settings the PHY is slow', 10)); return do(m, wakes(m, 14 * S, 'started again'), 0, untouched(m))
@scene('dead', dead=True)
@scene('dead_silent', dead=True, silent='never', firmware=False)
@scene('dead_garbage', dead=True, silent='ones')
def dead(m):
    def revive(): m.dead = False; m.phy_ready = m.now; m.forget()
    t = do(m, 300 * S, 0, lambda: eq('an adapter that does not work is not offered', m.state()['known'], 0), lambda: ok('attempts, but not too many', 5 < m.resets + m.powers < 40, (m.resets, m.powers)), lambda: ok('it says so, once', sum('PHY' in l for _, l in m.lines) == 1, m.lines), revive)
    t = wakes(m, t + 70 * S, 'the PHY works again')
    def die(): m.dead = m.frozen = True; m.follow(); m.net(m.pump, [frame(1, 100, PEER)])
    t = do(m, t, 6 * S, die, linked(m, 'broken down', 0), revive); return wakes(m, t + 12 * S, 'the PHY works once more')
@scene('refuses', refuse={(0, 9)})
@scene('refuses_silent', refuse={(0, 18)}, firmware=False, silent='never')
def refuses(m): return do(m, 100 * S, 0, lambda: eq('an adapter that cannot be set up is not offered', m.state()['known'], 0), lambda: ok('it says so', m.said('cannot be set up'), m.lines), lambda: ok('attempts, but not too many', 3 < m.resets < 20, m.resets))
@scene(refuse={(772, 28)})
def refuses_speed(m):
    m.tolerant = True; t = talk(m, do(m, 1 * S, 0, linked(m), lambda: ok('it says so', m.said('does not take the settings for this speed'), m.lines), m.refuse.clear), 'nevertheless')
    t = do(m, t, 2700 * MS, m.unplug, lambda: m.plug(10, 100), linked(m, 'plugged in again', 100)); return do(m, t, 0, lambda: eq('it is set up now', m.phy[772, 28], 0x33E8))
WINDOWS = {(768, 25): 0x4C, (769, 17): 0x15, (0, 0): 0x1D40, (0, 4): 0x0C61, (0, 9): 0x1100, (0, 18): 0x0250, (0, 22): 0x0060}
@scene('as_windows_leaves_it', phy=WINDOWS)
@scene('as_windows_leaves_it_blocked', phy=WINDOWS, allowed=False)
def leftovers(m): return do(m, wakes(m, 3500 * MS, 'all speeds are offered again'), 0, lambda: eq('without a reset of the PHY', (m.phy_resets, m.powers, m.restarts), (0, 0, 2)))
@scene('as_windows_leaves_it_slow_switch', phy=WINDOWS, cable=(10, 100))
def leftovers_slow(m): return wakes(m, 3500 * MS, '100 Mbit/s are offered again', 100)
@scene('unreliable', flaky=5)
@scene('unreliable_asleep', flaky=5, asleep=True, firmware=False)
def unreliable(m): return wakes(m, 14 * S, 'every fifth access to the PHY fails')

# ---------------------------------------------------------------- the stored settings
@scene('second_copy', asleep=True, firmware=False, bank=1)
@scene('flash_errors', asleep=True, firmware=False, flash='flaky')
@scene('flash_slow', asleep=True, firmware=False, flash='slow')
def stored_settings(m): return do(m, wakes(m, 5 * S), 0, untouched(m), lambda: eq('no complaints', m.said('cannot'), False))
@scene('no_valid_copy', asleep=True, firmware=False, flash='invalid')
@scene('flash_locked', asleep=True, firmware=False, flash='locked')
@scene('flash_busy', asleep=True, firmware=False, flash='busy')
@scene('flash_stuck', asleep=True, firmware=False, flash='stuck')
def no_settings(m): return do(m, wakes(m, 9 * S, 'slow, but it works', 10), 0, lambda: ok('it says so', m.said('stored settings of the PHY cannot be read')))
@scene(asleep=True, firmware=False, by_software=False)
def set_by_hardware(m): return do(m, wakes(m, 5 * S), 0, lambda: eq('the settings are left to the hardware', (m.written, m.flashes), ({}, 0)))

@scene(asleep=True, firmware=False, flash='none')
def nothing_stored(m): return do(m, wakes(m, 5 * S), 0, lambda: eq('nothing is loaded', (m.written, m.flashes, m.phy[768, 26], m.phy[768, 30]), ({}, 0, 0x1155, 0)))

# ---------------------------------------------------------------- the firmware wants the PHY as well
@scene()
def shared(m):
    m.firmware_takes(150); [m.at(t * S, m.firmware_takes, 120) for t in range(2, 30, 3)]
    t = talk(m, do(m, 1500 * MS, 0, linked(m)), 'while the firmware uses the PHY'); t = do(m, t, 2700 * MS, m.unplug, m.plug, linked(m, 'plugged in again')); return talk(m, t, 'plugged in again')
@scene()
def occupied(m): m.firmware_takes(4000); return do(m, wakes(m, 25 * S, 'the firmware lets go after four seconds'), 0, lambda: eq('in time', m.lines[2][0] < 12, True))
@scene()
def held_for_ever(m): m.firmware_takes(10 ** 9); return do(m, 200 * S, 0, lambda: eq('not offered', m.state()['known'], 0), lambda: ok('it says so', m.said('does not answer'), m.lines), lambda: ok('attempts, but not too many', 3 < m.denials < 20, m.denials))
@scene('forgotten', swflag=True)
@scene('forgotten_without_firmware', swflag=True, firmware=False)
def forgotten(m): return wakes(m, 1 * S, 'somebody has kept the semaphore')

# ---------------------------------------------------------------- what the firmware left in the controller
@scene('descriptors_inside', pending='tx')
@scene('descriptors_inside_receiver', pending='rx')
@scene('descriptors_inside_asleep', pending='tx', asleep=True, firmware=False)
def descriptors_inside(m): return do(m, wakes(m, 5 * S, 'emptied before the reset'), 0, lambda: eq('the chip survives', (m.wedged, m.thresholds), (False, int('receiver' in sys.argv[1]))))
@scene('network_boot', network_boot=True)
@scene('network_boot_asleep', network_boot=True, asleep=True)
def network_boot(m): return wakes(m, 5 * S, 'the firmware has used the adapter')
@scene(d3=True)
def switched_off(m): return wakes(m, 1 * S, 'the controller was asleep')
def has_address(m, want, random=False):
    mac = lambda: m.state()['mac']; return do(m, 1 * S, MS, linked(m), lambda: eq('address', mac(), want), lambda: eq('the receiver listens to it', m.v['RAL'].to_bytes(4, 'little') + m.v['RAH'].to_bytes(4, 'little'), mac() + b'\0\x80'), lambda: eq('it says so', m.said('random'), random))
@scene(address=0, address_before=0xA6A5A4A3A2A0)
def address_from_before(m): return has_address(m, ME)
@scene(address_before=0x060504030202)
def address_from_the_chip(m): return has_address(m, ME)
@scene('address_random', address=0)
@scene('address_of_a_group', address=0xA6A5A4A3A2A1)
def address_random(m): return has_address(m, bytes.fromhex('EECDAB896745'), True)

# ---------------------------------------------------------------- frames
@scene()
def receiving(m):
    good = [frame(i, 60 + i % 1455) for i in range(1300)]
    def first(): m.received.clear(); [m.at(m.now + i * 13_000, m.arrive, f) for i, f in enumerate(good)]
    def broken():
        m.received.clear(); k = m.now
        for i, (f, e, parts) in enumerate([(frame(1), 0, 0), (frame(2), 1, 0), (frame(3), 0x80, 0), (frame(4), 0x40, 0), (frame(5), 0x20, 0), (frame(6, 5000), 0, 1), (frame(7, 1514), 0, 0), (frame(8), 4, 0), (frame(9, 60), 0, 0)]): m.at(k + i * 50_000, m.arrive, f, e, parts)
    def filtered(): m.received.clear(); [m.at(m.now + i * 50_000, m.arrive, frame(i, 100, to)) for i, to in enumerate((ME, PEER, ALL_OF_US, b'\x01\0\x5e\0\0\x01', b'\x33\x33\0\0\0\1', ME))]
    drops = lambda: m.state()['dropped']; before = []
    t = do(m, 1 * S, 100 * MS, first, lambda: same('five times round the ring', m.received, good), lambda: before.append(drops()), broken, lambda: same('damaged and endless frames are left out', m.received, [frame(1), frame(4), frame(5), frame(7, 1514), frame(9, 60)]), lambda: eq('and counted', drops() - before[0], 6))
    return talk(m, do(m, t, 100 * MS, filtered, lambda: same('only what is meant for this computer', [f[:6] for f in m.received], [ME, ALL_OF_US, ME])), 'afterwards')
@scene()
def flood(m):
    m.number('shim_frame_ns', 2000); n = 9000; seen = []
    def start(): m.received.clear(); seen.append(m.state()['dropped']); [m.at(m.now + i * 672, m.arrive, frame(i, 60)) for i in range(n)]
    def end():
        got = [struct.unpack_from('<I', f, 14)[0] for f in m.received]; lost = n - len(got); ok('many get through', len(got) > n // 5, len(got)); ok('in order', got == sorted(set(got)))
        ok('the others are counted', lost == m.state()['dropped'] - seen[0], (lost, m.state()['dropped'] - seen[0])); eq('nothing was started again', m.resets, 1)
        turn = m.number('shim_turn', kind=ctypes.c_uint64); ok('others get their turn', turn < MS, turn)
    t = do(m, 1 * S, 4 * S, start, end); m.at(t, m.number, 'shim_frame_ns', 300); return talk(m, t + MS, 'afterwards')
@scene()
def sending(m):
    small = [frame(i, 30 + i % 40, PEER) for i in range(700)]; full = []
    def burst(): m.sent.clear(); full.append([m.out(f) for f in small[:200]].count(1))
    t = do(m, 1 * S, 50 * MS, lambda: m.net(burst), lambda: ok('what does not fit into the ring is refused', 127 <= full[0] < 200 and len(m.sent) == full[0], (full, len(m.sent))), m.sent.clear, lambda: m.net(m.pump, list(small)))
    t = do(m, t + 100 * MS, 10 * MS, lambda: same('short frames are filled up', [d for _, d in m.sent], [f + bytes(max(60 - len(f), 0)) for f in small]), lambda: m.net(lambda: eq('too long', m.out(frame(1, 1515, PEER)), 0)))
    return talk(m, t, 'afterwards')

# ---------------------------------------------------------------- interrupts
@scene('without_msi', msi=False)
@scene('interrupts_get_lost', delivered=False)
@scene('interrupts_stop')
def silent(m):
    def stop(): m.delivered = False
    m.at(5 * S, stop) if m.cfg[0xD0] & 0xFF == 5 else None
    m.at(500 * MS, m.net, m.pump, [frame(1, 100, PEER)]); [m.at(1 * S + i * 500 * MS, m.arrive, frame(i)) for i in range(30)]
    t = do(m, 17 * S, 0, linked(m), lambda: eq('nothing was started again', m.resets, 1), lambda: ok('it does without', m.said('asking for frames') or m.said('no MSI support'), m.lines))
    t = talk(m, prompt(m, t, 9 * MS), 'without interrupts'); t = talk(m, do(m, t, 2700 * MS, m.unplug, m.plug, linked(m, 'plugged in again')), 'plugged in again'); return do(m, t, 0, lambda: eq('no new start was needed', m.resets, 1))

# ---------------------------------------------------------------- failures
@scene()
def no_transmission(m):
    def freeze(n): m.frozen = True; m.freezes = n; m.net(m.pump, [frame(i, 100, PEER) for i in range(5)])
    def check(): t = again(m, 'a frame is not sent'); ok('it is started again, less and less often', len(t) == 3 and t[0] < 10 and 20 <= t[1] - t[0] < 30 and 40 <= t[2] - t[1] < 50, t)
    def later(): t = again(m, 'a frame is not sent')[3:]; ok('another time, a while later', len(t) == 2 and 20 <= t[1] - t[0] < 30, t)
    t = do(m, max(talk(m, 1 * S, 'before'), 3 * S), 0, lambda: freeze(2)); [m.at(k * S, m.net, m.pump, [frame(k, 100, PEER)], 5) for k in range(12, 300, 3)]; [m.at(5 * S + k * MS, m.net, m.out, frame(k, 100, PEER)) for k in range(2000)]
    for k in range(130, 300, 5): m.at(k * S, m.arrive, frame(k))
    do(m, 120 * S, 0, check, linked(m)); t = do(m, 200 * S, 0, lambda: freeze(1)); return talk(m, do(m, 300 * S, 0, later, linked(m)), 'afterwards')
@scene()
def no_reception(m):
    def choke(): m.arrive(frame(1, 5000), 0, 1, 1); m.choked = True
    m.at(3 * S, choke); [m.at(3 * S + i * 100 * MS, m.arrive, frame(i)) for i in range(1, 50)]
    return talk(m, do(m, 12 * S, 0, lambda: eq('it is started again', len(again(m, 'nothing is received')), 1), linked(m)), 'afterwards')
@scene('nobody_answers')
@scene('nobody_answers_any_more')
@scene('nobody_was_asked')
def nobody_answers(m):
    def deafen(on=True): m.deaf = m.answers = on
    name = sys.argv[1]; asked = name != 'nobody_was_asked'; t = 0
    if name != 'nobody_answers': t = do(m, talk(m, 1 * S, 'before'), 20 * S, m.unplug, m.plug) - 20 * S + 2700 * MS # both directions work, then the cable is pulled
    m.at(t, deafen); [m.at(t + k * 5 * S, m.net, m.pump, [frame(k, 100, PEER)], 5) for k in range(1, 20 if asked else 3)]
    def check(): r = again(m, 'nobody answers'); ok('the PHY is started again, but not too soon' if asked else 'that is no fault', len(r) == asked and (not r or 45 <= r[0] - t / 1e9 < 50), r)
    return talk(m, do(m, t + 100 * S, 0, check, linked(m), lambda: deafen(False)), 'afterwards') if asked else do(m, t + 100 * S, 0, check)
@scene()
def alone(m):
    """A network without anybody who answers, for a day: that is no reason to start the adapter all the time."""
    for k in range(1, 24 * 60): m.at(k * 60 * S, m.net, m.pump, [frame(k, 100, PEER)], 3)
    return talk(m, do(m, 86400 * S, 0, lambda: ok('it is seldom started again', 3 < len(again(m, 'nobody answers')) < 160, len(again(m, 'nobody answers'))), linked(m)), 'afterwards')
@scene()
def controller_blind(m):
    def blind(): m.blind = True; m.follow()
    t = do(m, 2 * S, 1 * S, linked(m), blind, linked(m, 'the controller does not see the link any more', 0)); return talk(m, do(m, 16 * S, 0, linked(m), lambda: eq('the PHY was started again', m.phy_resets, 1)), 'afterwards')
@scene()
def vanished(m):
    def vanish(): m.gone = True
    return do(m, 3 * S, 10 * S, vanish, linked(m, 'no link', 0), lambda: eq('it says so, once', len(again(m, 'does not answer any more')), 1), lambda: eq('nothing can be sent', m.out(frame(1)), -1), lambda: eq('no strange numbers', m.state()['dropped'], 0), knows(m, 'any more'))
@scene(dead_registers=True)
def never_there(m): return do(m, 100 * S, 0, lambda: eq('not offered', m.state()['known'], 0), lambda: ok('it says so, once', len(m.lines) == 3 and m.said('does not answer any more'), m.lines))
@scene()
def no_adapter(m): m.gone = True; return do(m, 1 * S, 0, lambda: eq('not offered', m.state()['known'], 0), lambda: ok('it says so', m.said('no adapter'), m.lines), m.lib.shim_stop)
@scene()
def no_memory(m):
    for p in range(PAGES): m.used[p] = p % 100 != 0
    return do(m, 100 * S, 0, lambda: eq('not offered', m.state()['known'], 0), lambda: ok('it says so', m.said('cannot be used'), m.lines), m.lib.shim_stop)

# ---------------------------------------------------------------- a chip of its own (I210), and the end
@scene('queues', gen=0)
@scene('queues_without_msi', gen=0, msi=False)
@scene('queues_network_boot', gen=0, network_boot=True)
def queues(m):
    t = talk(m, do(m, 4 * S, 0, linked(m), lambda: eq('it was reset', m.resets, 1)), 'gigabit'); t = do(m, t, 2700 * MS, m.unplug, linked(m, 'pulled out', 0), m.plug, linked(m, 'plugged in again')); return talk(m, t, 'plugged in again')
@scene(gen=0, flash='busy')
def endless_reset(m): return do(m, 100 * S, 0, lambda: eq('not offered', m.state()['known'], 0), lambda: ok('it says so', m.said('the reset does not end'), m.lines))
@scene('end')
@scene('end_while_starting', asleep=True)
@scene('end_after_the_reset')
def end(m):
    at = 20 if 'reset' in sys.argv[1] else 310
    busy = [frame(i, 1514, PEER) for i in range(3000)]; m.at(100 * MS, m.net, m.pump, busy); [m.at(300 * MS + i * 13_000, m.arrive, frame(i, 1514)) for i in range(3000)]; before = []; m.at(at * MS, m.net, m.lib.shim_stop); m.at((at + 1) * MS, lambda: before.append((bytes(m.mem), m.resets, len(m.sent))))
    return do(m, 400 * MS, 20 * S, lambda: ok('no access to memory after the end', bytes(m.mem) == before[0][0]), lambda: ok('the chip is left alone', m.resets - before[0][1] < 2 and len(m.sent) == before[0][2], (m.resets, len(m.sent), before[0][1:])), lambda: eq('switched off', (m.master_on(), m.ims, m.v['RCTL'] & 2, m.v['TCTL'] & 2), (0, 0, 0, 0)), lambda: eq('the management engine knows', m.v['CTRL_EXT'] >> 28 & 1, int(sys.argv[1] != 'end')), linked(m, 'no link', 0))

if __name__ == '__main__': main(Chip)
