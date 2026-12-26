"""Where a native script function's code is: natives.py GetBoneCoords ..."""
import sys, re, struct, pe
def find(name):
    out = []
    pat = ('exec' + name + '\0').encode('utf-16le')
    for m in re.finditer(re.escape(pat), pe.data):
        o = m.start()
        while pe.data[o - 1] == 0 and 32 < pe.data[o - 2] < 127: o -= 2
        text = pe.data[o:m.end() - 2].decode('utf-16le')
        for r in pe.refs(pe.va(o)):
            for s in pe.refs(r + 4) if r else []:   # the start-up code that fills the table in
                at = pe.data[pe.off(s) - 2:pe.off(s) + 12]
                out.append((text, hex(s), at.hex(' ')))
    return out
if __name__ == '__main__':
    for n in sys.argv[1:]:
        for t in find(n): print(*t)
