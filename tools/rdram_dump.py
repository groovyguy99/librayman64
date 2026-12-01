"""Dump the 8 MB N64 RDRAM out of a running Rayman2Recompiled.exe (N64ModernRuntime keeps rdram as
native-endian 32-bit words at base + (vaddr - 0x80000000)).  The dump is written in that same
word-native layout (what librayman64 loads).  Usage: rdram_dump.py <out.bin> [exe name]"""
import ctypes, ctypes.wintypes as wt, sys, struct, subprocess
k32 = ctypes.WinDLL('kernel32', use_last_error=True)
name = sys.argv[2] if len(sys.argv) > 2 else 'Rayman2Recompiled.exe'
out = subprocess.check_output(['tasklist', '/FI', f'IMAGENAME eq {name}', '/FO', 'CSV', '/NH']).decode()
pid = int(out.split(',')[1].strip('"'))
h = k32.OpenProcess(0x0410, False, pid)
class MBI(ctypes.Structure):
    _fields_ = [('BaseAddress', ctypes.c_uint64), ('AllocationBase', ctypes.c_uint64), ('AllocationProtect', wt.DWORD),
                ('PartitionId', wt.WORD), ('RegionSize', ctypes.c_uint64), ('State', wt.DWORD), ('Protect', wt.DWORD), ('Type', wt.DWORD)]
def read(addr, n):
    buf = ctypes.create_string_buffer(n); got = ctypes.c_size_t()
    if not k32.ReadProcessMemory(h, ctypes.c_uint64(addr), buf, n, ctypes.byref(got)): return None
    return buf.raw[:got.value]
rom = open(__file__.rsplit('tools',1)[0] + 'recomp/roms/rayman2.us.z64', 'rb').read()
MAGIC = struct.pack('<II', *struct.unpack('>II', rom[0x1DCC0:0x1DCC8]))
addr = 0; mbi = MBI(); base = None
while k32.VirtualQueryEx(h, ctypes.c_uint64(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
    if mbi.State == 0x1000 and mbi.RegionSize >= 0x800000 and mbi.Protect in (4, 0x40):
        # the main code section (rom 0x1DCC0) is loaded at 0x80025C50: match its first words
        d = read(mbi.BaseAddress + 0x25C50, 8)
        if d and d == MAGIC:
            base = mbi.BaseAddress; break
    addr = mbi.BaseAddress + mbi.RegionSize
if base is None: sys.exit('rdram not found')
data = read(base, 0x800000)
open(sys.argv[1], 'wb').write(data)
lvl = struct.pack('>I', struct.unpack('<I', data[0xE5D44:0xE5D48])[0])
print(f'pid {pid} base {base:#x} level {lvl} mode {data[0xE5D40]:#x}')
