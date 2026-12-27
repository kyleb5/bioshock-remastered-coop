"""Prints the scripts of a level as text, from the player's own level file. Read-only."""
import sys, struct, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pkg import *
SIZE = {0: 1, 1: 2, 2: 4, 3: 12, 4: 16}
class Level(Pkg):
    def __init__(s, name):
        super().__init__(MAPS + '\\' + name + '.bsm'); s.tables(); s.memo = {}
    def tags(s, at, end):
        s.p = at; out = []
        while True:
            if s.p >= end: raise ValueError
            i = s.idx(); n = s.i32()
            if not 0 <= i < len(s.names) or not -1 <= n < 100000: raise ValueError
            if i == 0: return out
            name = s.names[i]; info = s.b[s.p]; s.p += 1; t = info & 15; z = info >> 4 & 7; sn = None
            if not 1 <= t <= 15: raise ValueError
            if t == 10: sn = s.name()
            if z < 5: size = SIZE[z]
            else: size = int.from_bytes(s.b[s.p:s.p + (1, 2, 4)[z - 5]], 'little'); s.p += (1, 2, 4)[z - 5]
            k = 0
            if info & 128 and t != 3: k = s.b[s.p]; s.p += 1
            st = s.p; b = s.b
            if st + size > end: raise ValueError
            if t == 3: v = bool(info & 128); size = 0
            elif t == 1: v = b[st]
            elif t == 2: v = struct.unpack_from('<i', b, st)[0]
            elif t == 4: v = round(struct.unpack_from('<f', b, st)[0], 4)
            elif t == 5: v = ('o', s.idx())
            elif t == 6: v = s.name()
            elif t == 9: v = ('a', b[st:st + size], st)
            elif t == 13: v = s.text(st)
            elif t == 10: v = (sn, b[st:st + size].hex() if size != 12 else tuple(round(x) for x in struct.unpack_from('<3f', b, st)))
            else: v = b[st:st + size].hex()
            s.p = st + size
            out.append((name + ('[%d]' % k if k else ''), v))
    def props(s, i):  # export number, from 1
        if i in s.memo: return s.memo[i]
        e = s.exports[i - 1]; r = {}
        if e[4]:
            for skip in [8] + list(range(20, 90)):
                try:
                    r = dict(s.tags(e[5] + skip, e[5] + e[4]))
                    if r: break
                except (ValueError, IndexError, struct.error, UnicodeDecodeError): pass
                except Exception: pass
        s.memo[i] = r; return r
    def text(s, at):
        s.p = at; n = s.idx(); return '"' + (s.b[s.p:s.p + 2 * n - 2].decode('utf-16le', 'replace') if n > 0 else '') + '"'
    def infos(s, v):  # the actions an expression asks, in the order it names them
        s.p = v[2]; n = s.idx(); r = []
        for _ in range(n): r += [x[1] for k, x in s.tags(s.p, v[2] + len(v[1])) if isinstance(x, tuple) and x[0] == 'o' and x[1] > 0]
        return r
    def objs(s, v):  # an array of objects
        s.p = v[2]; n = s.idx(); return [s.idx() for _ in range(n)]
    def show(s, v):
        if isinstance(v, tuple) and v[0] == 'o': return s.path(v[1]) if v[1] else 'None'
        return v
    def dump(s, i, depth, out, seen):
        if i <= 0 or i in seen: return
        seen.add(i); e = s.exports[i - 1]; p = s.props(i); line = []; kids = []
        for k, v in p.items():
            if k == 'OwnerGroups': continue
            if k == 'resolveInfoList':
                try: kids.append(('asks', s.infos(v)))
                except Exception: line.append('asks=?')
            elif isinstance(v, tuple) and v[0] == 'a':
                try: kids.append((k, s.objs(v)))
                except Exception: line.append(k + '=?')
            elif isinstance(v, tuple) and v[0] == 'o' and v[1] > 0 and s.exports[v[1] - 1][2] == i: kids.append((k, [v[1]]))
            elif k not in ('parentScript', 'Outer', 'Tag', 'Level', 'Region', 'Location', 'Physics', 'Texture', 'NextInChain', 'CheckpointTypePadding', 'PhysicsVolume', 'Rotation', 'OwnerGroups'): line.append('%s=%s' % (k, s.show(v)))
        out.append('  ' * depth + s.cls(e) + ' ' + ' '.join(line))
        for k, l in kids:
            if not l: continue
            if len(kids) > 1 or k.lower() not in ('actions',): out.append('  ' * depth + ' .' + k)
            for x in l: s.dump(x, depth + 1, out, seen)
    def scripts(s):
        for i, e in enumerate(s.exports):
            if s.cls(e) in ('Script', 'TrainingScript', 'AIScript') and e[4]:
                out = []; s.dump(i + 1, 0, out, set()); out[0] = '#' + e[3] + ' ' + out[0]; yield '\n'.join(out)
if __name__ == '__main__':
    for t in Level(sys.argv[1]).scripts(): print(t + '\n')
