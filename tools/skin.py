"""Takes one texture out of the player's own level file, to look at. Read-only."""
import sys, struct, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pkg import *
def find(k, path):
    for i, e in enumerate(k.exports):
        if e[4] and k.path(i + 1) == path: return e
if __name__ == '__main__':
    k = Pkg(MAPS + '\\' + sys.argv[1] + '.bsm').tables(); e = find(k, sys.argv[2]); d = k.b[e[5]:e[5] + e[4]]
    print(k.cls(e), len(d)); print(d[:400].hex(' '))
    k.p = e[5]
    for n in range(40):
        s = k.p; nm = k.names[k.idx()]; k.i32()
        if nm == 'None': print('end', k.p - e[5]); break
        info = k.b[k.p]; k.p += 1; ty = info & 15; sz = (info >> 4) & 7
        st = ''
        if ty == 10: st = k.name()
        size = [1, 2, 4, 12, 16][sz] if sz < 5 else 0
        if sz == 5: size = k.b[k.p]; k.p += 1
        elif sz == 6: size = struct.unpack_from('<H', k.b, k.p)[0]; k.p += 2
        elif sz == 7: size = struct.unpack_from('<I', k.b, k.p)[0]; k.p += 4
        if info & 0x80 and ty != 3: k.p += 1
        v = k.b[k.p:k.p + size]; 
        if ty != 3: k.p += size
        print(nm, ty, st, size, v[:16].hex(), struct.unpack('<I', v)[0] if size == 4 else '')
