"""Writes what add_menu.py changed as copy/insert steps, so the installer can make
the same change to a player's own pausePC.swf without carrying the game's file.
Usage: python make_patch.py <original> <patched> <out>"""
import hashlib, struct, sys
a, b = (open(p, 'rb').read() for p in sys.argv[1:3])
N = 32
at = {}
for i in range(0, len(a) - N, N): at.setdefault(a[i:i + N], i)
def same(i, j):
    n = 0
    while i + n < len(a) and j + n < len(b):
        step = 65536
        if a[i + n:i + n + step] == b[j + n:j + n + step] and i + n + step <= len(a) and j + n + step <= len(b): n += step; continue
        while i + n < len(a) and j + n < len(b) and a[i + n] == b[j + n]: n += 1
        break
    return n
ops, j, fresh, last = [], 0, bytearray(), 0
def flush():
    if fresh: ops.append((1, bytes(fresh))); fresh.clear()
while j < len(b):
    i = last if a[last:last + N] == b[j:j + N] else at.get(b[j:j + N])
    if i is None: fresh.append(b[j]); j += 1; last = min(last + 1, len(a)); continue
    while fresh and i and a[i - 1] == fresh[-1]: fresh.pop(); i -= 1; j -= 1
    n = same(i, j); flush(); ops.append((0, i, n)); j += n; last = i + n
flush()
out = bytearray(b'BSCP' + struct.pack('<III', len(a), len(b), len(ops)) + hashlib.sha256(a).digest() + hashlib.sha256(b).digest())
new = sum(len(o[1]) for o in ops if o[0])
for o in ops: out += struct.pack('<BII', 0, o[1], o[2]) if o[0] == 0 else struct.pack('<BI', 1, len(o[1])) + o[1]
open(sys.argv[3], 'wb').write(out)
print(len(ops), 'steps,', new, 'new bytes,', len(out), 'in all')
