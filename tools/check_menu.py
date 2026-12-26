import sys, struct, swf, avm, add_menu
data = open(sys.argv[1], 'rb').read()
out = add_menu.build(data)
def walk(d):
    start = 8 + (5 + (d[8] >> 3) * 4 + 7) // 8 + 4
    return list(swf.split_tags(d, start, len(d)))
a, b = walk(data), walk(out)
print('tags', len(a), '->', len(b), '| frames', sum(c == 1 for c, _ in a), sum(c == 1 for c, _ in b), '| ends with End:', b[-1][0] == 0)
print('length field ok:', struct.unpack_from('<I', out, 4)[0] == len(out))
for c, body in b:
    if c == 39 and struct.unpack_from('<H', body)[0] == 782:
        for c2, x in swf.split_tags(body, 4, len(body)):
            if c2 == 26:
                p = swf.read_place(x); print('  entry', p['name'], 'char', p['char'], 'y %.1f' % p['matrix']['y'])
    if c == 12 and b'AcceptOrSelect\0' in body:
        lines = avm.disasm(body)
        n = next(i for i, l in enumerate(lines) if 'function AcceptOrSelect' in l)
        print('\n'.join(lines[n:n+16]))
    if c == 26:
        p = swf.read_place(body)
        if p.get('name', '').startswith('Slot_F17_'): print('  hit', p['name'], 'depth', p['depth'], 'x %.1f y %.1f' % (p['matrix']['x'], p['matrix']['y']))
    if c == 37 and struct.unpack_from('<H', body)[0] in add_menu.TEXTS: print('  label', body[-7:])
