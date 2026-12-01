"""Call tree: python tools/tree.py func_X [depth]"""
import pickle, sys, os, re
F = pickle.load(open(os.path.join(os.path.dirname(__file__), 'asmidx.pkl'), 'rb'))
def calls(n):
    out = []
    for a, i in F.get(n, []):
        m = re.match(r'jal\s+0x([0-9A-F]+)', i)
        if m: out.append('func_' + m.group(1))
        elif i.startswith('jalr'): out.append('<jalr>')
    return out
NAMES = {}
for ln in open(os.path.join(os.path.dirname(__file__), '..', 'recomp', 'syms', 'rayman2.us.syms.toml')):
    m = re.search(r'name = "(\w+)", vram = 0x([0-9A-F]+)', ln)
    if m and not m.group(1).startswith('func_'): NAMES['func_' + m.group(2)] = m.group(1)
seen = set()
def walk(n, d, maxd):
    tag = NAMES.get(n, '')
    print('  ' * d + n + (' ' + tag if tag else '') + (' *' if n in seen else ''))
    if n in seen or d >= maxd or tag: return
    seen.add(n)
    for c in calls(n): walk(c, d + 1, maxd)
walk(sys.argv[1], 0, int(sys.argv[2]) if len(sys.argv) > 2 else 3)
