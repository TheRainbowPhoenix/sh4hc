#!/usr/bin/env python3
"""fuzz.py SH4CC_DIR first count: random HolyC programs, the same text in C for the PC's compiler; JIT and -c compared."""
import os, random, subprocess, sys
W, first, count = os.path.abspath(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3])
H = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = '/tmp/hcfuzz%d' % first; os.makedirs(T, exist_ok=True)
INT = {'I8': 'signed char', 'U8': 'unsigned char', 'I16': 'short', 'U16': 'unsigned short', 'I32': 'int', 'U32': 'unsigned', 'I64': 'long long', 'U64': 'unsigned long long'}
class Gen:
    def __init__(s, seed):
        s.r = random.Random(seed); s.h = []; s.c = []
    def out(s, h, c=None): s.h.append(h); s.c.append(h if c is None else c)
    def const(s):
        v = s.r.choice([0, 1, 2, 3, 7, 8, 15, 16, 31, 100, 127, 128, 255, 256, 1000, 32767, 65535, 65536, 0x7fffffff, 0x80000000, 0xffffffff, 0x100000000, 0x123456789abcd, s.r.randrange(1 << 62), s.r.randrange(1 << 20)])
        if s.r.random() < .3: v = -v
        return ('(%d)' % v, '((long long)%dLL)' % v, 'I64')
    def leaf(s):
        if s.r.random() < .3: return s.const()
        n, t = s.r.choice(s.vars)
        if s.r.random() < .15 and s.arr:
            a, at, k = s.r.choice(s.arr); i = s.expr(1)
            return ('%s[(%s)&%d]' % (a, i[0], k - 1), '((%s)%s[(%s)&%d])' % ('unsigned long long' if at == 'U64' else 'long long', a, i[1], k - 1), 'U64' if at == 'U64' else 'I64')
        return (n, '((%s)%s)' % ('unsigned long long' if t == 'U64' else 'long long', n), 'U64' if t == 'U64' else 'I64')
    def expr(s, d):
        if d <= 0 or s.r.random() < .15: return s.leaf()
        k = s.r.random(); a = s.expr(d - 1)
        if k < .08: return ('(-%s)' % a[0], '((long long)-(unsigned long long)%s)' % a[1], 'I64')
        if k < .14: return ('(~%s)' % a[0], '(~%s)' % a[1], a[2])
        if k < .19: return ('(!%s)' % a[0], '((long long)!%s)' % a[1], 'I64')
        if k < .28:
            t = s.r.choice(list(INT))
            return ('(%s)(%s)' % (a[0], t), '((%s)(%s)%s)' % ('unsigned long long' if t == 'U64' else 'long long', INT[t], a[1]), 'U64' if t == 'U64' else 'I64')
        if k < .33 and s.funs:
            f, ps = s.r.choice(s.funs[:2]); av = [s.expr(d - 2) for _ in ps]
            return ('%s(%s)' % (f, ','.join(x[0] for x in av)), '%s(%s)' % (f, ','.join(x[1] for x in av)), 'I64')
        if k < .42:
            n = s.r.randrange(64); op = s.r.choice(['<<', '>>'])
            if s.r.random() < .3:
                b = s.expr(d - 1); return ('(%s%s(%s&63))' % (a[0], op, b[0]), '(%s%s(%s&63))' % (a[1] if op == '>>' else '((%s)((unsigned long long)%s' % ('unsigned long long' if a[2] == 'U64' else 'long long', a[1]), op, b[1]) + ('))' if op == '<<' else ''), a[2])
            return ('(%s%s%d)' % (a[0], op, n), '(%s>>%d)' % (a[1], n) if op == '>>' else '((%s)((unsigned long long)%s<<%d))' % ('unsigned long long' if a[2] == 'U64' else 'long long', a[1], n), a[2])
        b = s.expr(d - 1); u = 'U64' if 'U64' in (a[2], b[2]) else 'I64'; ct = 'unsigned long long' if u == 'U64' else 'long long'
        op = s.r.choice(['+', '-', '*', '&', '|', '^', '+', '-', '/', '%', '<', '>', '<=', '>=', '==', '!=', '&&', '||', '^^'])
        if op in '+-*': return ('(%s%s%s)' % (a[0], op, b[0]), '((%s)((unsigned long long)%s%s(unsigned long long)%s))' % (ct, a[1], op, b[1]), u)
        if op in '/%':
            return ('(%s%s((%s&0xFFFF)+1))' % (a[0], op, b[0]), '(%s%s((%s)((unsigned long long)(%s&0xFFFF)+1)))' % (a[1], op, 'unsigned long long' if b[2] == 'U64' else 'long long', b[1]), u)
        if op in '&|^': return ('(%s%s%s)' % (a[0], op, b[0]), '(%s%s%s)' % (a[1], op, b[1]), u)
        if op == '^^': return ('(%s^^%s)' % (a[0], b[0]), '((long long)(!%s!=!%s))' % (a[1], b[1]), 'I64')
        return ('(%s%s%s)' % (a[0], op, b[0]), '((long long)(%s%s%s))' % (a[1], op, b[1]), 'I64')
    def lval(s):
        arr = [x for x in s.arr if s.writes or x[0][0] == 'l']
        if arr and s.r.random() < .3:
            a, t, k = s.r.choice(arr); i = s.expr(1); return ('%s[(%s)&%d]' % (a, i[0], k - 1), '%s[(%s)&%d]' % (a, i[1], k - 1), t)
        n, t = s.r.choice([v for v in s.vars if v[0][0] != 'i' and (s.writes or v[0][0] != 'g')]); return (n, n, t)
    def stmt(s, d, ind):
        k = s.r.random(); p = '  ' * ind
        if k < .5 or d <= 0:
            l = s.lval(); e = s.expr(3)
            if s.r.random() < .3:
                op = s.r.choice(['+', '-', '*', '^', '|', '&'])
                s.out('%s%s %s= %s;' % (p, l[0], op, e[0]), '%s%s = (unsigned long long)%s %s (unsigned long long)%s;' % (p, l[1], l[1], op, e[1]) if '[' not in l[1] else '%s{ %s *q = &%s; *q = (unsigned long long)(long long)*q %s (unsigned long long)%s; }' % (p, INT[l[2]], l[1], op, e[1]))
            elif s.r.random() < .2: o = s.r.choice(['++', '--']); s.out('%s%s%s;' % (p, l[0], o), '%s%s%s;' % (p, l[1], o))
            else: s.out('%s%s = %s;' % (p, l[0], e[0]), '%s%s = %s;' % (p, l[1], e[1]))
        elif k < .68:
            e = s.expr(3); s.out('%sif (%s) {' % (p, e[0]), '%sif (%s) {' % (p, e[1])); s.stmt(d - 1, ind + 1); s.stmt(d - 1, ind + 1)
            if s.r.random() < .5: s.out(p + '} else {'); s.stmt(d - 1, ind + 1)
            s.out(p + '}')
        elif k < .82 and s.loops < 3:
            v = 'i%d' % s.loops; s.loops += 1; s.out('%sfor (%s = 0; %s < %d; %s++) {' % (p, v, v, s.r.choice([2, 3, 5]), v))
            for _ in range(2): s.stmt(d - 1, ind + 1)
            if s.r.random() < .3: e = s.expr(2); s.out('%s  if (%s) break;' % (p, e[0]), '%s  if (%s) break;' % (p, e[1]))
            s.out(p + '}'); s.loops -= 1
        else:
            e = s.expr(2); s.out('%sswitch (%s & 7) {' % (p, e[0]), '%sswitch (%s & 7) {' % (p, e[1]))
            for c in s.r.sample(range(8), s.r.randrange(1, 7)): s.out('%s  case %d:' % (p, c)); s.stmt(d - 1, ind + 2); s.out(p + '    break;')
            if s.r.random() < .5: s.out(p + '  default:'); s.stmt(d - 1, ind + 2)
            s.out(p + '}')
    def program(s):
        s.funs = []; s.loops = 0
        g = [('g%d' % i, s.r.choice(list(INT))) for i in range(5)]; ga = [('ga%d' % i, s.r.choice(list(INT)), 8) for i in range(2)]
        for n, t in g: v = s.r.randrange(-1000, 100000); s.out('%s %s = %d;' % (t, n, v), '%s %s = %d;' % (INT[t], n, v))
        for n, t, k in ga: s.out('%s %s[%d];' % (t, n, k), '%s %s[%d];' % (INT[t], n, k))
        for f in range(3):
            ps = [('p%d' % i, s.r.choice(list(INT))) for i in range(s.r.randrange(1, 4))]; ls = [('l%d' % i, s.r.choice(list(INT))) for i in range(s.r.randrange(2, 7))]
            la = [('la%d' % i, s.r.choice(list(INT)), 8) for i in range(s.r.randrange(2))]
            s.vars = g + ps + ls + [('i%d' % i, 'I64') for i in range(3)]; s.arr = ga + la
            s.writes = f == 2	# what expressions call must not change what they read
            s.out('I64 f%d(%s)' % (f, ', '.join('%s %s' % (t, n) for n, t in ps)), 'long long f%d(%s)' % (f, ', '.join('%s %s' % (INT[t], n) for n, t in ps))); s.out('{')
            for n, t in ls: v = s.r.randrange(-300, 300); s.out('  %s %s = %d;' % (t, n, v), '  %s %s = %d;' % (INT[t], n, v))
            s.out('  I64 i0 = 0, i1 = 0, i2 = 0;', '  long long i0 = 0, i1 = 0, i2 = 0;')
            for n, t, k in la: s.out('  %s %s[%d];' % (t, n, k), '  %s %s[%d];' % (INT[t], n, k)); s.out('  for (i0 = 0; i0 < %d; i0++) %s[i0] = i0 * 77;' % (k, n))
            for _ in range(s.r.randrange(3, 7)): s.stmt(3, 1)
            e = s.expr(3); s.out('  return %s;' % e[0], '  return %s;' % e[1]); s.out('}'); s.funs.append(('f%d' % f, ps))
        s.vars = g; s.arr = ga
        for _ in range(8):
            f, ps = s.r.choice(s.funs); a = [s.const() for _ in ps]
            s.out('"%%d\\n", %s(%s);' % (f, ','.join(x[0] for x in a)), 'M(printf("%%lld\\n", %s(%s));)' % (f, ','.join(x[1] for x in a)))
        for n, t in g: s.out('"%%d\\n", %s(I64);' % n, 'M(printf("%%lld\\n", (long long)%s);)' % n)
        decl = [x for x in s.c if not x.startswith('M(')]; body = [x[2:-1] for x in s.c if x.startswith('M(')]
        return '\n'.join(s.h) + '\n', '#include <stdio.h>\n' + '\n'.join(decl) + '\nint main(void) {\n' + '\n'.join(body) + '\nreturn 0; }\n'
bad = big = 0
def run(a, t=20):
    try: r = subprocess.run(a, capture_output=True, timeout=t); return r.stdout + (b'' if not r.returncode else b'[exit %d]' % r.returncode)
    except subprocess.TimeoutExpired: return b'[timeout]'
for seed in range(first, first + count):
    h, c = Gen(seed).program(); open(T + '/t.HC', 'w').write(h); open(T + '/t.c', 'w').write(c)
    r = subprocess.run(['cc', '-w', '-O1', '-fwrapv', '-fsigned-char', '-o', T + '/t', T + '/t.c'], capture_output=True)
    if r.returncode: print(seed, 'cc', r.stderr[:300]); bad += 1; continue
    want = run([T + '/t'], 5)
    if b'timeout' in want or b'exit' in want: continue
    got = run([W + '/build/sh4sim', H + '/obj/sh4hc.bin', T + '/t.HC'])
    how = 'jit'
    if got == want and seed % 4 == 0:
        how = 'aot'; run([H + '/sh4hc', '-c', T + '/t.HC', '-o', T + '/t.o']); run([W + '/shlink', '-f', 'bin', '-e', '_sim_start', '-o', T + '/t.bin', H + '/obj/simrt.o', T + '/t.o', H + '/obj/hcrt.a']); got = run([W + '/build/sh4sim', T + '/t.bin'])
    if b'too long' in got: big += 1; continue	# the tables are for a pocket machine
    if got != want:
        bad += 1; os.replace(T + '/t.HC', T + '/bad%d.HC' % seed); os.replace(T + '/t.c', T + '/bad%d.c' % seed)
        k = next((i for i, (x, y) in enumerate(zip(got.split(b'\n'), want.split(b'\n'))) if x != y), -1); print('seed', seed, how, 'line', k, got.split(b'\n')[k][:80], want.split(b'\n')[k][:40], flush=True)
print('%d programs, %d too long, %d bad' % (count, big, bad)); sys.exit(bad > 0)
