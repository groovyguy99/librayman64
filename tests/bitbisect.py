import subprocess, os, sys
base = open('tests/learn10_pow.bin','rb').read()
OFF = 0x800C70B4 - 0x80000000
def gold(lo, hi):  # clear bytes [lo,hi) of the progress area (byte offsets from 0x800C70B4)
    d = bytearray(base); d[OFF+lo:OFF+hi] = bytes(hi-lo)
    open('tests/_bis.bin','wb').write(d)
    env = dict(os.environ, STATE='tests/_bis.bin', PATH=os.path.abspath('build') + ';' + os.environ['PATH'])
    out = subprocess.run([os.path.abspath('build/texinfo.exe')], env=env, capture_output=True, text=True, timeout=120).stdout
    return any('64x64' in l and 'tris 72' in l for l in out.splitlines())
print('all cleared gold?', gold(0, 0xBC))
lo, hi = 0, 0xBC
while hi - lo > 1:
    mid = (lo + hi) // 2
    if not gold(lo, mid): hi = mid      # clearing first half removes gold -> bit is there
    elif not gold(mid, hi): lo = mid
    else: print('both halves keep gold', lo, mid, hi); break
print('byte', hex(lo), 'addr', hex(0x800C70B4 + lo))
b = lo
for bit in range(8):
    d = bytearray(base); d[OFF+b] &= ~(1 << bit) & 0xFF
    open('tests/_bis.bin','wb').write(d)
    env = dict(os.environ, STATE='tests/_bis.bin', PATH=os.path.abspath('build') + ';' + os.environ['PATH'])
    out = subprocess.run([os.path.abspath('build/texinfo.exe')], env=env, capture_output=True, text=True, timeout=120).stdout
    print('bit', bit, 'gold' if any('64x64' in l and 'tris 72' in l for l in out.splitlines()) else 'WHITE')
