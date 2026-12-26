"""The CO-OP page: ActionScript that relabels the main menu's own entries.

The entries, their highlight and their mouse and keyboard handling are the
game's. Only the labels and what choosing an entry does change.
"""
import struct

# The start screen has slots 0..8. CO-OP is slot 11 (9 and 10 are the game's
# store entries), shown between slot 2 and slot 3.
# Slots in the order they appear on screen, with their label variable and text.
NORMAL = {
    0: ('FrontEndContinue', 'CONTINUE'), 1: ('FrontEndNewGame', 'NEW GAME'),
    2: ('FrontEndLoadGame', 'LOAD GAME'), 11: ('FrontEndCoop', 'CO-OP'),
    3: ('FrontEndCredits', 'CREDITS'), 4: ('DeveloperFilm', 'DIRECTOR COMMENTARY'),
    5: ('FrontEndMuseum', 'MUSEUM'), 6: ('FrontEndChallengeRoom', 'ADDITIONAL CONTENT'),
    7: ('FrontEndOptions', 'OPTIONS'), 8: ('FrontEndQuit', 'EXIT'),
}
COOP = 11
# Each entry's text boxes, named by the patcher: the shadow and the lettering.
BOXES = ('bsa', 'bsb')
MAIN, HOSTING, JOINING = 1, 2, 3
# page -> {slot: (text, action)}. An action of None cannot be chosen (status
# lines); a number opens that page, 0 being the game's own menu. Slots left out
# are hidden.
PAGES = {
    MAIN: {0: ('START CO-OP', HOSTING), 1: ('JOIN CO-OP', JOINING), 2: ('BACK', 0)},
    HOSTING: {0: ('PASSWORD', 'password'), 1: ('START HOSTING', 'start'),
              2: ('BACK', MAIN)},
    JOINING: {0: ('PASSWORD', 'password'), 1: ('CONNECT', 'join'), 2: ('BACK', MAIN),
              11: ('', None)},         # status line, blank until there is news
}
URL = 'FSCommand:BsCoop'
# What the mod shows in the password line while nothing has been typed.
NO_PASSWORD = ('ENTER PASSWORD', 'PASSWORD - _')

def action(op, data=b''):
    return bytes([op]) + (struct.pack('<H', len(data)) + data if op >= 0x80 else b'')

class Undefined:
    pass

def push(*values):
    data = b''
    for v in values:
        if v is Undefined: data += b'\x03'
        elif isinstance(v, bool): data += b'\x05' + bytes([v])
        elif isinstance(v, int): data += b'\x07' + struct.pack('<i', v)
        else: data += b'\x00' + v.encode('latin1') + b'\0'
    return action(0x96, data)

GETVAR, GETMEMBER, SETMEMBER = action(0x1C), action(0x4E), action(0x4F)
EQUALS, NOT, POP, DUP, ADD = action(0x49), action(0x12), action(0x17), action(0x4C), action(0x47)
CALLMETHOD, RETURN, GETURL2 = action(0x52), action(0x3E), action(0x9A, b'\0')

def geturl(url, target):
    return action(0x83, url.encode() + b'\0' + target.encode() + b'\0')

def when(condition, body):
    """if (condition) { body }"""
    return condition + NOT + action(0x9D, struct.pack('<h', len(body))) + body

def root():
    return push('_root') + GETVAR

def get(name):
    return root() + push(name) + GETMEMBER

def put(name, value):
    """_root.name = value, where value is code that leaves one item."""
    return root() + push(name) + value + SETMEMBER

def slot(i):
    return get('SlotHolder') + push('Slot%d' % i) + GETMEMBER

def set_slot(i, name, value):
    return slot(i) + push(name) + value + SETMEMBER

def frame(i, n):
    return push(n, 1) + slot(i) + push('gotoAndStop') + CALLMETHOD + POP

def is_row(n):
    return get('selectorPos') + push(n) + EQUALS

def on_page(n):
    return get('bsPage') + push(n) + EQUALS

def set_text(i, value):
    """slot.box.text = value, for both of the entry's boxes."""
    return b''.join(slot(i) + push(box) + GETMEMBER + push('text') + value + SETMEMBER for box in BOXES)

def paint(page):
    """Writes the page's words. The game swaps a box out when the highlight
    moves, so this is repeated every frame."""
    code = b''
    for i, (text, action) in PAGES[page].items():
        value = get('bsPw') if action == 'password' else get('bsSt') if action is None else push(text)
        code += set_text(i, value)
    return code

def show(page):
    """Arranges the entries for one of the co-op pages."""
    code = put('bsPw', push('PASSWORD')) + put('bsSt', push(''))
    for i in NORMAL:
        _, action = PAGES[page].get(i, (None, None))
        code += set_slot(i, '_visible', push(i in PAGES[page]))
        code += set_slot(i, 'Selectable', push(action is not None))
        code += frame(i, 1)
    return code + put('selectorPos', push(0)) + frame(0, 2) + put('bsPage', push(page)) + paint(page)

def enter():
    """From the game's menu: remembers it, then shows the first co-op page."""
    code = put('bsTop', get('TopSelectionActive')) + put('TopSelectionActive', push(True))
    for i in NORMAL:
        code += put('bsV%d' % i, slot(i) + push('_visible') + GETMEMBER)
        code += put('bsS%d' % i, slot(i) + push('Selectable') + GETMEMBER)
        code += put('bsL%d' % i, slot(i) + push('bsb') + GETMEMBER + push('text') + GETMEMBER)
    return code + show(MAIN)

def leave():
    """Puts the game's menu back, with CO-OP highlighted."""
    code = put('bsPage', push(0)) + put('TopSelectionActive', get('bsTop'))
    for i in NORMAL:
        code += set_slot(i, '_visible', get('bsV%d' % i))
        code += set_slot(i, 'Selectable', get('bsS%d' % i))
        code += frame(i, 1) + set_text(i, get('bsL%d' % i))
    return code + put('selectorPos', push(COOP)) + frame(COOP, 2) + set_text(COOP, get('bsL%d' % COOP))

def send(word):
    """Tells the mod "<word><page>"."""
    return push(URL, word) + get('bsPage') + ADD + GETURL2

def go(page):
    return leave() if page == 0 else show(page)

def start_hosting():
    """Tells the mod to host, then lets the game act as if Continue had been
    chosen, or New Game when there is no save. Nothing returns here: the
    script runs on into the game's own handling of that entry."""
    row = next(i for i, (_, what) in PAGES[HOSTING].items() if what == 'start')
    pick = put('selectorPos', push(1)) + when(get('bsV0'), put('selectorPos', push(0)))
    go_in = geturl(URL, 'do host') + leave() + pick
    for blank in NO_PASSWORD:          # nothing typed yet: stay on the page
        go_in = when(get('bsPw') + push(blank) + EQUALS + NOT, go_in)
    return when(on_page(HOSTING), when(is_row(row), go_in))

def on_choose(sound):
    """Goes into the menu's AcceptOrSelect, before any entry is acted on."""
    done = push(Undefined) + RETURN
    pages = b''
    for page, rows in PAGES.items():
        here = b''
        for i, (_, what) in rows.items():
            if what is None or what == 'start':
                continue
            act = go(what) if isinstance(what, int) else geturl(URL, 'do ' + what)
            here += when(is_row(i), act + done)
        pages += when(on_page(page), here + done)
    in_coop = when(on_page(0) + NOT, sound + pages + done)
    return start_hosting() + in_coop + when(is_row(COOP), sound + enter() + done)

def on_cancel():
    """Goes at the start of CancelOrExit: Escape goes back a page, not to quit."""
    done = push(Undefined) + RETURN
    return (when(on_page(MAIN), leave() + done) + when(on_page(HOSTING), show(MAIN) + done)
            + when(on_page(JOINING), show(MAIN) + done))

def on_load():
    return put('bsPage', push(0)) + set_slot(COOP, 'Selectable', push(True)) + geturl(URL, 'ready')

def on_arrow(down):
    """Goes into UIHighlightUp/Down just before the next entry is worked out, so
    the added entry's place (CO-OP on the main menu, INVITE FRIEND on the
    pause menu) is stepped through between slots 2 and 3."""
    before, after = (2, 3) if down else (3, 2)
    can = slot(COOP) + push('Selectable') + GETMEMBER
    into = put('selectorPos', push(COOP)) + frame(COOP, 2) + push(Undefined) + RETURN
    out_of = put('selectorPos', push(before))       # the game then steps on to the next
    step = when(is_row(before), when(can, into)) + when(is_row(COOP), out_of)
    here = [get('StartScreenPlus')] + [push(n) for n in PAUSE_FRAMES]
    return b''.join(when(get('_currentframe') + f + EQUALS, step) for f in here)

PAUSE_FRAMES = (2, 48)      # the pause menu, with and without the DLC entries

def on_pause_load():
    return set_slot(COOP, 'Selectable', push(True)) + frame(COOP, 1) + geturl(URL, 'paused')

def on_pause_choose():
    """INVITE FRIEND, in the pause menu's AcceptOrSelect: the mod opens Steam's popup."""
    return when(is_row(COOP), geturl(URL, 'do invite') + push(Undefined) + RETURN)

def poll_sprite(cid):
    """A clip that, every frame while a page is up, asks the mod for fresh text
    and writes the words."""
    code = b''.join(when(on_page(page), paint(page)) for page in PAGES)
    code += when(on_page(0) + NOT, send('poll')) + b'\0'
    one = struct.pack('<HI', 12 << 6 | 63, len(code)) + code + struct.pack('<H', 1 << 6)
    return struct.pack('<HH', cid, 2) + one + one + struct.pack('<H', 0)
