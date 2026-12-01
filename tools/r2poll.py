"""r2poll.py <seconds>: poll the live game every few ms; print Rayman state changes and new/removed superobjects (whole tree)."""
import sys, time, struct, runpy, os
sys.argv = [sys.argv[0], 'status'] + sys.argv[1:]
g = runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'r2mem.py'), run_name='r2lib')
rw = g['rw']; dur = float(sys.argv[2]) if len(sys.argv) > 2 else 2.0
def ok(p): return 0x80000000 <= p < 0x80800000
def tree():
    out = {}; st = [rw(rw(0x800F5C40) + 8)]; n = 0
    while st and n < 600:
        c = st.pop()
        while c and ok(c) and n < 600 and c not in out:
            out[c] = rw(c); n += 1
            k = rw(c + 8)
            if ok(k): st.append(k)
            c = rw(c + 0x14)
    return out
base = tree(); so = rw(0x800F6070); last = None; t0 = time.time()
print('base', len(base))
while time.time() - t0 < dur:
    s = rw(rw(rw(so + 4)) + 4)
    if s != last: print('%.3f state %08X' % (time.time() - t0, s)); last = s
    t = tree()
    for c in t:
        if c not in base: m = rw(c + 0x20); print('%.3f NEW %08X t%x perso %08X' % (time.time() - t0, c, t[c], rw(c + 4)))
    for c in base:
        if c not in t: print('%.3f GONE %08X' % (time.time() - t0, c))
    base = t
