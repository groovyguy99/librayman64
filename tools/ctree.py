"""Call tree annotated with trace counts: python tools/ctree.py trace.txt func [depth]"""
import pickle, re, sys, os
F = pickle.load(open(os.path.join(os.path.dirname(__file__), 'asmidx.pkl'), 'rb'))
cnt = {'func_' + a: int(c) for a, c in (l.split() for l in open(sys.argv[1]))}
def calls(n):
    out = []
    for a, i in F.get(n, []):
        m = re.match(r'jal\s+0x([0-9A-F]+)', i)
        if m and 'func_' + m.group(1) not in out: out.append('func_' + m.group(1))
    return out
seen = set()
def show(n, d, maxd, root=False):
    c = cnt.get(n, 0)
    if c == 0 and not root: return
    print('  ' * d + n[5:] + ' ' + str(c) + (' *' if n in seen else ''))
    if n in seen or d >= maxd: return
    seen.add(n)
    for k in calls(n): show(k, d + 1, maxd)
show(sys.argv[2], 0, int(sys.argv[3]) if len(sys.argv) > 3 else 3, True)
