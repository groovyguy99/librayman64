"""Index recompiled function bodies (asm comments) into tools/asmidx.pkl: {name: [(addr, insn)]}.
Usage: python tools/asmidx.py [RecompiledFuncs dir]"""
import re, glob, sys, os, pickle
src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', 'recomp', 'RecompiledFuncs')
F = {}
HDR = re.compile(r'RECOMP_FUNC void (\w+)\(uint8_t\* rdram, recomp_context\* ctx\) \{')
INS = re.compile(r'// 0x([0-9A-F]+): (.*)')
for f in glob.glob(os.path.join(src, 'funcs_*.c')):
    s = open(f, encoding='utf8', errors='ignore').read()
    parts = HDR.split(s)
    for name, body in zip(parts[1::2], parts[2::2]):
        seen = set(); ins = []
        for a in INS.finditer(body):
            if a.group(1) in seen: continue
            seen.add(a.group(1)); ins.append((int(a.group(1), 16), a.group(2).strip()))
        F[name] = ins
pickle.dump(F, open(os.path.join(os.path.dirname(__file__), 'asmidx.pkl'), 'wb'))
print(len(F), 'functions')
