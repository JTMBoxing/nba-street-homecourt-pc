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
