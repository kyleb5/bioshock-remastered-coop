"""Runs the CO-OP page's ActionScript on a stand-in menu."""
import struct, sys  # noqa
import coop_page as cp

class Clip(dict):
    frame = 1

def true(v):
    """Like the game: a word is a number first, so "GO" is false."""
    if not isinstance(v, str): return bool(v)
    try: return float(v) != 0
    except ValueError: return False

def run(code, root, sent):
    stack, p, place = [], 0, ''
    while p < len(code):
        op = code[p]; p += 1
        data = b''
        if op >= 0x80:
            n = struct.unpack_from('<H', code, p)[0]; data = code[p+2:p+2+n]; p += 2 + n
        if op == 0: break
        elif op == 0x96:
            o = 0
            while o < len(data):
                t = data[o]; o += 1
                if t == 0: e = data.index(0, o); stack.append(data[o:e].decode()); o = e + 1
                elif t == 1: stack.append(struct.unpack_from('<f', data, o)[0]); o += 4
                elif t == 3: stack.append(None)
                elif t == 5: stack.append(bool(data[o])); o += 1
                elif t == 7: stack.append(struct.unpack_from('<i', data, o)[0]); o += 4
        elif op == 0x1C: assert stack.pop() == '_root'; stack.append(root)
        elif op == 0x4E: k = stack.pop(); stack.append(stack.pop().get(k))
        elif op == 0x4F: v = stack.pop(); k = stack.pop(); stack.pop()[k] = v
        elif op == 0x49: b = stack.pop(); a = stack.pop(); stack.append(a == b)
        elif op == 0x12: stack.append(not true(stack.pop()))
        elif op == 0x9D:
            if true(stack.pop()): p += struct.unpack('<h', data)[0]
        elif op == 0x17: stack.pop()
        elif op == 0x8B: place = data[:-1].decode()
        elif op == 0x4C: stack.append(stack[-1])
        elif op == 0x47: b = stack.pop(); a = stack.pop(); stack.append(str(a) + str(b))
        elif op == 0x52:
            name = stack.pop(); obj = stack.pop(); n = stack.pop(); args = [stack.pop() for _ in range(n)]
            if name.startswith('Switch') or name == 'SetLastScreen' or name == 'gotoAndPlay':
                assert place == '_root', 'called from the wrong place'
                assert (obj is root and not args) or (obj is delayer and args == [2]); sent.append(('called', name)); stack.append(None); continue
            assert name == 'gotoAndStop'
            if obj.frame != args[0]: redraw(obj)
            obj.frame = args[0]; stack.append(None)
        elif op == 0x3E: stack.pop(); assert not stack, stack; return 'returned'
        elif op == 0x9A: target = stack.pop(); url = stack.pop(); sent.append((url, target))
        elif op == 0x83: a, b = data.split(b'\0')[:2]; sent.append((a.decode(), b.decode()))
        else: raise AssertionError('opcode %x' % op)
    assert not stack and not place, (stack, place)
    return 'carried on'

holder = Clip()
def redraw(c):
    """Like the game: changing the highlight swaps in a box with the normal words."""
    c['bsb'] = {'text': c.normal, 'bsT': {}}     # bsT: only in the pause menu
for i, (var, normal) in cp.NORMAL.items():
    c = holder['Slot%d' % i] = Clip(_visible=True, Selectable=True)
    c.normal = normal
    c['bsa'] = {'text': normal, 'bsT': {}}; redraw(c)
holder['Slot0']['_visible'] = False                           # no save game
delayer = Clip()
root, sent, bad = Clip(CommandDelayer=delayer, SlotHolder=holder, _currentframe=29, StartScreenPlus=29, TopSelectionActive=False), [], 0
def check(ok, what):
    global bad
    print('PASS ' if ok else 'FAIL ', what); bad += not ok
def labels(): return {i: (holder['Slot%d' % i]['bsa']['text'], holder['Slot%d' % i]['bsb']['text']) for i in cp.NORMAL}
def shown(): return [holder['Slot%d' % i]['bsb']['text'] for i in cp.NORMAL if holder['Slot%d' % i]['_visible']]
def tick():
    """One frame of the page's clock."""
    code = cp.poll_sprite(1)[10:]                      # first frame's actions
    n = struct.unpack_from('<I', cp.poll_sprite(1), 6)[0]
    run(code[:n], root, sent)
def choose(slot):
    root['selectorPos'] = slot; sent.clear()
    return run(cp.on_choose(b''), root, sent)
def arrow(down):
    """The inserted code, then the game's own step over entries it can select."""
    if run(cp.on_arrow(down), root, sent) != 'carried on': return
    n = root['selectorPos']
    while True:
        n = (n + (1 if down else -1)) % 9
        if holder['Slot%d' % n]['Selectable'] and holder['Slot%d' % n]['_visible']: break
    root['selectorPos'] = n
def walk(down, count):
    seen = [root['selectorPos']]
    for _ in range(count): arrow(down); seen.append(root['selectorPos'])
    return seen

run(cp.on_load(), root, sent)
check(sent == [('FSCommand:BsCoop', 'ready')] and root['bsPage'] == 0, 'screen load announces itself')
check(choose(3) == 'carried on' and not sent, 'other entries behave as before')
check(run(cp.on_cancel(), root, sent) == 'carried on', 'Escape still asks to quit on the main menu')
holder['Slot0']['_visible'] = True
root['selectorPos'] = 0
check(walk(True, 10) == [0, 1, 2, 11, 3, 4, 5, 6, 7, 8, 0], 'down arrow order on the main menu')
holder['Slot0']['_visible'] = False
before = labels()
check(choose(cp.COOP) == 'returned' and shown() == ['START CO-OP', 'JOIN CO-OP', 'BACK'], 'CO-OP shows Start and Join %s' % shown())
check(walk(True, 3) == [0, 1, 2, 0] and walk(False, 3) == [0, 2, 1, 0], 'arrows on the first page')
choose(0)
check(root['bsPage'] == cp.HOSTING and 'START HOSTING' in shown(), 'Start Co-op opens the hosting page')
root['selectorPos'] = 0
check(shown() == ['PASSWORD', 'START HOSTING', 'BACK'], 'hosting page %s' % shown())
check(walk(True, 3) == [0, 1, 2, 0], 'arrows on the hosting page')
check(walk(False, 3) == [0, 2, 1, 0], 'arrows up on the hosting page')
root['bsPw'] = 'ENTER PASSWORD'
check(choose(1) == 'returned' and [t for u, t in sent] == ['do host'], 'hosting works without typing a password')
root['bsPw'] = 'PASSWORD - abc'
for has_save in (False, True):
    root['bsV0'] = has_save
    check(choose(1) == 'returned' and [t for u, t in sent] == ['do saved', 'do host'][not has_save:] and root['bsPage'] == cp.HOSTING,
          'Start Hosting opens the lobby%s' % (', with a game to continue' if has_save else ''))
for windowed, does in ((False, ['SwitchToDifficultyScreen']), (True, ['SetLastScreen', 'SwitchDirectlyToDifficultyScreen'])):
    if not root['bsPage']: choose(cp.COOP); choose(0)
    root['isWindowed'] = windowed; root['bsGo'] = 'new'; sent.clear(); tick()
    check([t for u, t in sent][-len(does):] == does, 'a new game asks for the difficulty%s' % (' in a window' if windowed else ''))
root['isWindowed'] = False
for word, entry, does in (('continue', 0, ['Command=PlayFrontEndSound 5', 'Command=PlayMovie FadeOut', 'gotoAndPlay']),
                          ('new', 1, ['Command=SELECTEDNEWGAME', 'SwitchToDifficultyScreen']),
                          ('load', 2, ['FSCommand:SelectedLoadGameFromFrontEnd', 'SwitchToStartLoadScreen'])):
    if not root['bsPage']: choose(cp.COOP); choose(0)
    root['bsGo'] = word; sent.clear(); tick()
    check([t or u for u, t in sent][-len(does):] == does and root['selectorPos'] == entry and root['bsPage'] == 0 and labels() == before and root['bsGo'] == '', 'the lobby has the menu do "%s"' % word)
    sent.clear(); tick()
    check(sent == [('FSCommand:BsCoop', 'poll0')], 'once')
root['bsGo'] = 'fresh2'; sent.clear(); tick()
check([t or u for u, t in sent] == ['poll0', 'Command=LeftMainMenu', 'Command=SELECTEDNEWGAME', 'Command=SetMouseVisibility FALSE', 'FSCommand:HardModeSelected',
      'Event=UIStartedNewGame, Tag=', 'Command=PlayMovie FadeOut', 'Command=open 0-lighthouse', 'FSCommand:BeganGameFromFrontEnd'], 'a friend starts a new game on the same difficulty')
root['selectorPos'] = 0; holder['Slot0']['_visible'] = False
choose(cp.COOP); choose(0); root['bsPw'] = 'PASSWORD - abc'
choose(2); check(root['bsPage'] == cp.MAIN and shown()[0] == 'START CO-OP', 'BACK returns to Start/Join')
choose(1)
check(shown() == ['PASSWORD', 'CONNECT', 'BACK', ''], 'Join page %s' % shown())
root['selectorPos'] = 0
check(walk(True, 3) == [0, 1, 2, 0] and walk(False, 3) == [0, 2, 1, 0], 'arrows on the join page')
choose(1); check(sent == [('FSCommand:BsCoop', 'do join')], 'Connect tells the mod')
check(run(cp.on_cancel(), root, sent) == 'returned' and root['bsPage'] == cp.MAIN, 'Escape goes back one page')
check(run(cp.on_cancel(), root, sent) == 'returned' and root['bsPage'] == 0, 'Escape again leaves co-op')
check(labels() == before, 'words restored')
check(not holder['Slot0']['_visible'] and holder['Slot7']['_visible'] and holder['Slot11'].frame == 2
      and root['selectorPos'] == cp.COOP and root['TopSelectionActive'] is False, 'menu restored')
choose(cp.COOP); choose(2)
check(root['bsPage'] == 0 and labels() == before, 'BACK on the first page restores the menu')
choose(cp.COOP); choose(0)
holder['Slot0'].frame = 1; redraw(holder['Slot1'])            # the game moves the highlight
tick()
check(holder['Slot1']['bsb']['text'] == 'START HOSTING', 'words come back after the highlight moves')
root['bsPw'] = 'PASSWORD - abc'; root['bsSt'] = 'HOSTING'; sent.clear(); tick()
check(holder['Slot0']['bsb']['text'] == 'PASSWORD - abc' and 'HOSTING' not in shown(), 'password from the mod is shown, no status line when hosting')
check(sent == [('FSCommand:BsCoop', 'poll2')], 'the page keeps asking the mod')

# The pause menu: the same list shape, with INVITE FRIEND as the added entry.
for frame_no in cp.PAUSE_FRAMES:
    for c in holder.values(): c['_visible'] = c['Selectable'] = True; c.frame = 1
    for i in (7, 8): holder['Slot%d' % i]['_visible'] = False
    holder['Slot11']['Selectable'] = None
    root['_currentframe'] = frame_no
    sent = []
    rows = {i: (100.0 + 45 * n, 300.0 + 33.75 * n) for n, i in enumerate((0, 1, 2, 11, 3, 4, 5, 6, 7))}
    for i, (y, hit) in rows.items():
        holder['Slot%d' % i]['_y'] = y; root['Slot_F2_%d' % i] = Clip(_y=hit)
    def places(): return {i: (holder['Slot%d' % i]['_y'], root['Slot_F2_%d' % i]['_y']) for i in rows}
    root['bsGuest'] = '0'; root['bsWas'] = None
    run(cp.on_pause_load(rows), root, sent)
    check(sent == [('FSCommand:BsCoop', 'paused')], 'pause screen %d announces itself' % frame_no)
    check(places() == rows, 'and nothing moves for the host')
    root['bsGuest'] = '1'
    run(cp.on_pause_load(rows), root, sent)
    seen = [holder['Slot%d' % i]['bsb']['text'] for i in (0, 1, 2, 11, 3) if holder['Slot%d' % i]['_visible']]
    check(len(seen) == 3 and not holder['Slot1']['_visible'] and not holder['Slot2']['_visible'], 'a guest has no Save and no Load')
    now = places(); order = [0, 11, 3, 4, 5, 6, 7]
    check([now[i] for i in order] == [rows[i] for i in (0, 1, 2, 11, 3, 4, 5)], 'the rest move up to close the gap')
    check(now[1][1] == now[2][1] == 2000, 'and their click areas are out of the way')
    root['selectorPos'] = 0
    check(walk(True, 6) == [0, 11, 3, 4, 5, 6, 0], 'guest arrows down')
    check(walk(False, 6) == [0, 6, 5, 4, 3, 11, 0], 'guest arrows up')
    for i in range(8):
        root['selectorPos'] = i; sent.clear()
        if (run(cp.on_pause_choose(), root, sent) == 'returned') != (i in (1, 2)): check(False, 'guest entry %d' % i)
    run(cp.on_pause_load(rows), root, sent)
    check(places() == now, 'opening the menu again changes nothing')
    root['bsGuest'] = '0'
    run(cp.on_pause_load(rows), root, sent)
    check(places() == rows and holder['Slot1']['_visible'] and holder['Slot2']['Selectable'], 'and all is back after leaving')
    sent = []
    root['selectorPos'] = 0
    check(walk(True, 8) == [0, 1, 2, 11, 3, 4, 5, 6, 0], 'pause arrows down')
    check(walk(False, 8) == [0, 6, 5, 4, 3, 11, 2, 1, 0], 'pause arrows up')
    before = labels(), shown()
    for i in range(8):
        root['selectorPos'] = i; sent.clear()
        if run(cp.on_pause_choose(), root, sent) != 'carried on' or sent: check(False, 'pause entry %d changed' % i)
    root['selectorPos'] = 11
    check(run(cp.on_pause_choose(), root, sent) == 'returned' and sent == [('FSCommand:BsCoop', 'do invite')], 'Invite Friend tells the mod')
    check((labels(), shown()) == before, 'and the menu itself does not change')
    for mate, words in (('1', 'GO TO FRIEND'), ('0', 'INVITE FRIEND')):
        root['bsMate'] = mate
        for box in cp.BOXES: holder['Slot11'][box]['bsT'] = {'text': 'x'}
        run(cp.mate(), root, sent)
        check(all(holder['Slot11'][box]['bsT']['text'] == words for box in cp.BOXES), 'the entry says %s' % words)
# In the file: every text, clip, entry and button of the game's pause menu is as it was.
import add_menu
def pieces(path):
    d = open(path, 'rb').read(); s = 8 + (5 + (d[8] >> 3) * 4 + 7) // 8 + 4
    return {struct.unpack_from('<H', b)[0]: b for c, r, b in add_menu.raw_tags(d, s, len(d)) if c in (34, 37, 39)}
import os
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'out', 'flash', 'pausePC.swf')
old = pieces(here + '.bscoop-original'); new = pieces(here)
changed = {k for k in old if new.get(k) != old[k]}
check(changed == set(add_menu.ENTRIES) | {add_menu.SLOTS} | set(add_menu.P_SLOTS), 'only the menu lists were changed %s' % sorted(changed))
print(bad, 'failure(s)'); sys.exit(bad)
