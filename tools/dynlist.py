"""dynlist.py <dump>: dynamic world children (so, family/model, pos)."""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rd import RD
d = RD(sys.argv[1]); c = d.w(d.w(0x800F5C40) + 8); n = 0; out = []
while c and d.ok(c) and n < 300:
    pe = d.w(c + 4); sg = d.w(pe + 4) if d.ok(pe) else 0; m = d.w(c + 0x20)
    out.append('%08X %x/%x %s' % (c, d.w(sg) & 0xFFFF if d.ok(sg) else 0, d.w(sg + 4) & 0xFFFF if d.ok(sg) else 0, ','.join('%.1f' % v for v in d.fv(m + 4)) if d.ok(m) else '-'))
    c = d.w(c + 0x14); n += 1
print(n); print('\n'.join(out))
