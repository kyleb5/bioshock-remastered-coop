import swf, struct
raw, start, tags = swf.load(r'C:/Program Files (x86)/Steam/steamapps/common/BioShock Remastered/ContentBaked/pc/FlashMovies/pausePC.swf.bscoop-original')
T = list(swf.timelines(tags))
fields = {}
for sid, fr, i, code, b in T:
    if code == 37:
        cid = struct.unpack_from('<H', b)[0]
        for w in (b'FrontEndNewGame\0', b'FrontEndQuit\0', b'FrontEndOptions\0', b'FrontEndLoadGame\0', b'FrontEndCredits\0'):
            if w in b: fields[cid] = w[:-1].decode()
print('text fields:', fields)
def users(ids, depth=0):
    found = {}
    for sid, fr, i, code, b in T:
        if code == 26:
            p = swf.read_place(b)
            if p.get('char') in ids:
                m = p.get('matrix', {})
                print('  ' * depth, 'char', p['char'], 'in', sid, 'frame', fr, 'depth', p['depth'], 'at', m.get('x'), m.get('y'), 'name', p.get('name'))
                found[sid] = True
    return set(found) - {0}
level = set(fields)
for d in range(3):
    if not level: break
    level = users(level, d)
