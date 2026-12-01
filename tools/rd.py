"""Helpers to read a word-native RDRAM dump."""
import struct
class RD:
    def __init__(s, path): s.d = open(path, 'rb').read()
    def w(s, a): o = a - 0x80000000; return struct.unpack_from('<I', s.d, o)[0]
    def f(s, a): o = a - 0x80000000; return struct.unpack_from('<f', s.d, o)[0]
    def h(s, a): return (s.w(a & ~3) >> (16 * (1 - ((a & 2) >> 1)))) & 0xFFFF
    def b(s, a): return s.d[(a ^ 3) - 0x80000000]
    def fv(s, a, n=3): return [s.f(a + 4 * i) for i in range(n)]
    def ok(s, p): return 0x80000000 <= p < 0x80800000
