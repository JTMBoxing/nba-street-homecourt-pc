# aptkit.py - reader for EA "Apt" menu movies (NBA Street Homecourt, Xbox 360: BIG-ENDIAN) - step 1 of the native-UI work.
# An Apt movie comes as two files inside each fe.big screen archive: entry 0 "Apt Data:1:7:4" (the movie) and entry 1 "Apt constant file"
# (strings / numbers used by the bytecode).  Layout as in the known EA Apt format (characters, frames, frame items), byte order big-endian.
#   python aptkit.py <movie file> <constant file>      -> prints the movie tree
import struct, sys

CHAR = {1: 'Shape', 2: 'Text', 3: 'Font', 4: 'Button', 5: 'Sprite', 6: 'Sound', 7: 'Image', 8: 'Morph', 9: 'Movie', 10: 'StaticText', 11: 'None', 12: 'Video'}
ITEM = {1: 'Action', 2: 'FrameLabel', 3: 'PlaceObject', 4: 'RemoveObject', 5: 'BackgroundColor', 6: 'StartSound', 7: 'StartSoundStream', 8: 'InitAction'}

class Apt:
    def __init__(self, data, const=None):
        self.d = data; self.c = const
        assert data[:9] == b'Apt Data:', 'not an Apt movie'
        self.consts = self.read_consts(const) if const else []
        movie = self.entry_offset if const else 0xd0
        self.movie = self.character(movie)
    def u(self, o): return struct.unpack('>I', self.d[o:o+4])[0]
    def i(self, o): return struct.unpack('>i', self.d[o:o+4])[0]
    def f(self, o): return struct.unpack('>f', self.d[o:o+4])[0]
    def s(self, o):
        if not o or o >= len(self.d): return None
        e = self.d.find(b'\0', o); return self.d[o:e].decode('latin1')
    def read_consts(self, c):
        assert c[:17] == b'Apt constant file'
        self.entry_offset, n, items = struct.unpack('>III', c[20:32])
        out = []
        for k in range(n):
            t, v = struct.unpack('>II', c[items + 8*k: items + 8*k + 8])
            if t == 1: e = c.find(b'\0', v); out.append(('str', c[v:e].decode('latin1')))
            elif t == 4: out.append(('int', struct.unpack('>i', struct.pack('>I', v))[0]))
            else: out.append(('t%d' % t, v))
        return out
    def frames(self, cnt, off):
        fr = []
        for k in range(cnt):
            ic, io = self.u(off + 8*k), self.u(off + 8*k + 4); items = []
            for j in range(ic):
                p = self.u(io + 4*j); t = self.u(p); it = {'type': ITEM.get(t, t), 'at': p}
                if t == 2: it['label'] = self.s(self.u(p + 4))
                elif t == 3:
                    flags, depth, cid = self.u(p + 4), self.i(p + 8), self.i(p + 12)
                    it.update(flags=flags, depth=depth, char=cid, matrix=[round(self.f(p + 16 + 4*m), 3) for m in range(6)], name=self.s(self.u(p + 48)) if self.u(p + 48) else None)
                elif t == 4: it['depth'] = self.i(p + 4)
                elif t in (1, 8): it['code_at'] = self.u(p + 4) if t == 1 else self.u(p + 8)
                items.append(it)
            fr.append(items)
        return fr
    def character(self, o):
        if not o: return None
        t = self.u(o); sig = self.u(o + 4); c = {'type': CHAR.get(t, t), 'at': o}
        if sig != 0x09876543: c['bad_signature'] = hex(sig); return c
        if t == 9:      # Movie
            c.update(frames=self.frames(self.u(o + 16), self.u(o + 20)), nchars=self.u(o + 28), chars_at=self.u(o + 32), width=self.u(o + 36), height=self.u(o + 40),
                     imports=[(self.s(self.u(self.u(o + 52) + 16*k)), self.s(self.u(self.u(o + 52) + 16*k + 4))) for k in range(self.u(o + 48))],
                     exports=[(self.s(self.u(self.u(o + 60) + 8*k)), self.u(self.u(o + 60) + 8*k + 4)) for k in range(self.u(o + 56))])
            c['children'] = []
            for k in range(c['nchars']):
                p = self.u(c['chars_at'] + 4*k)
                c['children'].append(self.character(p) if p and p != o else None)
        # every character: type, signature, 2 words, then its data (NBA Street Homecourt layout, checked on stdPopup)
        elif t == 5:    # Sprite: frame count, frames
            c['frames'] = self.frames(self.u(o + 16), self.u(o + 20))
        elif t == 2:    # Text field: bounds, font, align, colour (ARGB), size, read-only / multi-line / word-wrap, text, variable
            c.update(bounds=[round(self.f(o + 16 + 4*m), 1) for m in range(4)], font=self.u(o + 32), align=self.u(o + 36), color=hex(self.u(o + 40)), size=round(self.f(o + 44), 1),
                     flags=(self.u(o + 48), self.u(o + 52), self.u(o + 56)), text=self.s(self.u(o + 60)), var=self.s(self.u(o + 64)))
        elif t == 3:    # Font
            c['name'] = self.s(self.u(o + 16))
        elif t == 7:    # Image: texture id
            c['texture'] = self.u(o + 16)
        return c

def show(apt):
    m = apt.movie
    print('movie %dx%d, %d characters, %d frames, imports %s, exports %s' % (m['width'], m['height'], m['nchars'], len(m['frames']), m['imports'], m['exports']))
    for k, ch in enumerate(m['children']):
        if not ch: continue
        extra = {kk: vv for kk, vv in ch.items() if kk not in ('frames', 'children', 'at', 'type')}
        print(' char %2d %-10s %s' % (k, ch['type'], extra))
        for fi, fr in enumerate(ch.get('frames', [])):
            for it in fr:
                if it['type'] in ('PlaceObject', 'FrameLabel'): print('      frame %d %s' % (fi, {kk: vv for kk, vv in it.items() if kk != 'at'}))
    for fi, fr in enumerate(m['frames']):
        for it in fr:
            if it['type'] in ('PlaceObject', 'FrameLabel'): print(' movie frame %d %s' % (fi, {kk: vv for kk, vv in it.items() if kk != 'at'}))
    strs = [v for t, v in apt.consts if t == 'str']
    print('%d constants (%d strings), e.g. %s' % (len(apt.consts), len(strs), strs[:12]))

if __name__ == '__main__':
    a = Apt(open(sys.argv[1], 'rb').read(), open(sys.argv[2], 'rb').read() if len(sys.argv) > 2 else None)
    show(a)

# ---------------------------------------------------------------- action bytecode (SWF-style opcodes; >= 0x80: operands start at the
# next 4-byte boundary, big-endian; strings / lists are file offsets; push items are constant-file item indices)
OPS = {0x00: 'End', 0x04: 'NextFrame', 0x05: 'PrevFrame', 0x06: 'Play', 0x07: 'Stop', 0x0A: 'Add', 0x0B: 'Subtract', 0x0C: 'Multiply', 0x0D: 'Divide',
       0x0E: 'Equals', 0x0F: 'Less', 0x10: 'And', 0x11: 'Or', 0x12: 'Not', 0x13: 'StringEquals', 0x14: 'StringLength', 0x15: 'StringExtract', 0x17: 'Pop',
       0x18: 'ToInteger', 0x1C: 'GetVariable', 0x1D: 'SetVariable', 0x20: 'SetTarget2', 0x21: 'StringAdd', 0x22: 'GetProperty', 0x23: 'SetProperty',
       0x24: 'CloneSprite', 0x25: 'RemoveSprite', 0x26: 'Trace', 0x27: 'StartDrag', 0x28: 'EndDrag', 0x29: 'StringLess', 0x30: 'RandomNumber', 0x34: 'GetTime',
       0x3A: 'Delete', 0x3B: 'Delete2', 0x3C: 'DefineLocal', 0x3D: 'CallFunction', 0x3E: 'Return', 0x3F: 'Modulo', 0x40: 'NewObject', 0x41: 'DefineLocal2',
       0x42: 'InitArray', 0x43: 'InitObject', 0x44: 'TypeOf', 0x45: 'TargetPath', 0x46: 'Enumerate', 0x47: 'Add2', 0x48: 'Less2', 0x49: 'Equals2', 0x4A: 'ToNumber',
       0x4B: 'ToString', 0x4C: 'PushDuplicate', 0x4D: 'StackSwap', 0x4E: 'GetMember', 0x4F: 'SetMember', 0x50: 'Increment', 0x51: 'Decrement', 0x52: 'CallMethod',
       0x53: 'NewMethod', 0x54: 'InstanceOf', 0x55: 'Enumerate2', 0x60: 'BitAnd', 0x61: 'BitOr', 0x62: 'BitXor', 0x63: 'BitLShift', 0x64: 'BitRShift',
       0x65: 'BitURShift', 0x66: 'StrictEquals', 0x67: 'Greater', 0x68: 'StringGreater', 0x69: 'Extends', 0x2A: 'Throw', 0x2B: 'CastOp', 0x2C: 'ImplementsOp',
       0x81: 'GotoFrame', 0x83: 'GetURL', 0x87: 'StoreRegister', 0x88: 'ConstantPool', 0x8A: 'WaitForFrame', 0x8B: 'SetTarget', 0x8C: 'GotoLabel',
       0x8E: 'DefineFunction2', 0x94: 'With', 0x96: 'Push', 0x99: 'Jump', 0x9A: 'GetURL2', 0x9B: 'DefineFunction', 0x9D: 'If', 0x9E: 'Call', 0x9F: 'GotoFrame2'}

def disasm(apt, at, limit=100000, out=None, depth=0, pool=None):
    d, u = apt.d, apt.u
    pool = list(pool) if pool else []; lines = out if out is not None else []; p = at; end = at + limit
    def citem(i):
        t, v = apt.citems[i]
        if t == 8: return repr(pool[v]) if v < len(pool) else 'pool%d' % v
        if t == 1: return repr(v)
        if t == 4: return str(struct.unpack('>i', struct.pack('>I', v))[0])
        if t == 5: return str(round(struct.unpack('>f', struct.pack('>I', v))[0], 3))
        return '%s:%d' % ({3: 'undef', 6: 'bool', 7: 'reg'}.get(t, 't%d' % t), v)
    while p < end and p < len(d):
        op = d[p]; name = OPS.get(op, 'op%02X' % op); q = (p + 4) & ~3 if op >= 0x80 else p + 1
        txt = name
        if op == 0x88:
            n, lst = u(q), u(q + 4); pool = [apt.cstr(u(lst + 4*k)) for k in range(n)]; txt += ' (%d)' % n; q += 8
        elif op == 0x96:
            n, lst = u(q), u(q + 4); txt += ' ' + ', '.join(citem(u(lst + 4*k)) for k in range(n)); q += 8
        elif op in (0x99, 0x9D): txt += ' %+d' % apt.i(q); q += 4
        elif op in (0x87, 0x81, 0x9A, 0x9F, 0x94): txt += ' %d' % u(q); q += 4
        elif op in (0x8B, 0x8C): txt += ' ' + repr(apt.s(u(q))); q += 4
        elif op == 0x83: txt += ' %r %r' % (apt.s(u(q)), apt.s(u(q + 4))); q += 8
        elif op == 0x9B:
            nm, np_, pl, size = apt.s(u(q)), u(q + 4), u(q + 8), u(q + 12)
            txt += ' %s(%s) size %d' % (nm, ', '.join(apt.s(u(pl + 4*k)) for k in range(np_)), size); q += 24
            lines.append('  ' * depth + '%05x %s' % (p, txt)); disasm(apt, q, size, lines, depth + 1, pool); p = q + size; continue
        elif op == 0x8E:
            nm, np_, nreg, flags, pl, size = apt.s(u(q)), u(q + 4), d[q + 8], (d[q + 9] << 8) | d[q + 10], u(q + 12), u(q + 16)
            txt += ' %s(%s) regs %d size %d' % (nm, ', '.join('r%d:%s' % (u(pl + 8*k), apt.s(u(pl + 8*k + 4))) for k in range(np_)), nreg, size); q += 28
            lines.append('  ' * depth + '%05x %s' % (p, txt)); disasm(apt, q, size, lines, depth + 1, pool); p = q + size; continue
        elif op >= 0x80 and op not in OPS: txt += ' ?? %s' % d[q:q+12].hex(); q += 4
        lines.append('  ' * depth + '%05x %s' % (p, txt))
        if op == 0x00: break
        p = q
    return lines

def _cstr(self, i):
    t, v = self.citems[i]
    return self.cstrs.get(i, '#%d' % i)
Apt.cstr = _cstr
_orig_consts = Apt.read_consts
def _read_consts(self, c):
    out = _orig_consts(self, c)
    n, items = struct.unpack('>II', c[24:32]); self.citems = []; self.cstrs = {}
    for k in range(n):
        t, v = struct.unpack('>II', c[items + 8*k: items + 8*k + 8])
        if t == 1: e = c.find(b'\0', v); self.cstrs[k] = c[v:e].decode('latin1'); v = self.cstrs[k]
        self.citems.append((t, v))
    return out
Apt.read_consts = _read_consts
