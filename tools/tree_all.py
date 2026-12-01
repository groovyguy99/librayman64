import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rd import RD
d = RD(sys.argv[1])
def walk(c, dep, out, seen):
    n = 0
    while c and d.ok(c) and n < 400 and c not in seen:
        seen.add(c); t = d.w(c); pe = d.w(c + 4); m = d.w(c + 0x20)
        pos = ','.join('%.1f' % v for v in d.fv(m + 4)) if d.ok(m) else '-'
        out.append('%s%08X t%x p%08X %s' % ('  ' * dep, c, t, pe, pos)); walk(d.w(c + 8), dep + 1, out, seen); c = d.w(c + 0x14); n += 1
roots = [int(a, 16) for a in sys.argv[2:]] or [0x800F5C40]
for r in roots:
    out = []; walk(d.w(d.w(r) + 8), 0, out, set()); print('root', hex(r), len(out)); print('\n'.join(out))
