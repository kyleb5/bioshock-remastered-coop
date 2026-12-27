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
        elif isinstance(v, float): data += b'\x01' + struct.pack('<f', v)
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

def as_root(code):
    """Runs code as if it stood on the menu itself. The menu's functions look for
    its variables where the calling code is, and a clip of our own has none."""
    return action(0x8B, b'_root\0') + code + action(0x8B, b'\0')

def go(page):
    return leave() if page == 0 else show(page)

def start_hosting():
    """Opens the lobby, which the mod draws over this page. "saved" says that
    there is a saved game to continue. Without a password the mod makes one up:
    a friend can be invited, or told the one the lobby shows."""
    row = next(i for i, (_, what) in PAGES[HOSTING].items() if what == 'start')
    go_in = when(get('bsV0'), geturl(URL, 'do saved')) + geturl(URL, 'do host')
    return when(on_page(HOSTING), when(is_row(row), go_in + push(Undefined) + RETURN))

LEVELS = ('EasyModeSelected', 'NormalModeSelected', 'HardModeSelected', 'ExtremeModeSelected')

def obey():
    """What the mod asks of the menu, in _root.bsGo. For the host, choosing one
    of the game's own entries. For the friend, starting a new game at the same
    time and on the same difficulty as the host, as the difficulty screen does."""
    def run(command):
        return geturl('FSCommand:RunConsoleCommand', 'Command=' + command)
    def call(name):
        return push(0) + root() + push(name) + CALLMETHOD + POP
    # What the menu itself does for these. SwitchToDifficultyScreen shows the brightness
    # screen first on a full screen; in a window it calls the next one by its bare name,
    # which is not found from here.
    does = {'continue': run('PlayFrontEndSound 5') + run('PlayMovie FadeOut') + put('CommandDelay', push('CONTINUEGAME'))
                        + push(2, 1) + get('CommandDelayer') + push('gotoAndPlay') + CALLMETHOD + POP,
            'new': put('fromNGP', push(False)) + run('SELECTEDNEWGAME') + when(get('isWindowed') + NOT, call('SwitchToDifficultyScreen'))
                   + when(get('isWindowed'), call('SetLastScreen') + call('SwitchDirectlyToDifficultyScreen')),
            'load': geturl('FSCommand:SelectedLoadGameFromFrontEnd', '') + call('SwitchToStartLoadScreen')}
    code = b''
    for word, entry in (('continue', 0), ('new', 1), ('load', 2)):
        code += when(get('bsGo') + push(word) + EQUALS,
                     put('bsGo', push('')) + when(on_page(0) + NOT, leave()) + put('selectorPos', push(entry))
                     + as_root(run('LeftMainMenu') + run('PlayFrontEndSound 2') + does[word]))
    for i, level in enumerate(LEVELS):
        code += when(get('bsGo') + push('fresh%d' % i) + EQUALS,
                     put('bsGo', push('')) + run('LeftMainMenu') + run('SELECTEDNEWGAME') + run('SetMouseVisibility FALSE')
                     + geturl('FSCommand:' + level, '') + geturl('FSCommand:TriggerEffectEvent', 'Event=UIStartedNewGame, Tag=')
                     + run('PlayMovie FadeOut') + run('open 0-lighthouse') + geturl('FSCommand:BeganGameFromFrontEnd', ''))
    return code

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
    code = b''.join(when(get('_currentframe') + f + EQUALS, step) for f in here)
    # A guest has no SAVE and LOAD: down from CONTINUE goes to INVITE FRIEND.
    if down:
        code += b''.join(when(get('_currentframe') + push(n) + EQUALS, when(is_row(0), when(get('bsWas'), into)))
                         for n in PAUSE_FRAMES)
    return code

PAUSE_FRAMES = (2, 48)      # the pause menu, with and without the DLC entries

HOST_ONLY = (1, 2)          # SAVE and LOAD: a player in a friend's game has neither

def mate():
    """The added entry's words, from the mod: INVITE FRIEND, or GO TO FRIEND with one there."""
    # Compared, never taken as true or false: the game counts any word as false.
    # The pause menu's lettering is one clip deeper than the main menu's.
    def words(text):
        return b''.join(slot(COOP) + push(box) + GETMEMBER + push('bsT') + GETMEMBER + push('text', text) + SETMEMBER for box in BOXES)
    return b''.join(when(get('bsMate') + push(n) + EQUALS, words(text)) for n, text in (('1', 'GO TO FRIEND'), ('0', 'INVITE FRIEND')))

def on_pause_load(rows):
    """rows: {slot: (y of the entry, y of its click area)} as this screen has them.
    Asks the mod whether this player is a guest (_root.bsGuest is "1"), and if so
    takes SAVE and LOAD out and closes the gap; put back if it is no longer so."""
    def arrange(guest):
        code = b''
        for i in HOST_ONLY:
            code += set_slot(i, '_visible', push(not guest)) + set_slot(i, 'Selectable', push(not guest))
            code += get('Slot_F2_%d' % i) + push('_y') + push(2000 if guest else rows[i][1]) + SETMEMBER
        for i, (y, hit) in rows.items():
            if i in HOST_ONLY or i == 0:
                continue
            up = [rows[2][n] - rows[0][n] if guest else 0 for n in (0, 1)]
            if y is not None: code += set_slot(i, '_y', push(y - up[0]))
            if hit is not None: code += get('Slot_F2_%d' % i) + push('_y') + push(hit - up[1]) + SETMEMBER
        return code + put('bsWas', push(guest))
    guest = get('bsGuest') + push('1') + EQUALS
    return (set_slot(COOP, 'Selectable', push(True)) + frame(COOP, 1) + geturl(URL, 'paused')
            + mate()
            + when(guest + NOT, when(get('bsWas'), arrange(False))) + when(guest, arrange(True)))

def on_pause_choose():
    """INVITE FRIEND, in the pause menu's AcceptOrSelect: the mod opens Steam's popup."""
    done = push(Undefined) + RETURN
    return (when(is_row(COOP), geturl(URL, 'do invite') + done)
            + when(get('bsWas'), b''.join(when(is_row(i), done) for i in HOST_ONLY)))

def every_frame(cid, code):
    code += b'\0'
    one = struct.pack('<HI', 12 << 6 | 63, len(code)) + code + struct.pack('<H', 1 << 6)
    return struct.pack('<HH', cid, 2) + one + one + struct.pack('<H', 0)

def poll_sprite(cid):
    """A clip that, every frame while a page is up, asks the mod for fresh text
    and writes the words."""
    code = b''.join(when(on_page(page), paint(page)) for page in PAGES)
    return every_frame(cid, code + send('poll') + obey())  # also with no page up: the friend may be waiting there
