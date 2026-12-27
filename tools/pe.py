"""Read-only helpers for looking around the game's program file."""
import re, struct, subprocess, sys, os, glob

EXE = r'C:/Program Files (x86)/Steam/steamapps/common/BioShock Remastered/Build/Final/BioshockHD.exe'
data = open(EXE, 'rb').read()
_pe = struct.unpack_from('<I', data, 0x3c)[0]
BASE = struct.unpack_from('<I', data, _pe + 24 + 28)[0]
_first = _pe + 24 + struct.unpack_from('<H', data, _pe + 20)[0]
SECTIONS = []
for i in range(struct.unpack_from('<H', data, _pe + 6)[0]):
    vs, va, rs, ro = struct.unpack_from('<IIII', data, _first + 40 * i + 8)
    SECTIONS.append((data[_first + 40 * i:_first + 40 * i + 8].rstrip(b'\0').decode(), BASE + va, ro, rs))

def off(va):
    for _, start, ro, rs in SECTIONS:
        if start <= va < start + rs: return va - start + ro

def va(o):
    for _, start, ro, rs in SECTIONS:
        if ro <= o < ro + rs: return start + o - ro

def refs(address):
    return [va(m.start()) for m in re.finditer(re.escape(struct.pack('<I', address)), data)]

def text_at(address):
    o = off(address)
    if o is None: return None
    for enc, step in (('utf-16le', 2), ('ascii', 1)):
        end = o
        while end + step <= len(data) and data[end:end + step] != b'\0' * step and end - o < 120: end += step
        try: s = data[o:end].decode(enc)
        except UnicodeDecodeError: continue
        if len(s) >= 3 and all(32 <= ord(c) < 127 or c in '\n\t' for c in s): return repr(s)

def disasm(start, end):
    tool = glob.glob(r'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC/*/bin/Hostx64/x86/dumpbin.exe')[0]
    out = subprocess.run([tool, '/nologo', '/disasm:nobytes', '/range:0x%X,0x%X' % (start, end), EXE],
                         capture_output=True, text=True).stdout
    lines = []
    for line in out.splitlines():
        m = re.match(r'  ([0-9A-F]{8}): (.*)', line)
        if not m: continue
        note = ''
        for h in re.findall(r'\b([0-9A-F]{8})h\b', m.group(2)):
            s = text_at(int(h, 16))
            if s: note = '   ; ' + s
        lines.append(m.group(1) + ' ' + m.group(2) + note)
    return lines

if __name__ == '__main__':
    print('\n'.join(disasm(int(sys.argv[1], 16), int(sys.argv[2], 16))))
