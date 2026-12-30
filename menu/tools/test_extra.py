#!/usr/bin/env python3
"""The extra storage (libwup/src/fs.c), on this computer: python3 menu/tools/test_extra.py. Needs a C compiler."""
import os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
HERE = os.path.dirname(os.path.abspath(__file__)); L = os.path.join(HERE, '../../libwup'); T = tempfile.mkdtemp()
OURS = [(0x1a10000, 0x1c00000), (0x1e60000, 0x1fd0000), (0xfe0000, 0x1900000)]   # with the language copy not in use
def build(name, *flags):
    subprocess.run(['cc', '-O1', '-g', '-w', '-fsanitize=address,undefined', '-fno-sanitize=alignment', '-DLFS_THREADSAFE', '-DLFS_NO_DEBUG', '-DLFS_NO_WARN', '-DLFS_NO_ERROR', *flags,
                    '-I', L + '/include', '-I', L + '/third_party', '-I', L + '/third_party/littlefs', '-I', L + '/src', '-I', HERE + '/../app',
                    HERE + '/test_extra.c', L + '/third_party/littlefs/lfs.c', L + '/third_party/littlefs/lfs_util.c', '-o', f'{T}/{name}'], check=True)
def run(img, *steps, exe='menu', want=0, **env):
    r = subprocess.run([f'{T}/{exe}', img, *steps], capture_output=True, text=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0', **{k: str(v) for k, v in env.items()}})
    assert r.returncode in (want, 0), (steps, env, r.returncode, r.stdout, r.stderr[-2000:])
    return r.stdout
def image():
    f = bytearray(b'\xff' * 0x2000000)
    for a, b in ((0, 0xf000), (0x100000, 0x466000), (0x500000, 0x866000), (0x900000, 0xfd5000), (0x1100000, 0x17d5000), (0x1900000, 0x1a0b000), (0x1c00000, 0x1e5d000), (0x1fde000, 0x2000000)):
        f[a:b] = (bytes(range(1, 250)) * ((b - a) // 249 + 1))[:b - a]
    for a in (0x900000, 0x1100000): f[a:a + 4] = (100).to_bytes(4, 'little')
    return f
def save(name, f): open(f'{T}/{name}', 'wb').write(f); return f'{T}/{name}'
def load(p): return open(p, 'rb').read()
def kept(p, before, ours=OURS):
    now, at = load(p), 0
    for a, b in sorted(ours) + [(len(now), 0)]: assert now[at:a] == before[at:a], f'changed outside our places, {at:x}-{a:x}'; at = b
def one(out): return re.search(r'one=(\w+) save=(\w*)', out).groups()
build('menu'); build('app', '-DFS_NO_FORMAT'); base = image()

p = save('a', base); o = run(p); assert 'm0 f1 x1 size12800' in o, o; assert 'f0 x1' in run(p)
o = run(p, 'put'); v1 = one(o); assert o.count(':M:') == 3 and v1[1] == 'hello', o
shutil.copy(p, p + 'put'); o = run(p, 'move')
assert one(o) == v1 and 'one/one.wup:X' in o and 'two/two.wup:M' in o and 'own/own.wup:M' in o, o
assert 'writes=0' in run(p, 'move')
assert one(run(p, exe='app')) == v1                                                         # an app finds it to start it
moved = load(p); kept(p, base)
o = run(p, 'update'); v2 = one(o); assert v2[0] != v1[0] and 'one/one.wup:M' in o, o; assert 'one/one.wup:X' in run(p, 'move')
p = save('b', moved); o = run(p, 'fill', 'big'); assert 'big/big.wup:X' in o and one(o) == v1, o; kept(p, base)
p = save('c', moved); o = run(p, 'ren'); assert 'ren 0' in o and 'uno/one.wup:X' in o and '/one/' not in o, o
p = save('d', moved); o = run(p, 'rmdir'); assert 'rmdir -39' in o and one(o) == v1, o
p = save('e', moved); o = run(p, 'del'); assert 'del 0' in o and one(o)[0] == '0' and 'one.wup' not in o, o
p = save('f', moved); o = run(p, 'mainrm'); assert one(o)[0] == v1[0] and 'one/one.wup:X' in o, o
p = save('g', moved); o = run(p, 'erase'); assert 'erase 0' in o and 'one.wup' not in o, o; assert 'x1' in run(p)
# a pad that keeps something in one of the places: no extra storage, and nothing written there
for a in (0x1b00000, 0x1fcffff, 0x10fffff):
    f = image(); f[a] = 0; p = save('h', f); o = run(p, 'put', 'move'); assert 'x0 size8192' in o and 'one/one.wup:M' in o, o; kept(p, f, [(0x1100000, 0x1900000)])
# Nintendo's firmware now uses the other language copy: its data stays whole
for tail in (0, 1):
    f = bytearray(moved); f[0x1100000:0x1900000] = base[0x900000:0x1100000]
    if tail: f[0x18f0000] = 0
    p = save('i', f); o = run(p, 'put', 'move', SEL=1); assert ('x0' if tail else 'x1') in o, o
    kept(p, f, [(0x900000, 0x1100000), (0x1a10000, 0x1c00000), (0x1e60000, 0x1fd0000)] + ([] if tail else [(0x17e0000, 0x1900000)]))
# the power cut at each write of the first start, and of a move
def cuts(src, step, check):
    q = f'{T}/n{step}'; shutil.copy(src, q); n = int(re.search(r'writes=(\d+)', run(q, *step.split())).group(1)); todo = range(1, n + 1, max(1, n // 250))
    def go(k):
        q = f'{T}/k{step}{k}'; shutil.copy(src, q); run(q, *step.split(), want=9, CUT=k); o = run(q, 'move'); check(o, k); kept(q, base); os.remove(q)
    with ThreadPoolExecutor(8) as e: list(e.map(go, todo))
    return len(todo)
def after_move(o, k): assert one(o) == v1 and 'one/one.wup:X' in o, (k, o)
early = []
def after_first(o, k): assert 'm0' in o, (k, o); early.append(k) if 'x0' in o else None
n = cuts(f'{T}/aput', 'move', after_move), cuts(save('z', base), '', after_first)
print(f'ok: extra storage; the power cut at {n[0]} points of a move and {n[1]} of the first start (extra storage lost at {len(early)})')
shutil.rmtree(T)
