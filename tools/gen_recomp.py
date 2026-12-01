"""Copy N64Recomp output into gen/ for librayman64.
- functions listed in OVERRIDES are renamed to ray64_orig_<name> (the library supplies its own <name>)
- writes gen/ray64_lookup.c: sorted {vram, func} table for indirect calls (all 3 code sections)
Usage: python tools/gen_recomp.py recomp/RecompiledFuncs gen"""
import os, re, sys, glob, shutil

OVERRIDES = [
    "func_800A865C",  # actor draw (so in a1): capture the main actor's display list
    "func_800AAA48",  # physical-object draw (so in a1): capture objects hung under the main actor (helicopter hair)
    "func_80026C68",  # per-object update: wrapped to filter objects and trace Rayman
    "func_800C3E7C",  # static collision tree walk: replaced by host surfaces for the main actor
    "func_800C3AB8",  # per-actor static collision pass: walks host geometry outside the level sectors
    "func_800AD8D0",  # sound request (object in a0): only Rayman and his fists may play sounds
    "func_80091CC4",  # material variant selector (golden-fist gloves): regular look unless the host asks
    "n_alSeqpSetVol",  # music volume: scaled by ray64_set_music_volume (default 0: Rayman's sounds only)
    "func_8008EF6C",  # Controller Pak request state: the boot waits on it in a loop (the state maker yields there)
    "func_8008FAF8",  # waits for the controller thread's read each frame (the state maker yields there)
]
SECTION_BASES = [0x80000400, 0x80025C50, 0x800F64A0]  # boot, main, support (array order in recomp_overlays.inl)

src, dst = sys.argv[1], sys.argv[2]
os.makedirs(dst, exist_ok=True)
for f in glob.glob(os.path.join(dst, 'funcs_*.c')): os.remove(f)
renamed = set()
for f in sorted(glob.glob(os.path.join(src, 'funcs_*.c'))):
    s = open(f, encoding='utf8').read()
    for name in OVERRIDES:
        hdr = 'RECOMP_FUNC void %s(uint8_t* rdram, recomp_context* ctx) {' % name
        if hdr in s:
            s = s.replace(hdr, 'RECOMP_FUNC void ray64_orig_%s(uint8_t* rdram, recomp_context* ctx) {' % name)
            renamed.add(name)
    # per-function entry hook (empty unless built with RAY64_TRACE; used to map the engine)
    s = re.sub(r'(RECOMP_FUNC void (\w+)\(uint8_t\* rdram, recomp_context\* ctx\) \{\n)',
               lambda m: m.group(1) + ('    RAY64_TRACE(0x%s, (uint32_t)ctx->r29);\n' % m.group(2)[-8:] if re.fullmatch(r'func_[0-9A-F]{8}', m.group(2)) else ''), s)
    s = s.replace('#include "funcs.h"\n', '#include "funcs.h"\n#include "ray64_trace.h"\n', 1)
    open(os.path.join(dst, os.path.basename(f)), 'w', encoding='utf8').write(s)
missing = set(OVERRIDES) - renamed
if missing: sys.exit('override not found: %s' % ', '.join(sorted(missing)))
h = open(os.path.join(src, 'funcs.h'), encoding='utf8').read()
extra = ''.join('void ray64_orig_%s(uint8_t* rdram, recomp_context* ctx);\n' % n for n in OVERRIDES)
h = h.replace('#ifdef __cplusplus\n}', extra + '#ifdef __cplusplus\n}', 1) if '#ifdef __cplusplus\n}' in h else h + extra
open(os.path.join(dst, 'funcs.h'), 'w', encoding='utf8').write(h)

inl = open(os.path.join(src, 'recomp_overlays.inl'), encoding='utf8').read()
entries = []
arrays = re.split(r'static FuncEntry \w+\[\] = \{', inl)[1:]
assert len(arrays) == 3, len(arrays)
for base, body in zip(SECTION_BASES, arrays):
    body = body.split('};', 1)[0]
    for m in re.finditer(r'\{ \.func = (\w+), \.offset = (0x[0-9A-Fa-f]+)', body):
        entries.append((base + int(m.group(2), 16), m.group(1)))
entries.sort()
with open(os.path.join(dst, 'ray64_lookup.c'), 'w', encoding='utf8') as o:
    o.write('#include "recomp.h"\n#include "funcs.h"\n#include "ray64_internal.h"\n')
    o.write('const Ray64FuncEntry ray64_func_table[] = {\n')
    for v, n in entries:
        fn = 'ray64_orig_' + n if False else n
        o.write('    {0x%08X, %s},\n' % (v, fn))
    o.write('};\nconst size_t ray64_func_count = %d;\n' % len(entries))
print(len(entries), 'functions,', len(renamed), 'overrides')
