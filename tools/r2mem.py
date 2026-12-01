"""Live RDRAM access to a running Rayman2Recompiled.exe (N64ModernRuntime: rdram words native-endian,
byte at vaddr lives at base + ((vaddr ^ 3) - 0x80000000)).
  r2mem.py dump <out.bin>          8 MB, word-native layout
  r2mem.py peek <addr> [n]         n words
  r2mem.py pokew <addr> <word>
  r2mem.py go <level>              change level (name 0x800E5D62, mode 6 at 0x800E5D43)
  r2mem.py status"""
import ctypes, ctypes.wintypes as wt, sys, struct, subprocess
k32 = ctypes.WinDLL('kernel32', use_last_error=True)
out = subprocess.check_output(['tasklist', '/FI', 'IMAGENAME eq Rayman2Recompiled.exe', '/FO', 'CSV', '/NH']).decode()
if 'Rayman' not in out: sys.exit('not running')
pid = int(out.split(',')[1].strip('"'))
h = k32.OpenProcess(0x0438, False, pid)
class MBI(ctypes.Structure):
    _fields_ = [('BaseAddress', ctypes.c_uint64), ('AllocationBase', ctypes.c_uint64), ('AllocationProtect', wt.DWORD),
                ('PartitionId', wt.WORD), ('RegionSize', ctypes.c_uint64), ('State', wt.DWORD), ('Protect', wt.DWORD), ('Type', wt.DWORD)]
def read(addr, n):
    buf = ctypes.create_string_buffer(n); got = ctypes.c_size_t()
    if not k32.ReadProcessMemory(h, ctypes.c_uint64(addr), buf, n, ctypes.byref(got)): return None
    return buf.raw[:got.value]
def write(addr, data):
    got = ctypes.c_size_t()
    return k32.WriteProcessMemory(h, ctypes.c_uint64(addr), data, len(data), ctypes.byref(got))
rom = open(__file__.rsplit('tools', 1)[0] + 'recomp/roms/rayman2.us.z64', 'rb').read()
MAGIC = struct.pack('<II', *struct.unpack('>II', rom[0x1DCC0:0x1DCC8]))
addr = 0; mbi = MBI(); base = None
while k32.VirtualQueryEx(h, ctypes.c_uint64(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
    if mbi.State == 0x1000 and mbi.RegionSize >= 0x800000 and mbi.Protect in (4, 0x40):
        if read(mbi.BaseAddress + 0x25C50, 8) == MAGIC: base = mbi.BaseAddress; break
    addr = mbi.BaseAddress + mbi.RegionSize
if base is None: sys.exit('rdram not found')
def rw(a): return struct.unpack('<I', read(base + (a - 0x80000000), 4))[0]
def ww(a, v): write(base + (a - 0x80000000), struct.pack('<I', v & 0xFFFFFFFF))
def wb(a, v): write(base + ((a ^ 3) - 0x80000000), bytes([v]))
def rstr(a, n):
    return bytes(read(base + ((x ^ 3) - 0x80000000), 1)[0] for x in range(a, a + n)).split(b'\0')[0].decode('latin1')
cmd = sys.argv[1]
if cmd == 'dump':
    open(sys.argv[2], 'wb').write(read(base, 0x800000)); print('dumped', rstr(0x800E5D44, 12), 'mode', rw(0x800E5D40) & 0xFF)
elif cmd == 'peek':
    a = int(sys.argv[2], 16); n = int(sys.argv[3]) if len(sys.argv) > 3 else 4
    for i in range(n): print(f'{a+4*i:08X}: {rw(a+4*i):08X}')
elif cmd == 'pokew': ww(int(sys.argv[2], 16), int(sys.argv[3], 16))
elif cmd == 'go':
    lv = sys.argv[2]
    for i in range(20): wb(0x800E5D62 + i, ord(lv[i]) if i < len(lv) else 0)
    wb(0x800E5D43, 6); print('go', lv)
elif cmd == 'status':
    print('level', rstr(0x800E5D44, 12), 'next', rstr(0x800E5D62, 12), 'mode', rw(0x800E5D40) & 0xFF, 'vi', rw(0x800C8C3C))
elif cmd == 'fill':   # fill <lo> <hi> <byte>  (byte addresses, game order)
    lo = int(sys.argv[2], 16); hi = int(sys.argv[3], 16); v = int(sys.argv[4], 16)
    for a in range(lo, hi): wb(a, v)
    print('filled', hex(lo), hex(hi))
