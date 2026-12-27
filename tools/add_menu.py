"""Adds CO-OP to the main menu and INVITE FRIEND to the pause menu, in the player's own pausePC.swf.

Usage: python add_menu.py <path to FlashMovies folder> [--undo]
The original is kept as pausePC.swf.bscoop-original and is always the input.
"""
import hashlib, os, shutil, struct, sys
import swf
import coop_page

EXPECTED = '7bcdb816fc766a5d874e8cfcb48412533aabd6165551869ead32ab3dec5d1e12'
TEXTS, SPRITE, BUTTON, POLL = (1934, 1935, 1936), 1937, 1938, 1939
POLL_DEPTH, ROOT_DEPTH = 900, 901
# INVITE FRIEND: its text, the clip around it, the entry and the click area.
P_TEXT, P_CLIP, P_ENTRY, P_BUTTON = 1940, 1941, 1942, 1943
P_POLL, P_POLL_DEPTH = 1944, 101      # rewrites the entry's words, which the game swaps out with the highlight
P_SLOTS = (172, 1918)              # entry lists of the two pause screens
P_STEP, P_HIT, P_DEPTH = 45, 33.75, 100

def raw_tags(buf, pos, end):
    """(code, whole tag bytes, body) so untouched tags are written back exactly."""
    while pos + 2 <= end:
        start = pos
        head = struct.unpack_from('<H', buf, pos)[0]; pos += 2
        code, n = head >> 6, head & 63
        if n == 63:
            n = struct.unpack_from('<I', buf, pos)[0]; pos += 4
        yield code, buf[start:pos + n], buf[pos:pos + n]
        pos += n
        if code == 0:
            break

def tag(code, body, long=False):
    if len(body) >= 63 or long:
        return struct.pack('<HI', code << 6 | 63, len(body)) + body
    return struct.pack('<H', code << 6 | len(body)) + body

def matrix(x, y, scale=None):
    bits = []
    def put(v, n): bits.extend((v >> (n - 1 - i)) & 1 for i in range(n))
    def signed(values):
        n = max(abs(v).bit_length() for v in values) + 1
        put(n, 5)
        for v in values: put(v & ((1 << n) - 1), n)
    if scale:
        put(1, 1); signed([round(scale[0] * 65536), round(scale[1] * 65536)])
    else:
        put(0, 1)
    put(0, 1)                                    # no rotation
    signed([round(x * 20), round(y * 20)])
    bits += [0] * (-len(bits) % 8)
    return bytes(int(''.join(map(str, bits[i:i + 8])), 2) for i in range(0, len(bits), 8))

def replaced(body, place, depth=None, char=None, mat=None, name=None):
    """A copy of a PlaceObject2 body with some fields changed."""
    b = bytearray(body)
    if mat is not None:
        b[place['matrix_at']:place['matrix_end']] = mat
    if depth is not None: struct.pack_into('<H', b, 1, depth)
    if char is not None: struct.pack_into('<H', b, 3, char)
    if name is not None:
        old = place['name'].encode() + b'\0'
        at = bytes(b).rindex(old)
        b[at:at + len(old)] = name.encode() + b'\0'
    return bytes(b)

SLOT_STEP, HIT_STEP = 42, 31.5     # spacing of the entries and of their click areas
SCREEN, SLOTS = 29, 1376           # root frame and entry list of the start screen
ENTRIES = (751, 755, 759, 763, 767, 772, 777, 1363, 1368)   # its entries

def new_label(body, cid):
    at = body.index(b'FrontEndLoadGame\0')
    return struct.pack('<H', cid) + body[2:at] + b'FrontEndCoop\0CO-OP\0'

def new_sprite(body):
    """A copy of the LOAD GAME entry that shows the new labels."""
    out = b''
    for code, raw, inner in raw_tags(body, 4, len(body)):
        if code == 26:
            p = swf.read_place(inner)
            if p.get('char') in (748, 749, 750):
                raw = tag(26, replaced(inner, p, char=TEXTS[p['char'] - 748]))
        out += raw
    return struct.pack('<H', SPRITE) + body[2:4] + out

def new_button(body):
    """CO-OP's click area: a copy of CREDITS' one that selects slot 11."""
    b = bytearray(struct.pack('<H', BUTTON) + body[2:])
    push3 = b'\x07\x03\x00\x00\x00'
    assert bytes(b).count(push3) == 1
    b[bytes(b).index(push3) + 1] = coop_page.COOP
    return bytes(b)

def moved(body, place, dy):
    m = place['matrix']
    return replaced(body, place, mat=matrix(m['x'], m['y'] + dy, m.get('scale')))

def name_boxes(body):
    """Gives an entry's two text boxes the names the page writes to."""
    out = body[:4]
    for code, raw, inner in raw_tags(body, 4, len(body)):
        if code == 26:
            p = swf.read_place(inner)
            if p['depth'] in (1, 2) and 'char' in p and 'name' not in p:
                assert not p['flags'] & 0xC0, 'unexpected placement'
                name = coop_page.BOXES[p['depth'] - 1].encode() + b'\0'
                raw = tag(26, bytes([inner[0] | 0x20]) + inner[1:] + name)
        out += raw
    return out

def renamed_place(inner, char, name):
    """A placement of another character, with a name added."""
    p = swf.read_place(inner)
    assert 'name' not in p and not p['flags'] & 0xC0, 'unexpected placement'
    inner = replaced(inner, p, char=char)
    return tag(26, bytes([inner[0] | 0x20]) + inner[1:] + name.encode() + b'\0')

def invite_defs(defs):
    """Copies of LOAD's text (152), clip (153), entry (154) and click area (175)."""
    text = defs[152]
    at = text.index(b'MainScreenLoad\0')
    yield 37, struct.pack('<H', P_TEXT) + text[2:at] + b'MainScreenInvite\0INVITE FRIEND\0'
    for old, new, inside, char, names in ((153, P_CLIP, 152, P_TEXT, {1: 'bsT'}),
                                          (154, P_ENTRY, 153, P_CLIP, {1: 'bsa', 3: 'bsb'})):
        body = defs[old]; out = b''
        for code, raw, inner in raw_tags(body, 4, len(body)):
            if code == 26:
                p = swf.read_place(inner)
                if p.get('char') is not None:
                    assert p['char'] == inside
                    raw = renamed_place(inner, char, names[p['depth']])
            out += raw
        yield 39, struct.pack('<H', new) + body[2:4] + out
    b = struct.pack('<H', P_BUTTON) + defs[175][2:]
    push2 = b'\x07\x02\x00\x00\x00'
    assert b.count(push2) == 1
    yield 34, b.replace(push2, b'\x07' + struct.pack('<i', coop_page.COOP))

def before_switch(listing):
    """Start of "switch (selectorPos)": push, getvar, store."""
    hits = [listing[k - 2][0] for k in range(2, len(listing))
            if listing[k][1] == 0x87 and listing[k - 1][1] == 0x1C and listing[k - 2][1] == 0x96]
    assert len(hits) == 1, 'pause menu not as expected; nothing changed'
    return hits[0]

def pause_rows(tags, wanted):
    """{slot: (y of the entry, y of its click area)} on one pause screen, as it will be."""
    frame, lists, holder, hits = 1, {}, None, {}
    for code, raw, body in tags:
        if code == 39 and struct.unpack_from('<H', body)[0] in P_SLOTS:
            new = patch_slots(body, P_STEP, P_ENTRY)
            lists[struct.unpack_from('<H', body)[0]] = {
                int(p['name'][4:]): p['matrix']['y'] for c, r, i in raw_tags(new, 4, len(new)) if c == 26
                for p in [swf.read_place(i)]}
        elif code == 26 and frame == wanted:
            p = swf.read_place(body)
            if p.get('name') == 'SlotHolder':
                holder = p['char']
            elif p.get('name', '').startswith('Slot_F2_'):
                i = int(p['name'][8:])
                hits[i] = p['matrix']['y'] + (P_HIT if i >= 3 else 0)
        elif code == 1:
            frame += 1
    hits[coop_page.COOP] = hits[2] + P_HIT
    entries = lists[holder]
    assert {0, 1, 2, 3, coop_page.COOP} <= set(entries) & set(hits), 'pause menu not as expected'
    number = lambda v: None if v is None else float(v)       # one screen has an entry without a click area, and the reverse
    return {i: (number(entries.get(i)), number(hits.get(i))) for i in sorted(set(entries) | set(hits))}

def patch_pause_script(body, rows):
    body = insert(body, b'AcceptOrSelect', coop_page.on_pause_choose(), before_switch)
    assert body.endswith(b'\x07\0')          # stop, end
    return body[:-2] + coop_page.on_pause_load(rows) + b'\x07\0'

def patch_slots(body, step=SLOT_STEP, char=SPRITE):
    """Puts CO-OP under LOAD GAME and moves everything below it down one place."""
    out, model = b'', None
    for code, raw, inner in raw_tags(body, 4, len(body)):
        if code == 26:
            p = swf.read_place(inner)
            i = int(p['name'][4:])
            if 3 <= i <= 8:
                raw = tag(26, moved(inner, p, step))
            if i == 2:
                model = (inner, p)
        elif code == 1:
            inner1, p1 = model
            m = p1['matrix']
            out += tag(26, replaced(inner1, p1, depth=40, char=char,
                                    mat=matrix(m['x'], m['y'] + step), name='Slot11'))
        out += raw
    return body[:4] + out

def actions(code):
    """(offset, opcode, data) for each action in a function body."""
    p = 0
    while p < len(code):
        at, op, data = p, code[p], b''
        p += 1
        if op >= 0x80:
            n = struct.unpack_from('<H', code, p)[0]
            data = code[p + 2:p + 2 + n]
            p += 2 + n
        yield at, op, data

def insert(body, name, extra, find):
    """Puts code into a function, at the offset that find() picks."""
    size_at, code_at, size = find_function(body, name)
    code = body[code_at:code_at + size]
    listing = list(actions(code))
    at = find(listing)
    for start, op, data in listing:                       # no jump may cross it
        if op in (0x99, 0x9D):
            end = start + 5 + struct.unpack('<h', data)[0]
            assert not (start < at < end or end < at <= start), 'a jump crosses the insert'
    code = code[:at] + extra + code[at:]
    return body[:size_at] + struct.pack('<H', len(code)) + code + body[code_at + size:]

def with_word(word):
    def find(listing):
        hits = [at for at, op, data in listing if op == 0x83 and word in data]
        assert len(hits) == 1, word
        return hits[0]
    return find

def next_entry(math):
    """Start of "r2 = selectorPos +/- 1": push, getmember, push 1, math, store."""
    def find(listing):
        for k in range(4, len(listing)):
            if (listing[k][1] == 0x87 and listing[k - 1][1] == math
                    and listing[k - 2][2] == b'\x07\x01\x00\x00\x00' and listing[k - 3][1] == 0x4E):
                return listing[k - 4][0]
        raise SystemExit('menu navigation not as expected; nothing changed')
    return find

def patch_screen_script(body):
    """The start screen's own script: choosing and backing out."""
    size_at, code_at, size = find_function(body, b'AcceptOrSelect')
    _, sound = [None, None]
    for at, op, data in actions(body[code_at:code_at + size]):
        if op == 0x83 and b'PlayFrontEndSound 2' in data:
            sound = b'\x83' + struct.pack('<H', len(data)) + data
            break
    assert sound
    body = insert(body, b'AcceptOrSelect', coop_page.on_choose(sound), with_word(b'LeftMainMenu'))
    body = insert(body, b'CancelOrExit', coop_page.on_cancel(), lambda listing: 0)
    assert body[0] == 0x88, 'expected the string table first'
    # at the end, once the screen's own setup has run
    assert body.endswith(b'\0')
    return body[:-1] + coop_page.on_load() + b'\0'

def patch_navigation(body):
    body = insert(body, b'UIHighlightDown', coop_page.on_arrow(True), next_entry(0x47))
    return insert(body, b'UIHighlightUp', coop_page.on_arrow(False), next_entry(0x0B))

def find_function(body, name):
    """(offset of the code-size field, offset of the code, size) of a top-level function."""
    p = 0
    while p < len(body):
        op = body[p]; p += 1
        if op < 0x80:
            continue
        n = struct.unpack_from('<H', body, p)[0]; data = p + 2; p = data + n
        if op in (0x8E, 0x9B):
            size = struct.unpack_from('<H', body, p - 2)[0]
            if body[data:body.index(0, data)] == name:
                return p - 2, p, size
            p += size
    raise SystemExit('menu script function %s not found; nothing changed' % name.decode())

def actions(code):
    """(offset, opcode, data) for each action in a function body."""
    p = 0
    while p < len(code):
        at, op, data = p, code[p], b''
        p += 1
        if op >= 0x80:
            n = struct.unpack_from('<H', code, p)[0]
            data = code[p + 2:p + 2 + n]
            p += 2 + n
        yield at, op, data

def patch_script(body):
    """Adds the CO-OP page to the main menu script; Exit moves to entry 9."""
    size_at, code_at, size = find_function(body, b'AcceptOrSelect')
    code = bytearray(body[code_at:code_at + size])

    is8 = b'\x96\x05\x00\x07\x08\x00\x00\x00\x49'        # push 8, equals
    assert bytes(code).count(is8) == 1
    code[bytes(code).index(is8) + 4] = 9

    listing = list(actions(bytes(code)))
    def geturl(word):
        hits = [(at, data) for at, op, data in listing if op == 0x83 and word in data]
        assert hits, word
        return hits[0][0], b'\x83' + struct.pack('<H', len(hits[0][1])) + hits[0][1]
    # Just before the game is told we are leaving the main menu: after the
    # quit-confirmation check, and before any entry is acted on.
    at, _ = geturl(b'LeftMainMenu')
    _, sound = geturl(b'PlayFrontEndSound 2')
    for start, op, data in listing:                       # no jump may cross it
        if op in (0x99, 0x9D):
            end = start + 5 + struct.unpack('<h', data)[0]
            assert not (start < at < end or end < at <= start), 'a jump crosses the insert'
    guard = coop_page.on_choose(sound)
    code[at:at] = guard
    body = body[:size_at] + struct.pack('<H', len(code)) + bytes(code) + body[code_at + size:]

    size_at, code_at, size = find_function(body, b'CancelOrExit')
    back = coop_page.on_cancel()
    body = body[:size_at] + struct.pack('<H', size + len(back)) + back + body[code_at:]

    assert body[0] == 0x88, 'expected the string table first'
    after = 3 + struct.unpack_from('<H', body, 1)[0]
    return body[:after] + coop_page.on_load() + body[after:]

def patch_count(body):
    """Entry count on the main menu: 9 becomes 10."""
    _, code_at, size = find_function(body, b'SwitchToStartScreen')
    wanted = b'\x07\x09\x00\x00\x00\x4f'          # push int 9, set member
    assert body[code_at:code_at + size].count(wanted) == 1
    at = body.index(wanted, code_at)
    return body[:at + 1] + b'\x0a' + body[at + 2:]

def build(data):
    start = 8 + (5 + (data[8] >> 3) * 4 + 7) // 8 + 4
    tags = list(raw_tags(data, start, len(data)))
    defs = {}
    for code, raw, body in tags:
        if code in (34, 37, 39):
            defs[struct.unpack_from('<H', body)[0]] = body
        if code == 26:
            assert swf.read_place(body)['depth'] not in (POLL_DEPTH, ROOT_DEPTH), 'depth already used'
    for cid in TEXTS + (SPRITE, BUTTON, POLL, P_TEXT, P_CLIP, P_ENTRY, P_BUTTON, P_POLL):
        assert cid not in defs, 'character id already used'

    out, frame, done, named, pause, cleared = [], 1, set(), 0, 0, set()
    for code, raw, body in tags:
        if code == 39 and struct.unpack_from('<H', body)[0] in ENTRIES:
            raw = tag(39, name_boxes(body), long=True); named += 1
        if code == 39 and struct.unpack_from('<H', body)[0] == SLOTS:
            for old, new in zip((748, 749, 750), TEXTS):
                out.append(tag(37, new_label(defs[old], new)))
            out.append(tag(39, name_boxes(new_sprite(defs[751])), long=True))
            out.append(tag(34, new_button(defs[1393]), long=True))
            out.append(tag(39, coop_page.poll_sprite(POLL), long=True))
            raw = tag(39, patch_slots(body), long=True); done.add('slots')
        elif code == 39 and struct.unpack_from('<H', body)[0] in P_SLOTS:
            if 'invite' not in done:
                out.extend(tag(c, b, long=True) for c, b in invite_defs(defs)); done.add('invite')
                out.append(tag(39, coop_page.every_frame(P_POLL, coop_page.mate()), long=True))
            raw = tag(39, patch_slots(body, P_STEP, P_ENTRY), long=True); pause += 1
        elif code == 12 and frame in coop_page.PAUSE_FRAMES and b'AcceptOrSelect\x00' in body:
            raw = tag(12, patch_pause_script(body, pause_rows(tags, frame)), long=True); pause += 1
        elif code == 26 and frame in coop_page.PAUSE_FRAMES:
            p = swf.read_place(body)
            assert p['depth'] not in (P_DEPTH, P_POLL_DEPTH), 'depth already used'
            if p.get('name', '').startswith('Slot_F2_') and int(p['name'][8:]) >= 2:
                if p['name'] == 'Slot_F2_2':
                    m = p['matrix']
                    out.append(tag(26, replaced(body, p, depth=P_DEPTH, char=P_BUTTON, name='Slot_F2_11',
                                                mat=matrix(m['x'], m['y'] + P_HIT, m.get('scale'))))); pause += 1
                    out.append(tag(26, struct.pack('<BHH', 0x02, P_POLL_DEPTH, P_POLL)))
                else:
                    raw = tag(26, moved(body, p, P_HIT))
        elif code == 28 and frame - 1 in coop_page.PAUSE_FRAMES and frame not in cleared:
            out.extend(tag(28, struct.pack('<H', d)) for d in (P_DEPTH, P_POLL_DEPTH)); cleared.add(frame)
        elif code == 12 and frame == SCREEN and b'AcceptOrSelect\x00' in body:
            raw = tag(12, patch_screen_script(body), long=True); done.add('choose')
        elif code == 12 and frame == 1 and b'UIHighlightDown\x00' in body:
            raw = tag(12, patch_navigation(body), long=True); done.add('arrows')
        elif code == 26 and frame == SCREEN:
            p = swf.read_place(body)
            name = p.get('name', '')
            if name == 'SlotHolder':          # the page's clock starts with the screen
                out.append(tag(26, struct.pack('<BHH', 0x02, POLL_DEPTH, POLL)))
                done.add('poll')
            elif name.startswith('Slot_F29_'):
                i = int(name.rsplit('_', 1)[1])
                if i == 3:
                    out.append(tag(26, replaced(body, p, depth=ROOT_DEPTH, char=BUTTON, name='Slot_F29_11')))
                    done.add('button')
                if i >= 3:
                    raw = tag(26, moved(body, p, HIT_STEP))
            elif name.endswith('PromoItemPCButton'):
                raw = tag(26, moved(body, p, HIT_STEP))
        elif code == 28 and frame == SCREEN + 1 and 'remove' not in done:
            out.append(tag(28, struct.pack('<H', POLL_DEPTH)))
            out.append(tag(28, struct.pack('<H', ROOT_DEPTH))); done.add('remove')
        out.append(raw)
        if code == 1:
            frame += 1
    expected = {'slots', 'choose', 'arrows', 'poll', 'button', 'remove', 'invite'}
    assert done == expected, 'missing: %s' % (expected - done)
    assert named == len(ENTRIES), 'menu entries not as expected'
    assert pause == 6 and len(cleared) == 2, 'pause menu not as expected'
    result = bytearray(data[:start] + b''.join(out))
    struct.pack_into('<I', result, 4, len(result))
    return bytes(result)

def main():
    folder = sys.argv[1]
    live = os.path.join(folder, 'pausePC.swf')
    backup = live + '.bscoop-original'
    if '--undo' in sys.argv:
        shutil.copyfile(backup, live)
        print('original menu restored')
        return
    if not os.path.exists(backup):
        shutil.copyfile(live, backup)
    data = open(backup, 'rb').read()
    if hashlib.sha256(data).hexdigest() != EXPECTED:
        sys.exit('This is not the menu file the patcher was written for; nothing changed.')
    patched = build(data)
    with open(live + '.tmp', 'wb') as f:
        f.write(patched)
    os.replace(live + '.tmp', live)
    print('CO-OP and INVITE FRIEND added (%d -> %d bytes)' % (len(data), len(patched)))

if __name__ == '__main__':
    main()
