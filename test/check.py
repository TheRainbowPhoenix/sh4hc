#!/usr/bin/env python3
"""check.py SH4CC_DIR: samples (JIT and -c give the same, and what is expected), objects of PC and SH4 build, size, random programs."""
import glob, os, re, subprocess, sys
W = os.path.abspath(sys.argv[1]); H = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); os.chdir(H)
bad = 0
def check(name, ok, note=''):
    global bad
    bad += not ok; print('PASS' if ok else 'FAIL', name, note, flush=True)
def run(*a, inp=None): return subprocess.run(a, capture_output=True, input=inp, timeout=120, env=dict(os.environ, SIMSTATS='1'))
sim, hc = W + '/build/sh4sim', 'obj/sh4hc.bin'
for f in sorted(glob.glob('samples/*.HC')) + sorted(glob.glob('test/*.HC')):
    b = os.path.basename(f)[:-3]; j = run(sim, hc, f)
    want = 'test/%s.txt' % b
    if os.environ.get('RECORD'): open(want, 'wb').write(j.stdout)
    check(b + ' JIT', j.stdout == open(want, 'rb').read())
    run('./sh4hc', '-c', f, '-o', 'obj/a.o'); run(sim, hc, '-c', f, '-o', 'obj/b.o')
    check(b + ' objects of the PC and SH4 builds', open('obj/a.o', 'rb').read() == open('obj/b.o', 'rb').read())
    run(W + '/shlink', '-f', 'bin', '-e', '_sim_start', '-o', 'obj/a.bin', 'obj/simrt.o', 'obj/a.o', 'obj/hcrt.a')
    check(b + ' AOT', run(sim, 'obj/a.bin').stdout == j.stdout)
r = run(sim, hc, inp=b'2+2;\nI64 F(I64 n)\n{\n  return n*2;\n}\nF(21);\nF;\n1/0;\nF(4);\nI64 F(I64 n) { return n+; }\nF(5);\nthrow(\'Bye\');\n')
check('prompt', all(x in r.stdout for x in (b'=4\n', b'=42\n', b'argument missing', b'DivZero', b'=8\n', b'expression expected', b'=10\n', b"Except:'Bye'")))
stack = int(re.search(rb'(\d+) bytes of stack', run(sim, hc, 'samples/Tour.HC').stderr).group(1)); size = os.path.getsize(hc)
check('fits 944K', size + stack < 966656, '%d + %d of stack, %d free' % (size, stack, 966656 - size - stack))
check('random programs', not subprocess.run([sys.executable, 'test/fuzz.py', W, '1', '40']).returncode)
sys.exit(bad > 0)
