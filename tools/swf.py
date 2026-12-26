"""Minimal reader/writer for the uncompressed SWF (version 6) menu file."""
import struct

def split_tags(buf, pos, end):
    """Yields (code, body) for each tag between pos and end."""
    while pos + 2 <= end:
        head = struct.unpack_from('<H', buf, pos)[0]
        pos += 2
        code, length = head >> 6, head & 63
        if length == 63:
            length = struct.unpack_from('<I', buf, pos)[0]
            pos += 4
        yield code, bytes(buf[pos:pos + length])
        pos += length
        if code == 0:
            break

class Bits:
    def __init__(self, data, byte=0):
        self.d, self.p = data, byte * 8
    def u(self, n):
        v = 0
        for _ in range(n):
            v = v * 2 + ((self.d[self.p >> 3] >> (7 - (self.p & 7))) & 1)
            self.p += 1
        return v
    def s(self, n):
        v = self.u(n)
        return v - (1 << n) if n and v >= 1 << (n - 1) else v
    def align(self):
        self.p = (self.p + 7) // 8 * 8
    @property
    def byte(self):
        self.align()
        return self.p // 8

def read_matrix(data, pos):
    b = Bits(data, pos)
    scale = rotate = None
    if b.u(1):
        n = b.u(5); scale = (b.s(n) / 65536, b.s(n) / 65536)
    if b.u(1):
        n = b.u(5); rotate = (b.s(n) / 65536, b.s(n) / 65536)
    n = b.u(5)
    x, y = b.s(n), b.s(n)
    return {'x': x / 20, 'y': y / 20, 'scale': scale, 'rotate': rotate}, b.byte

def read_place(body):
    """PlaceObject2: depth, character, matrix, name."""
    flags = body[0]
    out = {'flags': flags, 'depth': struct.unpack_from('<H', body, 1)[0]}
    p = 3
    if flags & 2:
        out['char'] = struct.unpack_from('<H', body, p)[0]; p += 2
    if flags & 4:
        out['matrix_at'] = p
        out['matrix'], p = read_matrix(body, p)
        out['matrix_end'] = p
    if flags & 8:
        b = Bits(body, p)
        add, mult = b.u(1), b.u(1); n = b.u(4)
        b.u(n * ((4 if mult else 0) + (4 if add else 0)))
        p = b.byte
    if flags & 16:
        p += 2
    if flags & 32:
        end = body.index(b'\0', p)
        out['name'] = body[p:end].decode('latin1'); p = end + 1
    return out

def load(path):
    raw = open(path, 'rb').read()
    assert raw[:3] == b'FWS', 'expected an uncompressed SWF'
    body = raw[8:]
    start = (5 + (body[0] >> 3) * 4 + 7) // 8 + 4
    return raw, start + 8, list(split_tags(raw, start + 8, len(raw)))

def timelines(tags):
    """Yields (sprite id or 0 for the root, frame, tag index, code, body)."""
    frame = 1
    for i, (code, b) in enumerate(tags):
        yield 0, frame, i, code, b
        if code == 1:
            frame += 1
        if code == 39:
            sid = struct.unpack_from('<H', b)[0]
            f = 1
            for j, (c2, b2) in enumerate(split_tags(b, 4, len(b))):
                yield sid, f, j, c2, b2
                if c2 == 1:
                    f += 1
