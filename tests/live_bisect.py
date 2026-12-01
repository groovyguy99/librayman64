# Live bisect of the progress bit that gives Rayman gold gloves: set bits, reload learn_10, dump, check gloves.
import subprocess, os, sys, time
R = os.path.abspath('tools/r2mem.py'); TI = os.path.abspath('build/texinfo.exe')
env = dict(os.environ, PATH=os.path.abspath('build') + ';' + os.environ['PATH'], PYTHONIOENCODING='utf8')
def r2(*a): return subprocess.run([sys.executable, R] + list(a), capture_output=True, text=True, env=env).stdout
LO, HI = 0x800C70B4, 0x800C7170
def trial(clear_lo, clear_hi, mask=None, retry=0):
    r2('fill', '%X' % LO, '%X' % HI, 'FF'); r2('fill', '800C7170', '800C7171', '00')
    if mask is None: r2('fill', '%X' % clear_lo, '%X' % clear_hi, '00')
    else: r2('fill', '%X' % clear_lo, '%X' % (clear_lo + 1), '%02X' % mask)
    r2('go', 'learn_10'); time.sleep(4)
    for _ in range(60):
        s = r2('status')
        if 'learn_10' in s and 'mode 9' in s: break
        time.sleep(0.5)
    time.sleep(3)
    r2('dump', os.path.abspath('tests/_live.bin'))
    out = subprocess.run([TI], env=dict(env, STATE=os.path.abspath('tests/_live.bin')), capture_output=True, text=True, timeout=120, cwd=os.getcwd()).stdout
    L = out.splitlines()
    g = any('64x64' in l and 'tris 72' in l for l in L)
    w = any('tris 34' in l for l in L) and any('tris 38' in l for l in L)
    if not g and not w:
        if retry < 2: return trial(clear_lo, clear_hi, mask, retry + 1)
        print('INVALID', out[-300:]); sys.exit(1)
    print('clear %X-%X mask %s -> %s' % (clear_lo, clear_hi, mask, 'GOLD' if g else 'white'), flush=True)
    return g
lo, hi = LO, HI
if trial(lo, hi): sys.exit('clearing everything keeps gold?')
while hi - lo > 1:
    mid = (lo + hi) // 2
    if not trial(lo, mid): hi = mid
    else: lo = mid
print('byte', hex(lo))
for bit in range(8):
    trial(lo, lo + 1, 0xFF & ~(1 << bit))
