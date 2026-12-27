"""Lists what is inside the game's level files (names, imports, exports). Read-only."""
import struct, sys, glob, os
ROOT = r'C:\Program Files (x86)\Steam\steamapps\common\BioShock Remastered'
MAPS = ROOT + r'\ContentBaked\pc\Maps'

class Pkg:
    def __init__(s, path):
        s.b = open(path, 'rb').read(); b = s.b; s.p = 0
        tag, ver, lic, fl, nc, no, ec, eo, ic, io = struct.unpack_from('<IHHIIIIIII', b, 0)
        s.ver, s.lic = ver, lic
        s.p = no; s.names = []
        for i in range(nc):
            n = s.idx()
            n = abs(n); t = b[s.p:s.p + 2 * n - 2].decode('utf-16le', 'replace'); s.p += 2 * n
            s.p += 8
            s.names.append(t)
        s.nameend = s.p
        s.io, s.eo, s.ic, s.ec = io, eo, ic, ec
    def idx(s):
        b = s.b; c = b[s.p]; s.p += 1; neg = c & 0x80; v = c & 0x3f
        if c & 0x40:
            sh = 6
            while True:
                c = b[s.p]; s.p += 1; v |= (c & 0x7f) << sh; sh += 7
                if not c & 0x80: break
        return -v if neg else v
    def i32(s): v = struct.unpack_from('<i', s.b, s.p)[0]; s.p += 4; return v
    def name(s):
        i = s.idx(); n = s.i32(); return s.names[i] + ('' if n == 0 else '_%d' % (n - 1))
    def tables(s):
        s.p = s.io; s.imports = []
        for i in range(s.ic):
            cp = s.name(); cn = s.name(); pk = s.i32(); on = s.name(); s.imports.append((cp, cn, pk, on))
        s.p = s.eo; s.exports = []
        for i in range(s.ec):
            c = s.idx(); su = s.idx(); pk = s.i32(); u = s.i32(); on = s.name(); f = s.i32(); f2 = s.i32(); sz = s.idx(); of = s.idx() if sz else 0; s.i32()
            s.exports.append((c, su, pk, on, sz, of))
        return s
    def oname(s, i): return '' if i == 0 else s.imports[-i - 1][3] if i < 0 else s.exports[i - 1][3]
    def path(s, i):
        out = []
        while i: 
            out.append(s.oname(i)); i = s.imports[-i - 1][2] if i < 0 else s.exports[i - 1][2]
        return '.'.join(reversed(out))
    def cls(s, e): return s.oname(e[0]) or 'Class'

if __name__ == '__main__':
    k = Pkg(sys.argv[1]).tables()
    want = sys.argv[2:]
    for i, e in enumerate(k.exports):
        if not want or k.cls(e) in want: print(i + 1, k.cls(e), k.path(i + 1), e[4], hex(e[5]))
