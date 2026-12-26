"""A small ActionScript 1/2 disassembler, enough to follow the menu logic."""
import struct
NAMES = {0x04:'nextframe',0x06:'play',0x07:'stop',0x0A:'add',0x0B:'sub',0x0E:'eq',0x0F:'lt',0x10:'and',0x11:'or',
 0x12:'not',0x13:'streq',0x17:'pop',0x1C:'getvar',0x1D:'setvar',0x21:'strcat',0x22:'getprop',0x23:'setprop',0x3C:'deflocal',
 0x3D:'callfunc',0x3E:'return',0x47:'add2',0x48:'lt2',0x49:'eq2',0x4C:'dup',0x4E:'getmember',0x4F:'setmember',0x50:'inc',
 0x51:'dec',0x52:'callmethod',0x67:'gt',0x66:'stricteq',0x42:'initarray',0x40:'new',0x43:'initobj',0x34:'gettime',0x87:'storereg',
 0x96:'push',0x99:'jump',0x9D:'if',0x83:'geturl',0x9A:'geturl2',0x8C:'gotolabel',0x81:'gotoframe',0x8B:'settarget',0x9B:'func',0x8E:'func2',0x88:'pool'}

def disasm(code, pool=None, indent=''):
    out, p, pool = [], 0, pool if pool is not None else []
    def cstr(b, o):
        e = b.index(b'\0', o); return b[o:e].decode('latin1'), e + 1
    while p < len(code):
        at, op = p, code[p]; p += 1
        data = b''
        if op >= 0x80:
            n = struct.unpack_from('<H', code, p)[0]; data = code[p+2:p+2+n]; p += 2 + n
        name = NAMES.get(op, 'op%02x' % op)
        if op == 0x88:
            o = 2; pool.clear()
            for _ in range(struct.unpack_from('<H', data)[0]):
                s, o = cstr(data, o); pool.append(s)
            continue
        arg = ''
        if op == 0x96:
            o, vals = 0, []
            while o < len(data):
                t = data[o]; o += 1
                if t == 0: s, o = cstr(data, o); vals.append(repr(s))
                elif t == 1: vals.append('%g' % struct.unpack_from('<f', data, o)); o += 4
                elif t in (2, 3): vals.append('null' if t == 2 else 'undef')
                elif t == 4: vals.append('r%d' % data[o]); o += 1
                elif t == 5: vals.append(str(bool(data[o]))); o += 1
                elif t == 6: vals.append('%g' % struct.unpack('<d', data[o+4:o+8] + data[o:o+4])); o += 8
                elif t == 7: vals.append(str(struct.unpack_from('<i', data, o)[0])); o += 4
                elif t == 8: vals.append(repr(pool[data[o]])); o += 1
                elif t == 9: vals.append(repr(pool[struct.unpack_from('<H', data, o)[0]])); o += 2
            arg = ' '.join(vals)
        elif op in (0x99, 0x9D):
            arg = '->%d' % (p + struct.unpack_from('<h', data)[0])
        elif op == 0x83:
            a, o = cstr(data, 0); b, o = cstr(data, o); arg = a + ' ' + b
        elif op in (0x8C, 0x8B):
            arg = cstr(data, 0)[0]
        elif op in (0x9B, 0x8E):
            fname, o = cstr(data, 0)
            size = struct.unpack_from('<H', data, len(data) - 2)[0]
            out.append('%s%d function %s {' % (indent, at, fname))
            out += disasm(code[p:p+size], pool, indent + '  '); out.append(indent + '}')
            p += size
            continue
        out.append('%s%d %s %s' % (indent, at, name, arg))
    return out
