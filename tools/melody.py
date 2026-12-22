"""Compose the short piece in /home/Music, so that there is something to listen to. Writes 24 kHz mono 16 bit WAV."""
import array, math, random, struct

RATE = 24000
def bell(buf, at, hz, secs, level):
    """A soft bell: three partials, each fading at its own speed."""
    for mul, amp, life in ((1, 1, 1), (2.005, .3, .5), (3.01, .1, .28)):
        w = 2*math.pi*hz*mul/RATE; r = math.exp(-5.2/(secs*life*RATE)); a = level*amp
        k = 2*r*math.cos(w); q = -r*r; y1, y2 = 0.0, -a*math.sin(w)*1/r; i = int(at*RATE); n = min(len(buf), i + int(secs*life*RATE*1.2))
        for j in range(i, n):
            y = k*y1 + q*y2; y2 = y1; y1 = y; buf[j] += y
def pad(buf, at, hz, secs, level):
    """A quiet sustained tone that swells and fades."""
    n = int(secs*RATE); s = int(at*RATE)
    for det in (-.35, .35):
        w = 2*math.pi*(hz + det)/RATE; k = 2*math.cos(w); y1, y2 = 0.0, -math.sin(w)
        for j in range(min(n, len(buf) - s)):
            y = k*y1 - y2; y2 = y1; y1 = y; buf[s + j] += level*y*math.sin(math.pi*j/n)**1.4
def compose():
    note = lambda n: 440*2**((n - 69)/12)
    beat = .3; bars = [(50, (62, 66, 69, 73, 76, 73, 69, 66)), (47, (59, 62, 66, 69, 74, 69, 66, 62)), (43, (59, 62, 66, 67, 74, 71, 66, 62)), (45, (57, 61, 64, 69, 73, 76, 81, 76))]
    tune = {0: 78, 5: 76, 8: 74, 13: 73, 16: 71, 20: 74, 24: 76, 28: 73}
    total = 2*len(bars)*8*beat + 3.4; buf = array.array('f', bytes(4*int(total*RATE))); rnd = random.Random(7)
    for turn in range(2):
        for b, (bass, arp) in enumerate(bars):
            t = (turn*len(bars) + b)*8*beat
            pad(buf, t, note(bass), 8*beat*1.25, .10); pad(buf, t, note(bass + 12), 8*beat*1.25, .05)
            for i, n in enumerate(arp): bell(buf, t + i*beat + rnd.random()*.012, note(n), 1.5, .10 + .03*(i % 4 == 0))
        if turn:
            for s, n in tune.items(): bell(buf, (len(bars)*8 + s)*beat, note(n + 12), 2.4, .15)
    end = 2*len(bars)*8*beat
    for i, n in enumerate((50, 57, 62, 66, 69, 74)): bell(buf, end + i*.07, note(n), 3.2, .15)
    peak = max(max(buf), -min(buf)); fade = int(.4*RATE); n = len(buf)
    return array.array('h', (int(v/peak*24000*min(1, (n - i)/fade)) for i, v in enumerate(buf)))
def wav():
    d = compose().tobytes()
    return struct.pack('<4sI4s4sIHHIIHH4sI', b'RIFF', 36 + len(d), b'WAVE', b'fmt ', 16, 1, 1, RATE, RATE*2, 2, 16, b'data', len(d)) + d
