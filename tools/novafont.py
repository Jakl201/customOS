"""Builds the outline fonts of Xevyron OS (.nvf) from the JSON files in assets/fonts.

  sans: Aileron (CC0), with heavier weights, accented letters and symbols added here
  mono: JetBrains Mono (OFL 1.1), whose thin cut is brought to regular and bold weight
Weights are made by moving every outline point outwards along the bisector of its neighbours."""
import json, math, os, struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def load(name):
    j = json.load(open(os.path.join(ROOT, 'assets', 'fonts', name + '.json'), encoding='utf-8'))
    g = {int(c): (v[0], [[(k[i], k[i+1], k[i+2]) for i in range(0, len(k), 3)] for k in v[1]]) for c, v in j['glyphs'].items()}
    j['glyphs'] = g; j['kern'] = {tuple(map(int, k.split(','))): v for k, v in j['kern'].items()}
    return j

def embolden(contours, ex, ey):
    out = []
    for c in contours:
        p = [q for i, q in enumerate(c) if (q[0], q[1]) != (c[i-1][0], c[i-1][1])]; n = len(p); r = []
        if n < 3: continue
        for i in range(n):
            (ax, ay, _), (x, y, on), (bx, by, _) = p[i-1], p[i], p[(i+1) % n]
            la, lb = math.hypot(x-ax, y-ay), math.hypot(bx-x, by-y)
            nx, ny, mx, my = -(y-ay)/la, (x-ax)/la, -(by-y)/lb, (bx-x)/lb
            d = 1 + nx*mx + ny*my
            if d < .35: k = 1/.35*.6; sx, sy = (nx+mx)*k, (ny+my)*k     # very sharp corner: do not shoot out
            else: sx, sy = (nx+mx)/d, (ny+my)/d
            r.append((x+sx*ex, y+sy*ey, on))
        out.append(r)
    return out
def move(cs, dx, dy, sx=1, sy=1): return [[(x*sx+dx, y*sy+dy, on) for x, y, on in c] for c in cs]
def bbox(cs):
    xs = [x for c in cs for x, _, _ in c]; ys = [y for c in cs for _, y, _ in c]
    return min(xs), min(ys), max(xs), max(ys)
def stroke(pts, w):
    """Closed clockwise outline around an open polyline, butt ends, mitred corners."""
    n = len(pts); L, R = [], []
    for i, (x, y) in enumerate(pts):
        d = []
        if i: d.append((x-pts[i-1][0], y-pts[i-1][1]))
        if i < n-1: d.append((pts[i+1][0]-x, pts[i+1][1]-y))
        u = [(-b/math.hypot(a, b), a/math.hypot(a, b)) for a, b in d]
        nx, ny = (u[0] if len(u) == 1 else tuple((a+b)/max(.3, 1+u[0][0]*u[1][0]+u[0][1]*u[1][1]) for a, b in zip(*u)))
        L.append((x+nx*w/2, y+ny*w/2, 1)); R.append((x-nx*w/2, y-ny*w/2, 1))
    return L + R[::-1]
def circle(x, y, r, cw=True):
    pts = []
    for i in range(16):
        a = -math.tau*i/16 if cw else math.tau*i/16; k = 1 if i % 2 == 0 else 1/math.cos(math.tau/16)
        pts.append((x+math.cos(a)*r*k, y+math.sin(a)*r*k, 1 - i % 2))
    return pts

MARKS = {0x300: 'grave', 0x301: 'acute', 0x302: 'circ', 0x303: 'tilde', 0x308: 'dier', 0x30A: 'ring', 0x327: 'ced', 0x30C: 'caron', 0x304: 'macron', 0x328: 'ogon', 0x307: 'dot', 0x306: 'breve', 0x30B: 'dacute'}
def mark(kind, cx, y, w, dot):
    if kind == 'dier': s = 118; return move(dot, cx-s, y) + move(dot, cx+s, y)
    if kind == 'dot': return move(dot, cx, y)
    if kind == 'acute': return [stroke([(cx-42, y-8), (cx+52, y+124)], w)]
    if kind == 'dacute': return [stroke([(cx-100, y-8), (cx-20, y+124)], w), stroke([(cx+40, y-8), (cx+120, y+124)], w)]
    if kind == 'grave': return [stroke([(cx-52, y+124), (cx+42, y-8)], w)]
    if kind == 'circ': return [stroke([(cx-112, y-2), (cx, y+112), (cx+112, y-2)], w)]
    if kind == 'caron': return [stroke([(cx-112, y+118), (cx, y+4), (cx+112, y+118)], w)]
    if kind == 'macron': return [stroke([(cx-120, y+50), (cx+120, y+50)], w)]
    if kind == 'breve': return [stroke([(cx+math.cos(a)*105, y+100+math.sin(a)*92) for a in [math.pi+math.pi*i/14 for i in range(15)]], w)]
    if kind == 'tilde': return [stroke([(cx-140+280*i/20, y+52+math.sin(i/20*math.tau)*34) for i in range(21)], w)]
    if kind == 'ring': return [circle(cx, y+72, 86), circle(cx, y+72, 86-w*.8, False)]
    if kind == 'ced': return [stroke([(cx+8, 10), (cx-14, -62), (cx+38, -78), (cx+62, -122), (cx+30, -168), (cx-60, -172)], w*.8)]
    if kind == 'ogon': return [stroke([(cx+90, 10), (cx+40, -60), (cx+40, -130), (cx+110, -160)], w*.8)]

def sans(ex, ey):
    import unicodedata
    j = load('sans'); m = load('mono'); G = {}; xh, cap = j['xheight'], j['capheight']
    k = xh/(xh+2*ey)
    # signs and dashes made from the plus sign, the hyphen and the full stop: they share the weight of the letters
    plus, stop = j['glyphs'][43][1], j['glyphs'][46][1]; bar = lambda x0, x1, y: [(x1, y-28, 1), (x0, y-28, 1), (x0, y+28, 1), (x1, y+28, 1)]
    turned = [[(290+(x-290-y+315)*.58, 315+(x-290+y-315)*.58, on) for x, y, on in c] for c in plus]
    extra = {0x2212: (580, [bar(80, 500, 315)]), 0xD7: (580, turned), 0xF7: (580, [bar(80, 500, 315)] + move(stop, 290-101*.86, 465-50*.86, .86, .86) + move(stop, 290-101*.86, 165-50*.86, .86, .86)),
             0x2013: (560, [bar(40, 520, 283)]), 0x2014: (900, [bar(40, 860, 283)]), 0xB7: (220, move(stop, 0, 250))}
    for c, v in extra.items(): j['glyphs'].setdefault(c, v)
    for c, (adv, cs) in j['glyphs'].items(): G[c] = (adv + ex*1.5, move(embolden(cs, ex, ey), ex*.75, ey*k, 1, k))
    w = 74 + ex*1.7; b = bbox(G[ord('.')][1]); dot = move(G[ord('.')][1], -(b[0]+b[2])/2, -b[1])
    di = bbox(G[ord('i')][1])[3]
    for c in range(0xC0, 0x180):
        if c in G: continue
        d = unicodedata.decomposition(chr(c)).split()
        if len(d) != 2 or int(d[1], 16) not in MARKS or int(d[0], 16) not in G: continue
        base = int(d[0], 16); kind = MARKS[int(d[1], 16)]; adv, cs = G[base]
        if base == ord('i') and kind not in ('ced', 'ogon'): top = max(range(len(cs)), key=lambda i: bbox([cs[i]])[1]); cs = [q for i, q in enumerate(cs) if i != top]
        x0, _, x1, y1 = bbox(cs); up = 40 if chr(base).isupper() else 76
        y = (cap if chr(base).isupper() else xh) + up
        if kind == 'dier' and not chr(base).isupper(): y = di - bbox(dot)[3]
        G[c] = (adv, cs + mark(kind, (x0+x1)/2, y, w, dot))
    e2, s = 24+ex, .965                                                 # everything else comes from the mono face, proportionally spaced
    for c, (adv, cs) in m['glyphs'].items():
        if c in G or c > 0xFFFF or not cs: continue
        q = move(embolden(cs, e2, e2*.9), 0, 0, s, s); x0, _, x1, _ = bbox(q)
        G[c] = (x1-x0+110, move(q, 55-x0, 0))
    G[0xA0] = G[32]; G[0x2009] = (G[32][0]*.55, []); G[0x2022] = (420, [circle(210, 300, 95+ex*.5)])
    kern = {p: v for p, v in j['kern'].items()}
    return dict(glyphs=G, kern=kern, asc=970, desc=-230, xh=xh, cap=round((cap+2*ey)*k), mono=0)
def mono(e):
    m = load('mono'); xh = m['xheight']; ey = e*.92; k = xh/(xh+2*ey); G = {}
    kx = 1 - e*.0009
    for c, (adv, cs) in m['glyphs'].items(): G[c] = (600, move(embolden(cs, e, ey), 300*(1-kx), ey*k, kx, k))
    G[32] = G[0xA0] = (600, [])
    return dict(glyphs=G, kern={}, asc=1020, desc=-300, xh=xh, cap=round((m['capheight']+2*ey)*k), mono=600)

FACES = {'light': lambda: sans(-13, -11), 'regular': lambda: sans(4, 2), 'medium': lambda: sans(14, 8), 'semibold': lambda: sans(24, 14), 'bold': lambda: sans(36, 20),
         'mono': lambda: mono(24), 'monobold': lambda: mono(40)}

def pack(f):
    data, recs = [], b''
    for c in sorted(f['glyphs']):
        adv, cs = f['glyphs'][c]; recs += struct.pack('<HHI', c, max(0, round(adv)), len(data)); data.append(len(cs))
        for k in cs:
            data.append(len(k))
            for x, y, on in k: data += [(round(x) << 1 | on), round(y)]
    kern = b''.join(struct.pack('<HHhH', a, b, v, 0) for (a, b), v in sorted(f['kern'].items()))
    return struct.pack('<4sHHhhhhhHI', b'NVF1', len(f['glyphs']), len(f['kern']), 1000, f['asc'], f['desc'], f['xh'], f['cap'], f['mono'], len(data)) + recs + kern + struct.pack('<%dh' % len(data), *data)

# ---- rasteriser: exact pixel coverage; user/lib/raster.c does the same inside Xevyron OS ----
def flatten(k):
    n = len(k); pts = []; 
    for i in range(n):                                                  # insert the implied on-curve points
        x, y, on = k[i]; pts.append((x, y, on)); a, b, o2 = k[(i+1) % n]
        if not on and not o2: pts.append(((x+a)/2, (y+b)/2, 1))
    s = next(i for i, p in enumerate(pts) if p[2]); pts = pts[s:]+pts[:s]+[pts[s]]; out = [pts[0][:2]]; i = 1
    while i < len(pts):
        if pts[i][2]: out.append(pts[i][:2]); i += 1; continue
        (x0, y0), (x1, y1, _), (x2, y2, _) = out[-1], pts[i], pts[i+1]
        for t in range(1, 9): t /= 8; u = 1-t; out.append((u*u*x0+2*u*t*x1+t*t*x2, u*u*y0+2*u*t*y1+t*t*y2))
        i += 2
    return out
def raster(cs, sx, sy, ox, oy, w, h):
    """Coverage 0..1, y down; (ox, oy) is the position of the glyph origin in pixels."""
    a = [0.0]*((w+2)*h)
    for k in cs:
        p = [(ox+x*sx, oy-y*sy) for x, y in flatten(k)]
        for (x0, y0), (x1, y1) in zip(p, p[1:]):
            if y0 == y1: continue
            d = 1.0
            if y0 > y1: x0, y0, x1, y1, d = x1, y1, x0, y0, -1.0
            m = (x1-x0)/(y1-y0); x = x0
            if y0 < 0: x -= y0*m; y0 = 0
            for y in range(int(y0), min(h, math.ceil(y1))):
                dy = min(y+1, y1)-max(y, y0); xn = x+m*dy; dd = dy*d; l, r = min(max(min(x, xn), 0), w), min(max(max(x, xn), 0), w); li = int(l); q = y*(w+2)
                if r <= li+1: f = (l+r)/2-li; a[q+li] += dd*(1-f); a[q+li+1] += dd*f
                else:
                    cols = range(li, math.ceil(r)); pv = 0.0
                    tot = [((c+1-l)**2 - max(0, c+1-r)**2)/2/(r-l) for c in cols]   # area right of the edge up to each column
                    for i, c in enumerate(cols): cov = tot[i]-(tot[i-1] if i else 0); a[q+c] += dd*(cov-pv); pv = cov
                    a[q+cols[-1]+1] += dd*(1-pv)
                x = xn
    out = []
    for y in range(h):
        s = 0.0
        for x in range(w): s += a[y*(w+2)+x]; out.append(min(1.0, abs(s)))
    return out

def kernel_header():
    """8x16 console font and the logo for the boot screen, both as 8-bit coverage."""
    f = FACES['mono'](); out = "/* generated by tools/novafont.py */\n#pragma once\nstatic const unsigned char font8x16[95][128] = {\n"; s = 13.333/1000
    for c in range(32, 127):
        cs = f['glyphs'][c][1]
        out += "{" + ",".join(str(round(255*v**.85)) for v in raster(cs, s, s*7/(f['xh']*s), 0, 12, 8, 16)) + "},\n"
    n = 104; r = n/2-1; k = r*.16; c = n/2
    star = [(c, c-r, 1), (c+k, c-k, 0), (c+r, c, 1), (c+k, c+k, 0), (c, c+r, 1), (c-k, c+k, 0), (c-r, c, 1), (c-k, c-k, 0)]
    return out + "};\n#define LOGO_W %d\n#define LOGO_H %d\nstatic const unsigned char logo[] = {%s};\n" % (n, n, ",".join(str(round(255*v)) for v in raster([star], 1, -1, 0, 0, n, n)))

if __name__ == '__main__':  # preview sheet: python tools/novafont.py out.png
    import sys
    from PIL import Image
    W, H = 1180, 900; im = Image.new('RGB', (W, H), (255, 255, 255)); px = im.load(); y = 4
    lines = ["Finder  File  Edit  View  Go  Window  Help   Tue 22 Dec  16:35   Applications Documents AVATAR Type To", "The quick brown fox jumps over the lazy dog 0123456789 äöüß ÄÖÜ éèêñç € § ° µ × ÷ — … • ← → ↑ ↓ ✓ ≤ ≥", "if (x != 0 && y >= 1) return a[i] * 3.14; // #define @foo $bar 'q' \"s\" ^ ~ ` | \\ {a: [1, 2]}"]
    for face, sizes in (('regular', (11, 12, 13, 15)), ('medium', (13,)), ('semibold', (13, 15)), ('bold', (13, 22, 28)), ('light', (48,)), ('mono', (13, 14)), ('monobold', (13,))):
        f = FACES[face](); print(face, len(f['glyphs']), 'glyphs', len(pack(f)), 'bytes')
        for s in sizes:
            for ln in (lines if face.startswith('mono') else lines[:2 if s < 20 else 1]):
                pen = 8.0; asc = round(s*f['asc']/1000); dark = face == 'medium'
                prev = None
                for ch in ln:
                    adv, cs = f['glyphs'].get(ord(ch), f['glyphs'][ord('?')])
                    if prev: pen += f['kern'].get((prev, ord(ch)), 0)*s/1000
                    prev = ord(ch)
                    if cs:
                        x0, y0, x1, y1 = bbox(cs); ph = round((pen-math.floor(pen))*4)/4; gx = math.floor(pen); w = math.ceil(x1*s/1000+ph)+2-math.floor(x0*s/1000); ox = -math.floor(x0*s/1000)+ph; h = math.ceil((y1-y0)*s/1000)+3; oy = math.ceil(y1*s/1000)+1
                        xh = round(f['xh']*s/1000)/(f['xh']*s/1000) if s < 20 else 1
                        for i, v in enumerate(raster(cs, s/1000, s/1000*xh, ox, oy, w, h)):
                            X, Y = gx-int(ox-ph)+i % w, y+asc-oy+i//w
                            if v > .004 and X < W and 0 <= Y < H: q = round(255*(1-v**.88)); px[X, Y] = (min(px[X, Y][0], q),)*3
                    pen += adv*s/1000
                y += round(s*1.3)
            y += 3
    im.save(sys.argv[1])
