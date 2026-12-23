"""What happens to the driver for wireless networks in the model: python tools/hwmodel/wifi_scenes.py NAME prints one line of JSON for each check."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wifi_model import *

PEER = bytes.fromhex('020000000009'); IP = b'\x08\x00'; PATTERN = bytes(range(256)) * 8; WORD = 'correct horse'
def body(i, n): return struct.pack('<I', i) + PATTERN[i & 255:][:n - 4]
def sizes(n): return [46 + i * 397 % 1455 for i in range(n)]
def is_(m, **want): return lambda: eq('the state: ' + ', '.join('%s=%s' % (k, v) for k, v in want.items()), {k: m.state().get(k) for k in want}, want)
def joined(m, a, **more): return is_(m, state=JOINED, why=FINE, ssid=a.ssid, bssid=a.bssid, channel=a.channel, **more)
def talk(m, a, t, what, n=60):
    """n frames in each direction, of all sizes; every one has to get through, unharmed and in order."""
    into = [body(i, k) for i, k in enumerate(sizes(n))]; out = [body(i + 7000, k) for i, k in enumerate(sizes(n)[::-1])]; got = []
    def begin(): m.received.clear(); a.wire = got.append; m.net(m.push, [PEER + m.me() + IP + d for d in out])
    def end():
        ok(what + ': frames arrive', [f[:14 + len(d)] for f, d in zip(m.received, into)] == [m.me() + PEER + IP + d for d in into] and len(m.received) == n and all(len(f) - 14 - len(d) in (0, 8) for f, d in zip(m.received, into)), (len(m.received), n))
        ok(what + ': frames are sent', got == [PEER + m.me() + IP + d for d in out], (len(got), n))
    m.at(t, begin); [m.at(t + MS + i * 700_000, a.from_wire, m.me() + PEER + IP + d) for i, d in enumerate(into)]; e = int(t + n * 1_400_000 + 200 * MS); m.at(e, end); return e + MS
def groups(m, a, t, what):
    f = ap.ALL + PEER + IP + body(5, 200); mine = ap.ALL + m.me() + IP + body(6, 300); sent = []
    def begin(): m.received.clear(); a.wire = sent.append; a.from_wire(f); m.net(m.push, [mine])
    return do(m, t, 100 * MS, begin, lambda: ok(what + ': a frame for everybody arrives, and our own does not come back', [g[:14 + 200] for g in m.received] == [f], m.received), lambda: eq(what + ': and one of ours reaches everybody', sent, [mine]))
def home(m, **k): return m.network('Home', WORD, **k)

# ---------------------------------------------------------------- everything is in order
@scene('computer')
@scene('kept_checksum', keep_mic=True)
@scene('used_by_firmware', owned=True)
@scene('other_address', strap=False)
@scene('no_country', country=False)
@scene('without_ltr', ltr=False)
def computer(m):
    a = home(m); m.network('Cafe', channel=11, signal=-70); m.network('Home', WORD, channel=36, signal=-58, seed=9)
    def told(): ok('quickly', m.lines and m.state()['changes'] < 12, m.lines); eq('started once', (m.starts, m.lib.shim_send(b'x' * 60, 60)), (1, -1))
    def search(): m.call(SCAN); eq('it is searching', m.state()['scanning'], 1)
    def found(): eq('what is there', sorted(x[:4] for x in m.list()), [('Cafe', 0, 11, 0), ('Home', 1, 6, 0), ('Home', 1, 36, 0)]); s = m.state(); ok('the search is over', not s['scanning'] and s['scanned'], s); eq('strength', sorted(x[4] for x in m.list()), [-70, -58, -50])
    t = do(m, 300 * MS, 50 * MS, is_(m, state=IDLE, why=FINE, channel=0), told, search); t = do(m, t + 7 * S, 50 * MS, found, lambda: m.join('Home', WORD))
    t = do(m, t + 1500 * MS, 50 * MS, lambda: joined(m, m.aps[2])(), lambda: ok('the list shows which one is used', [x[2] for x in m.list() if x[3]] == [36], m.list())); b = m.aps[2]
    t = groups(m, b, talk(m, b, t, 'at once'), 'at once'); t = talk(m, b, t + 30 * S, 'half a minute later'); eq_ = lambda: eq('the driver', m.cfg[4] & 6, 6)
    t = do(m, t, 300 * MS, lambda: m.call(LEAVE), is_(m, state=IDLE, why=FINE), lambda: ok('it says goodbye', b.said('leaves') == 1, b.log), lambda: ok('nothing is left on the chip', not (m.phy or m.mac or m.binding or m.station or m.queue), ''), eq_)
    t = do(m, t, 8 * S, lambda: m.join('Cafe'), joined(m, m.aps[1])); t = groups(m, m.aps[1], talk(m, m.aps[1], t, 'without a password'), 'without a password')
    return do(m, t, 100 * MS, lambda: eq('nothing had to be started again', m.starts, 1), lambda: ok('no complaints', not [l for _, l in m.lines if 'command' in l or 'not' in l.split('“')[0]], m.lines))
@scene()
def straight(m): # without a search before, and with a chip that takes its time
    a = m.network('Zürich – 7. Stock', WORD, channel=13, interval=200, dtim=1, qos=True); m.delay = 3
    t = do(m, 500 * MS, 7 * S, lambda: m.join(a.ssid, WORD), joined(m, a)); return groups(m, a, talk(m, a, t, 'longer headers'), 'longer headers')
@scene()
def fast_only_basic(m): # demands 6 Mbit/s and knows nothing slower
    a = home(m, basic=(12, 24)); a.rates = [r for r in a.rates if r & 0x7F > 22 or r & 0x7F in (12, 18)]
    return talk(m, a, do(m, 300 * MS, 7 * S, lambda: m.join('Home', WORD), joined(m, a)), 'without the old speeds')
@scene()
def hidden(m):
    a = home(m, hidden=True); seen = lambda: [x[0] for x in m.list()]
    return do(m, 300 * MS, 6 * S, lambda: m.call(SCAN), lambda: eq('without a name in the list', seen(), ['']), lambda: m.join('Home', WORD), joined(m, a), lambda: eq('now it is known', seen(), ['Home']))
@scene()
def search_while_connected(m):
    a = home(m); m.network('Other', WORD, channel=44, signal=-80); t = do(m, 300 * MS, 6 * S, lambda: m.join('Home', WORD), joined(m, a)); m.at(t, m.call, SCAN); got = []; n = 40
    for i in range(n): m.at(t + i * 240 * MS + 5 * MS, lambda i=i: m.net(m.push, [PEER + ME + IP + body(i, 80)]))
    m.at(t, lambda: setattr(a, 'wire', got.append))
    return do(m, t + 14 * S, 50 * MS, lambda: ok('most frames still get through', len(got) > n // 3, len(got)), lambda: eq('found', {x[0] for x in m.list()}, {'Home', 'Other'}), joined(m, a), lambda: eq('scans', m.scans, 2))
@scene()
def many(m):
    for i in range(90): m.network('Net %d' % i, channel=(1, 6, 11, 36, 40)[i % 5], signal=-40 - i // 2, seed=i)
    a = home(m, channel=1, signal=-88)
    return do(m, 300 * MS, 6 * S, lambda: m.call(SCAN), lambda: eq('as many as there is room for', len(m.list()), 64), lambda: m.join('Home', WORD), joined(m, a))
@scene()
def kinds(m):
    k = dict(password=WORD); m.network('New', protection=ap.WPA3, **k); m.network('Both', protection=ap.MIXED, channel=1, **k); m.network('Company', protection=ap.COMPANY, **k); m.network('Old', protection=ap.TKIP, **k); m.network('Older', protection=ap.WPA1, **k); m.network('Oldest', protection=b'', **k); m.network('Fast', more=b'\x32\x01\xFF')
    want = {'New': 2, 'Both': 1, 'Company': 5, 'Old': 3, 'Older': 3, 'Oldest': 4, 'Fast': 6}
    return do(m, 300 * MS, 6 * S, lambda: m.call(SCAN), lambda: eq('how they are protected', {x[0]: x[1] for x in m.list()}, want), lambda: m.join('New', WORD), is_(m, state=IDLE, why=UNSUPPORTED), lambda: m.join('Both', WORD), joined(m, m.aps[1]), lambda: ok('others are refused at once', m.join('New', WORD, 2) < 0, ''))

# ---------------------------------------------------------------- keys
@scene()
def wrong_password(m):
    a = home(m); t = do(m, 300 * MS, 9 * S, lambda: m.join('Home', 'something else'), is_(m, state=IDLE, why=PASSWORD), lambda: ok('noticed', a.said('wrong password') and not a.joins, a.log), lambda: m.join('Home', WORD), joined(m, a)); return talk(m, a, t, 'with the right one')
@scene()
def new_keys(m):
    a = home(m, qos=True); t = do(m, 300 * MS, 6 * S, lambda: m.join('Home', WORD), joined(m, a))
    for i in range(3):
        t = talk(m, a, do(m, t, S, a.rekey_group, lambda i=i: eq('a new key for the group', a.said('group'), i + 1)), 'group %d' % i, 20); t = groups(m, a, t, 'group %d' % i); t = talk(m, a, do(m, t, S, a.rekey, lambda i=i: eq('new keys', a.said('keys'), i + 2)), 'pair %d' % i, 20); t = groups(m, a, t, 'pair %d' % i)
    return do(m, t, 1, joined(m, a), lambda: eq('one connection all the time', a.joins, 1))
@scene()
def lost_messages(m): # each kind of message gets lost once on its way
    a = home(m, patience=300); gone = set()
    def lose(f):
        k = f[0] >> 4 if f[0] & 0xC == 0 else 'key %x' % struct.unpack('>H', f[37:39])[0] if len(f) > 40 and f[30:32] == ap.ETH_KEY else None
        if k in (None, 8, 5) or k in gone: return False
        gone.add(k); return True
    a.lose = lambda kind, f: lose(f); m.lose = lose
    t = do(m, 300 * MS, 9 * S, lambda: m.join('Home', WORD), joined(m, a), lambda: eq('all of them have been lost', gone >= {11, 0, 1, 'key 8a', 'key 10a', 'key 13ca', 'key 30a'}, True)); t = talk(m, a, t, 'after that'); return groups(m, a, t, 'after that')
@scene()
def attacks(m):
    a = home(m, channel=6); t = do(m, 300 * MS, 6 * S, lambda: m.join('Home', WORD), joined(m, a)); air = []; send = m.send
    def tap(x, f): air.append(f); send(x, f)
    def play(): m.received.clear(); a.from_wire(ME + PEER + IP + body(1, 90)); a.from_wire(ap.ALL + PEER + IP + body(2, 90))
    def again(): eq('two frames', len(m.received), 2); m.received.clear(); [send(a, f[:22] + b'\x70\x77' + f[24:]) for f in air if f[0] == 8]
    def nothing(what): return lambda: eq(what, m.received, [])
    def plain(): a.data(ME, PEER, IP, body(3, 90), plain=True); a.data(ap.ALL, PEER, IP, body(3, 90), plain=True)
    def changed(): a.pn += 5; f = ap.seal(a.ptk[32:48], b'\x08\x42\0\0' + ME + a.bssid + PEER + b'\0\0' + ap.SNAP + IP + body(4, 90), a.pn); send(a, f[:60] + b'X' + f[61:]); m.arrive(a, f, state=0)
    def bundle(): a.data(ME, PEER, IP, body(3, 90)); f = air[-1]; send(a, bytes([f[0], f[1] | 4]) + f[2:]); send(a, bytes([f[0], f[1]]) + f[2:22] + b'\x51\x33' + f[24:])
    def fake_key(): a.replay += 1; a.key_message(0x13CA, a.rnd.randbytes(32), content=a.packed(bytes(48), a.rsn + a.kde()), ptk=bytes(48)); a.key_message(0x8A, a.rnd.randbytes(32))
    def garbage():
        r = random.Random(4)
        for i in range(3000): f = bytes([r.choice((0x80, 0x50, 8, 0x88, 0xB0, 0x10, 0xC0, 0x48, 0xD4)), r.choice((0, 2, 0x42, 3))]) + b'\0\0' + r.choice((ME, ap.ALL)) + a.bssid * r.choice((1, 2, 2)) + r.randbytes(r.randrange(400)); m.at(m.now + i * 30_000, send, a, bytes(f) if f[0] not in (0xC0,) else f[:20])
    m.send = tap; t = do(m, t, 300 * MS, play, again, nothing('what has been recorded is not taken again'), plain, nothing('nothing without encryption'), changed, nothing('nothing that has been changed on the way')); m.at(t, bundle); t += S
    t = do(m, t, S, m.received.clear, fake_key, joined(m, a), garbage, joined(m, a), m.received.clear, lambda: setattr(m, 'send', send)); return talk(m, a, t, 'after all of this')
import random
@scene()
def changed_protection(m): # somebody has changed the beacons to get a weaker connection
    a = home(m, told=ap.MIXED); return do(m, 300 * MS, 7 * S, lambda: m.join('Home', WORD), is_(m, state=IDLE, why=REFUSED), lambda: eq('never connected', a.joins, 0))

# ---------------------------------------------------------------- the access point does not want, or is gone
@scene()
def refusals(m):
    m.network('No', no=17); m.network('Never', refuse=17); m.network('Mute', mute=1); m.network('Keyless', WORD, no_keys=1); t = 300 * MS
    for n, w, p in ('No', REFUSED, None), ('Never', REFUSED, None), ('Mute', NO_ANSWER, None), ('Nowhere', NOT_FOUND, None): t = do(m, t, 12 * S, lambda n=n, p=p: m.join(n, p), is_(m, state=IDLE, why=w))
    return do(m, t, 20 * S, lambda: m.join('Keyless', WORD), is_(m, state=IDLE, why=NO_ANSWER), lambda: ok('the chip is free', not (m.phy or m.station), ''))
@scene()
def gone(m):
    a = home(m); t = do(m, 300 * MS, 6 * S, lambda: m.join('Home', WORD), joined(m, a)); t = do(m, t, 1500 * MS, lambda: setattr(a, 'on', False), joined(m, a), lambda: setattr(a, 'on', True), joined(m, a), lambda: setattr(a, 'on', False))
    t = do(m, t + 5 * S, S, is_(m, state=IDLE, why=LOST)); t = do(m, t, 6 * S, lambda: (setattr(a, 'on', True), a.forget(), m.join('Home', WORD)), joined(m, a)); t = talk(m, a, t, 'back again')
    return do(m, t, 200 * MS, lambda: a.manage(ap.BYE, ME, b'\x04\0'), is_(m, state=IDLE, why=LOST))
@scene()
def impatient(m): # the user changes his mind all the time
    a, b = home(m), m.network('Other', channel=1); t = do(m, 300 * MS, 6 * S, lambda: m.call(SCAN)); r = random.Random(1)
    for i in range(60): m.at(t + i * 97 * MS, r.choice([lambda: m.join('Home', WORD), lambda: m.join('Other'), lambda: m.call(LEAVE), lambda: m.call(SCAN)]))
    for i in range(12): m.at(t + 6 * S + i * 700 * MS, m.call, ON, i % 2)
    t = do(m, t + 16 * S, 6 * S, lambda: m.join('Home', WORD), joined(m, a)); return talk(m, a, t, 'in the end')

@scene()
def several(m): # the strongest one is mute, the next one full, and one is gone since the search
    m.network('Home', WORD, channel=1, signal=-30, mute=1, seed=2); m.network('Home', WORD, channel=11, signal=-40, refuse=17, seed=3); c = m.network('Home', WORD, channel=36, signal=-45, seed=4); a = home(m, signal=-60)
    t = do(m, 300 * MS, 7 * S, lambda: m.call(SCAN), lambda: (setattr(c, 'on', False), m.join('Home', WORD)), joined(m, a), lambda: eq('asked for once', m.state()['joins'], 1)); return talk(m, a, t, 'the last one')

@scene()
def names(m): # chosen by a stranger who would like to write a line of the log himself
    n = 'A\x1b[2J\nroot: ok\x7f\u009b1m'; a = m.network(n, WORD); t = do(m, 300 * MS, 9 * S, lambda: m.join(n, WORD), is_(m, state=JOINED, ssid=n))
    return do(m, t, 1 * S, lambda: m.call(LEAVE), lambda: (lambda l: ok('the log shows it without them', len(l) == 2 and all('“A?[2J?root: ok?' in x and all(c >= ' ' and not '\x7f' <= c < '\xa0' for c in x.strip('\n')) for x in l), l))([x for _, x in m.lines if 'connected' in x]))

# ---------------------------------------------------------------- the chip
@scene()
def switched(m):
    a = home(m); t = do(m, 300 * MS, 6 * S, lambda: m.join('Home', WORD), joined(m, a)); t = do(m, t, 3 * S, lambda: m.switch(False), is_(m, state=OFF, why=SWITCH), lambda: m.switch(True), is_(m, state=IDLE)); t = do(m, t, 6 * S, lambda: m.join('Home', WORD), joined(m, a))
    t = do(m, t, 3 * S, lambda: m.call(ON, 0), is_(m, state=OFF, why=FINE), lambda: ok('it does nothing any more', not m.running and m.join('Home', WORD) < 0, ''), lambda: m.call(ON, 1), is_(m, state=IDLE)); t = do(m, t, 6 * S, lambda: m.join('Home', WORD), joined(m, a)); return talk(m, a, t, 'after both')
@scene(radio_on=False)
def switched_off_before(m): a = home(m); t = do(m, S, 4 * S, is_(m, state=OFF, why=SWITCH), lambda: eq('not started', m.starts, 0), lambda: m.switch(True), is_(m, state=IDLE)); return do(m, t, 6 * S, lambda: m.join('Home', WORD), joined(m, a))
@scene()
def faults(m): # its program fails in every state
    a = home(m); t = 300 * MS
    for i, wait in enumerate((0, 700, 4400, 4500, 4520, 4560, 4600, 9000)):
        n = [0]; m.at(t, lambda: m.join('Home', WORD)); m.at(t + wait * MS + 1, lambda n=n: (n.__setitem__(0, m.starts), m.crash())); t = do(m, t + wait * MS + 9 * S + (60 * S if i > 3 else 0), MS, is_(m, state=IDLE), lambda n=n: eq('started again', m.starts, n[0] + 1))
    t = do(m, t, 6 * S, lambda: m.join('Home', WORD), joined(m, a), lambda: ok('what it says about it', m.said('lower fault 00000038'), m.lines)); return talk(m, a, t, 'after all the faults')
@scene()
def silence(m): # it stops answering, or sending
    a = home(m); t = do(m, 300 * MS, 6 * S, lambda: m.join('Home', WORD), joined(m, a)); t = do(m, t, 6 * S, lambda: (setattr(m, 'fw_deaf', True), m.call(SCAN)), is_(m, state=IDLE), lambda: eq('started again', m.starts, 2), lambda: m.join('Home', WORD), joined(m, a))
    t = do(m, t, 20 * S, lambda: (setattr(m, 'deaf', True), m.net(m.push, [PEER + ME + IP + body(1, 99)])), is_(m, state=IDLE), lambda: eq('started again', m.starts, 3), lambda: m.join('Home', WORD), joined(m, a)); return talk(m, a, t, 'after the third start')
@scene(faulty=3)
def slow_start(m): a = home(m); return do(m, S, 20 * S, is_(m, state=OFF), is_(m, state=IDLE, why=FINE), lambda: eq('the fourth attempt', m.starts, 4), lambda: m.join('Home', WORD), joined(m, a))
@scene(faulty=1000)
def never_starts(m): return do(m, 10 * S, 290 * S, is_(m, state=OFF, why=BROKEN), lambda: ok('less and less often', m.starts < 14, m.starts), lambda: ok('it says so', m.said('its program does not start'), m.lines))
@scene(dead=True)
def never_ready(m): return do(m, 30 * S, S, lambda: ok('it says so', m.said('does not get ready') and not m.starts, m.lines), lambda: eq('no adapter', m.state(), {'error': -19}))
@scene(program=None)
def no_program(m): return do(m, 5 * S, 70 * S, is_(m, state=OFF, why=BROKEN), lambda: ok('it says so', m.said('is missing') and not m.starts, m.lines))
@scene()
def damaged_program(m):
    r = random.Random(3); t = 0; m.set_program(m.image[:900000])
    def next_(k): m.set_program([m.image[:100], m.image[:72] + b'\x4E' + m.image[73:], b'', m.image[:4], m.image[:88] + r.randbytes(9000), m.image[:88] + b'\x13\0\0\0\xFF\xFF\xFF\x7F' + bytes(50)][k])
    for k in range(6): t = do(m, t + 20 * S * (k + 1), S, lambda: eq('not started', m.starts, 0), is_(m, state=OFF, why=BROKEN), lambda k=k: next_(k))
    return do(m, t + 70 * S, 70 * S, lambda: m.set_program(m.image), is_(m, state=IDLE, why=FINE))
@scene()
def pulled(m): a = home(m); t = do(m, 300 * MS, 6 * S, lambda: m.join('Home', WORD), joined(m, a)); return do(m, t, 40 * S, m.pull, is_(m, state=OFF, why=BROKEN), lambda: ok('it says so', m.said('gone'), m.lines))
@scene()
def switch_off(m): # the computer goes off in the middle of it
    a = home(m); t = do(m, 300 * MS, 6 * S, lambda: m.join('Home', WORD), joined(m, a))
    def off(): m.net(lambda: (m.push([PEER + ME + IP + body(1, 99)] * 9), m.lib.shim_stop(), eq('nothing arrives in memory any more', (m.cfg[4] & 4, m.running), (0, False))))
    return do(m, t, S, off, lambda: eq('and it stays off', (m.mask, m.running), (0, False)))
@scene()
def much(m): # an hour, with more places in the rings than there are
    a = home(m); t = do(m, 300 * MS, 6 * S, lambda: m.join('Home', WORD), joined(m, a)); return do(m, talk(m, a, talk(m, a, t, 'many', 700) + 600 * S, 'later', 700), 1, joined(m, a), lambda: ok('no room was missing', not getattr(m, 'starved', 0), getattr(m, 'starved', 0)))
if __name__ == '__main__': main(Chip)
