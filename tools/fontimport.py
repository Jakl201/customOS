#!/usr/bin/env python3
"""One-time tool: reads a TrueType font and stores its outlines, metrics and kerning as JSON in assets/fonts.

  python tools/fontimport.py sans                      Aileron, as embedded in the Pillow package (CC0)
  python tools/fontimport.py mono FONT.ttf             JetBrains Mono (SIL Open Font License 1.1)
Normal builds do not need this; they start from the JSON files."""
import json, os, struct, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

class TTF:
    def __init__(self, d):
        self.d = d; n = self.u16(4)
        self.t = {d[12+i*16:16+i*16].decode(): struct.unpack('>II', d[20+i*16:28+i*16]) for i in range(n)}
        h = self.t['head'][0]; self.upem = self.u16(h+18); self.long = self.u16(h+50)
        self.n = self.u16(self.t['maxp'][0]+4); self.nh = self.u16(self.t['hhea'][0]+34)
        self.asc, self.desc = self.i16(self.t['hhea'][0]+4), self.i16(self.t['hhea'][0]+6); self.cmap = self._cmap()
    def u16(self, o): return struct.unpack('>H', self.d[o:o+2])[0]
    def i16(self, o): return struct.unpack('>h', self.d[o:o+2])[0]
    def u32(self, o): return struct.unpack('>I', self.d[o:o+4])[0]
    def _cmap(self):
        o = self.t['cmap'][0]; m = {}
        for i in range(self.u16(o+2)):
            s = o + self.u32(o+8+i*8)
            if self.u16(s) == 4:
                c = self.u16(s+6)//2
                for k in range(c):
                    end, st, dl, ro = (self.u16(s+14+k*2), self.u16(s+16+c*2+k*2), self.u16(s+16+c*4+k*2), self.u16(s+16+c*6+k*2))
                    for cp in range(st, end+1):
                        if cp == 0xFFFF: continue
                        g = (cp+dl) & 0xFFFF if not ro else self.u16(s+16+c*6+k*2+ro+(cp-st)*2)
                        if ro and g: g = (g+dl) & 0xFFFF
                        if g: m.setdefault(cp, g)
        return m
    def adv(self, g): return self.u16(self.t['hmtx'][0]+min(g, self.nh-1)*4)
    def outline(self, g):
        """List of contours; a contour is a list of (x, y, on-curve)."""
        l = self.t['loca'][0]; a, b = (self.u32(l+g*4), self.u32(l+g*4+4)) if self.long else (self.u16(l+g*2)*2, self.u16(l+g*2+2)*2)
        if a == b: return []
        o = self.t['glyf'][0]+a; nc = self.i16(o); p = o+10
        if nc < 0: # composite
            out = []
            while True:
                fl, gi = self.u16(p), self.u16(p+2); p += 4
                if fl & 1: dx, dy = self.i16(p), self.i16(p+2); p += 4
                else: dx, dy = struct.unpack('bb', self.d[p:p+2]); p += 2
                m = [1, 0, 0, 1]
                if fl & 8: m[0] = m[3] = self.i16(p)/16384; p += 2
                elif fl & 0x40: m[0], m[3] = self.i16(p)/16384, self.i16(p+2)/16384; p += 4
                elif fl & 0x80: m = [self.i16(p+k*2)/16384 for k in range(4)]; p += 8
                out += [[(round(x*m[0]+y*m[2])+dx, round(x*m[1]+y*m[3])+dy, on) for x, y, on in c] for c in self.outline(gi)]
                if not fl & 0x20: return out
        ends = [self.u16(p+k*2) for k in range(nc)]; p += nc*2; p += 2+self.u16(p); n = ends[-1]+1; fl = []
        while len(fl) < n:
            f = self.d[p]; p += 1; fl.append(f)
            if f & 8: fl += [f]*self.d[p]; p += 1
        def coords(short, same, p):
            v, out = 0, []
            for f in fl:
                if f & short: v += self.d[p] if f & same else -self.d[p]; p += 1
                elif not f & same: v += self.i16(p); p += 2
                out.append(v)
            return out, p
        xs, p = coords(2, 16, p); ys, p = coords(4, 32, p); pts = [(x, y, f & 1) for x, y, f in zip(xs, ys, fl)]
        return [pts[s:e+1] for s, e in zip([0]+[e+1 for e in ends[:-1]], ends)]
    # ---- kerning: pair adjustment lookups of GPOS ----
    def _cov(self, o):
        if self.u16(o) == 1: return {self.u16(o+4+i*2): i for i in range(self.u16(o+2))}
        r = {}
        for i in range(self.u16(o+2)):
            a, b, s = self.u16(o+4+i*6), self.u16(o+6+i*6), self.u16(o+8+i*6)
            for g in range(a, b+1): r[g] = s+g-a
        return r
    def _cls(self, o):
        if self.u16(o) == 1: st = self.u16(o+2); return {st+i: self.u16(o+6+i*2) for i in range(self.u16(o+4))}
        r = {}
        for i in range(self.u16(o+2)):
            for g in range(self.u16(o+4+i*6), self.u16(o+6+i*6)+1): r[g] = self.u16(o+8+i*6)
        return r
    def kern(self, glyphs):
        if 'GPOS' not in self.t: return {}
        o = self.t['GPOS'][0]; ll = o+self.u16(o+8); out = {}
        for i in range(self.u16(ll)):
            lk = ll+self.u16(ll+2+i*2); ty = self.u16(lk)
            for k in range(self.u16(lk+4)):
                s = lk+self.u16(lk+6+k*2); t = ty
                if t == 9: t = self.u16(s+2); s += self.u32(s+4)
                if t != 2: continue
                f1, f2 = self.u16(s+4), self.u16(s+6); n1, n2 = bin(f1).count('1'), bin(f2).count('1')
                if not f1 & 4: continue
                at = bin(f1 & 3).count('1')*2; cov = self._cov(s+self.u16(s+2))
                if self.u16(s) == 1:
                    for g, ix in cov.items():
                        ps = s+self.u16(s+10+ix*2)
                        for q in range(self.u16(ps)):
                            r = ps+2+q*(2+2*(n1+n2)); v = self.i16(r+2+at)
                            if v and g in glyphs and self.u16(r) in glyphs: out.setdefault((g, self.u16(r)), v)
                else:
                    c1, c2 = self._cls(s+self.u16(s+8)), self._cls(s+self.u16(s+10)); m2 = self.u16(s+14)
                    for g in cov:
                        if g not in glyphs: continue
                        for h in glyphs:
                            v = self.i16(s+16+(c1.get(g, 0)*m2+c2.get(h, 0))*2*(n1+n2)+at)
                            if v: out.setdefault((g, h), v)
        return out

def export(f, chars, name, licence):
    g2c = {}
    for c in sorted(chars):
        if c in f.cmap: g2c.setdefault(f.cmap[c], c)
    o = f.t['OS/2'][0]; glyphs = {}
    for c in sorted(chars):
        if c in f.cmap: g = f.cmap[c]; glyphs[c] = [f.adv(g), [[v for p in k for v in p] for k in f.outline(g)]]
    kern = {'%d,%d' % (g2c[a], g2c[b]): v for (a, b), v in sorted(f.kern(set(g2c)).items())}
    p = os.path.join(ROOT, 'assets', 'fonts', name + '.json')
    with open(p, 'w', encoding='utf-8', newline='\n') as out:
        out.write('{"licence": %s,\n"upem": %d, "ascent": %d, "descent": %d, "xheight": %d, "capheight": %d,\n"kern": %s,\n"glyphs": {\n' % (json.dumps(licence), f.upem, f.asc, f.desc, f.i16(o+86), f.i16(o+88), json.dumps(kern, separators=(',', ':'))))
        out.write(',\n'.join('"%d": %s' % (c, json.dumps(v, separators=(',', ':'))) for c, v in glyphs.items()) + '}}\n')
    print(name, len(glyphs), 'glyphs', len(kern), 'kerning pairs', os.path.getsize(p), 'bytes; digits', {f.adv(f.cmap[c]) for c in range(48, 58)}, 'x-height', f.i16(o+86), 'caps', f.i16(o+88), 'asc', f.asc, f.desc)

if __name__ == '__main__':
    if sys.argv[1] == 'sans':
        from PIL import ImageFont
        export(TTF(ImageFont.load_default(20).path.getvalue()), set(range(32, 0x2300)) | {0xFB01, 0xFB02}, 'sans', 'Aileron 1.102 by Sora Sagano, dotcolon.net. CC0 1.0 Universal: no rights reserved.')
    else:
        want = set(range(32, 127)) | set(range(0xA0, 0x180)) | set(range(0x2010, 0x2028)) | set(range(0x2190, 0x219A)) | {0x2030, 0x2039, 0x203A, 0x20AC, 0x2122, 0x2212, 0x2248, 0x2260, 0x2264, 0x2265, 0x221A, 0x221E, 0x3C0, 0x2713, 0x2717, 0x25CF, 0x25CB, 0x25A0, 0x25B2, 0x25B6, 0x25BC, 0x25C0, 0x25C6, 0x276F, 0x279C, 0xFFFD, 0x3BB, 0x3BC}
        export(TTF(open(sys.argv[2], 'rb').read()), want, 'mono', 'Copyright 2020 The JetBrains Mono Project Authors (https://github.com/JetBrains/JetBrainsMono). SIL Open Font License 1.1, see OFL.txt.')
