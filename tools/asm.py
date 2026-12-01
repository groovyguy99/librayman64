"""python tools/asm.py <func> [...]: asm of functions (nops dropped).  -c <pattern>: functions containing pattern
(callers): python tools/asm.py -c func_80012345"""
import pickle, sys, os
F = pickle.load(open(os.path.join(os.path.dirname(__file__), 'asmidx.pkl'), 'rb'))
if sys.argv[1] == '-c':
    for t in sys.argv[2:]:
        c = {f: [hex(a) for a, i in ins if t in i] for f, ins in F.items()}
        print(t, {f: v for f, v in c.items() if v})
else:
    for n in sys.argv[1:]:
        if not n.startswith('func_') and n not in F: n = 'func_' + n.upper()
        print('==', n)
        for a, i in F.get(n, []):
            if i != 'nop': print(f'{a:08X} {i}')
