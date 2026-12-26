"""Reads the splicers' skeleton out of the player's own level file, for working on poses. Read-only."""
import sys, struct, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pkg import *
class Pack:
    """One Havok packfile (hk_2012.2, 32-bit)."""
    def __init__(s, b):
        s.b = b; s.sec = []; ns = struct.unpack_from('<I', b, 0x14)[0]
        for i in range(ns):
            o = 0x40 + 48 * i; s.sec.append(struct.unpack_from('<7I', b, o + 20))
        s.names = {}; st, *_ = s.sec[0]
        s.d = s.sec[-1]; st = s.d[0]; s.st = st
        s.ptr = {}
        o = st + s.d[1]
        while o + 8 <= st + s.d[2]:
            a, t = struct.unpack_from('<ii', b, o); o += 8
            if a >= 0: s.ptr[a] = t
        o = st + s.d[2]
        while o + 12 <= st + s.d[3]:
            a, x, t = struct.unpack_from('<iii', b, o); o += 12
            if a >= 0: s.ptr[a] = t
        s.obj = []
        o = st + s.d[3]
        while o + 12 <= st + s.d[4]:
            a, x, t = struct.unpack_from('<iii', b, o); o += 12
            if a >= 0:
                n = s.sec[0][0] + t; s.obj.append((a, b[n:b.index(b'\0', n)].decode()))
    def i(s, a): return struct.unpack_from('<i', s.b, s.st + a)[0]
    def text(s, a): o = s.st + a; return s.b[o:s.b.index(b'\0', o)].decode()
    def arr(s, a): return s.ptr.get(a), s.i(a + 4)
def load(level='1-Welcome', package='AggressorBabyJane'):
    k = Pkg(MAPS + '\\' + level + '.bsm').tables()
    for i, e in enumerate(k.exports):
        if e[4] and k.path(i + 1) == package + '.UAPW_' + package:
            at = k.b.index(b'\x57\xe0\xe0\x57\x10\xc0\xc0\x10', e[5]); return Pack(k.b[at:e[5] + e[4]])
def skeletons(p):
    out = []
    for a, c in p.obj:
        if c != 'hkaSkeleton': continue
        par, n = p.arr(a + 0xC); bo, n2 = p.arr(a + 0x18); ref, n3 = p.arr(a + 0x24)
        P = struct.unpack_from('<%dh' % n, p.b, p.st + par)
        N = [p.text(p.ptr[bo + 8 * i]) for i in range(n2)]
        R = [struct.unpack_from('<12f', p.b, p.st + ref + 48 * i) for i in range(n3)]
        out.append((p.text(p.ptr[a + 8]), P, N, R))
    return out
if __name__ == '__main__':
    import collections
    p = load(*sys.argv[1:]); print(collections.Counter(c for a, c in p.obj))
    for name, P, N, R in skeletons(p):
        print('skeleton', name, len(P))
        for i in range(len(P)): print(i, P[i], N[i], ' '.join('%.3f' % v for v in R[i][:8]))
