"""Reads the tests out of a CMakeLists.txt, so the numbers a project expects are taken from the project itself. Knows only what libjpeg-turbo writes there."""
import re

WORD = re.compile(r'"((?:[^"\\]|\\.)*)"|([^\s()"]+)|([()])', re.S)

def commands(text):
    text = re.sub(r'(?m)^\s*#.*$', '', text); i = 0; out = []
    for m in iter(lambda: re.compile(r'\s*(\w+)\s*\(').match(text, i), None):
        depth = 1; i = m.end(); a = []
        while depth:
            w = WORD.search(text, i); i = w.end()
            if w[3]: depth += 1 if w[3] == '(' else -1; a += [('p', w[3])] if depth else []
            else: a.append(('q', w[1]) if w[1] is not None else ('w', w[2]))
        rest = re.compile(r'[ \t]*#[^\n]*').match(text, i); i = rest.end() if rest else i
        out.append((m[1].lower(), a))
    return out

class Reader:
    def __init__(self, text, **var): self.var = var; self.macros = {}; self.tests = []; self.run(commands(text))
    def fill(self, s):
        while True:
            n = re.sub(r'\$\{([^${}]*)\}', lambda m: self.var.get(m[1], ''), s)
            if n == s: return s
            s = n
    def words(self, args):
        r = []
        for kind, s in args:
            s = self.fill(s); r += [s] if kind == 'q' else [x for x in s.split(';') if x]
        return r
    def true(self, args):
        w = [self.fill(s) for _, s in args]; val = lambda x: self.var.get(x, x)
        def atom():
            x = w.pop(0)
            if x == 'NOT': return not atom()
            if x == '(':
                r = either(); w.pop(0); return r
            if x == 'DEFINED': return w.pop(0) in self.var
            if w and w[0] in ('EQUAL', 'STREQUAL', 'MATCHES', 'GREATER'):
                op, y = w.pop(0), w.pop(0); x = val(x)
                return x == val(y) if op in ('EQUAL', 'STREQUAL') else bool(re.search(y, x)) if op == 'MATCHES' else int(x) > int(y)
            return val(x).upper() not in ('', '0', 'OFF', 'NO', 'FALSE', 'N') and (x in self.var or x.isdigit() or x.upper() in ('ON', 'TRUE', 'YES'))
        def both():
            r = atom()
            while w and w[0] == 'AND': w.pop(0); r = atom() and r
            return r
        def either():
            r = both()
            while w and w[0] == 'OR': w.pop(0); r = both() or r
            return r
        return either()
    def block(self, c, i, start, end):
        depth = 1; k = i + 1
        while depth: depth += (c[k][0] == start) - (c[k][0] == end); k += 1
        return c[i+1:k-1], k
    def run(self, c):
        i = 0
        while i < len(c):
            name, a = c[i]
            if name == 'if':
                body, k = self.block(c, i, 'if', 'endif'); parts = [('if', a, [])]; depth = 0
                for x in body:
                    if not depth and x[0] in ('elseif', 'else'): parts.append((x[0], x[1], [])); continue
                    depth += (x[0] == 'if') - (x[0] == 'endif'); parts[-1][2].append(x)
                for kind, cond, inner in parts:
                    if kind == 'else' or self.true(cond): self.run(inner); break
                i = k; continue
            if name == 'foreach':
                body, k = self.block(c, i, 'foreach', 'endforeach'); w = self.words(a)
                for v in w[1:]: self.var[w[0]] = v; self.run(body)
                i = k; continue
            if name == 'macro':
                body, k = self.block(c, i, 'macro', 'endmacro'); w = self.words(a); self.macros[w[0].lower()] = (w[1:], body); i = k; continue
            if name in self.macros:
                names, body = self.macros[name]; w = [x for kind, s in a for x in ([self.fill(s)] if kind == 'q' else [y for y in self.fill(s).split(';') if y])]
                self.var.update(zip(names, w)); self.var['ARGC'] = str(len(w)); self.var['ARGN'] = ';'.join(w[len(names):]); self.run(body)
            elif name == 'set': w = self.words(a[1:]); w = w[:w.index('CACHE')] if 'CACHE' in w else w; self.var[self.fill(a[0][1])] = ';'.join(w)
            elif name == 'unset': self.var.pop(self.fill(a[0][1]), None)
            elif name == 'string':
                w = self.words(a)
                if w[0] == 'TOUPPER': self.var[w[2]] = w[1].upper()
                elif w[0] == 'TOLOWER': self.var[w[2]] = w[1].lower()
                elif w[:2] == ['REGEX', 'REPLACE']: self.var[w[4]] = re.sub(w[2], w[3], ''.join(w[5:]))
            elif name == 'add_test': w = self.words(a); self.tests.append((w[1], w[3:]))
            i += 1

def jpeg_tests(path):
    text = open(path, encoding='utf-8').read(); text = text[text.index('enable_testing()'):text.index('endif() # WITH_TESTS')]
    r = Reader(text, CPU_TYPE='x86_64', CMAKE_C_COMPILER_ID='Clang', ENABLE_STATIC='1', WITH_ARITH_ENC='1', WITH_ARITH_DEC='1', CMAKE_CURRENT_SOURCE_DIR='.')
    return r.tests

if __name__ == '__main__':
    for n, c in jpeg_tests('third_party/libjpeg-turbo/CMakeLists.txt'): print(n, c)
