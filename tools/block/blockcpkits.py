#!/usr/bin/env python3
"""blockcpkits.py - make the new NBA kits wearable by a created player (6 Dec 2026, the free-roam clothing store).

A created player is built only from create-a-player parts (data/database/cpsubobjectDB.bin); the new kits live in
characterModelDB.bin (0x1EB... entries). This appends one create-a-player record per new kit part (slots 1 hair, 5 top,
6 shorts, 7 shoes, 8 pieces/accessories) with the SAME hash, so the store can put them in a created player's look.

cpsubobjectDB.bin: 684-byte records, big-endian: hash, id, slot, flags | mesh name (64) | 6 x (colour index, picture name (64))
| 2 more picture names (64 each) | float 1.0 at +616 | zeros.  characterModelDB.bin: 276-byte records: hash, id, slot,
2 bytes | mesh (64) at +14 | colour picture (64) at +78 | normal (64) at +142 | specular (64) at +206.
Colours (user: let me pick different colours): a create-a-player top / shorts / shoes / accessory carries up to 6 colour
pictures and the game picks one. For each colour picture this also adds a record that has only that picture (in all 6 places),
hash 0x1EC00000 + record number * 8 + colour, with 'COLR', the original hash and the colour number at +620. The store offers
them as the colours of that item.
Run again any time: records it added before (0x1EB / 0x1EC hashes) are replaced, nothing else is touched.
usage: blockcpkits.py <game data/database folder>
"""
import os, struct, sys

def main():
    db = sys.argv[1]
    cp = bytearray(open(os.path.join(db, 'cpsubobjectDB.bin'), 'rb').read())
    md = open(os.path.join(db, 'characterModelDB.bin'), 'rb').read()
    R, M = 684, 276
    assert len(cp) % R == 0 and len(md) % M == 0
    flags = {}
    keep = bytearray()
    for o in range(0, len(cp), R):
        h, i, s = struct.unpack('>III', cp[o:o + 12])
        if (h >> 20) in (0x1EB, 0x1EC): continue            # added by an earlier run
        flags.setdefault(s, cp[o + 12:o + 16]); keep += cp[o:o + R]
    cstr = lambda b: b.split(b'\0')[0]
    added = 0
    for o in range(0, len(md), M):
        h, i, s = struct.unpack('>III', md[o:o + 12])
        if (h >> 20) != 0x1EB or s not in (1, 5, 6, 7, 8): continue
        mesh, cm, nm, sm = cstr(md[o + 14:o + 78]), cstr(md[o + 78:o + 142]), cstr(md[o + 142:o + 206]), cstr(md[o + 206:o + 270])
        if not mesh or not cm: continue
        r = bytearray(R)
        r[0:12] = struct.pack('>III', h, i, s); r[12:16] = flags.get(s, b'\0\0\0\0')
        r[16:16 + len(mesh)] = mesh
        for k in range(6):
            p = 80 + 68 * k; r[p:p + 4] = struct.pack('>I', k); r[p + 4:p + 4 + len(cm)] = cm
        r[488:488 + len(nm)] = nm; r[552:552 + len(sm)] = sm
        r[616:620] = struct.pack('>f', 1.0)
        keep += r; added += 1
    base = bytes(keep[:]); colours = 0
    for n, o in enumerate(range(0, len(base), R)):
        h, i, s = struct.unpack('>III', base[o:o + 12])
        if (h >> 20) in (0x1EB, 0x1EC) or s not in (5, 6, 7, 8): continue
        pics = []
        for k in range(6):
            p = base[o + 84 + 68 * k:o + 148 + 68 * k]
            if cstr(p) and p not in pics: pics.append(p)
        if len(pics) < 2: continue
        for k, pic in enumerate(pics):
            r = bytearray(base[o:o + R])
            r[0:4] = struct.pack('>I', 0x1EC00000 + n * 8 + k)
            for j in range(6): q = 84 + 68 * j; r[q:q + 64] = pic
            r[620:632] = b'COLR' + struct.pack('>II', h, k)
            keep += r; colours += 1
    print('%d colour records' % colours)
    open(os.path.join(db, 'cpsubobjectDB.bin'), 'wb').write(keep)
    print('%d create-a-player records, %d of them new-kit parts' % (len(keep) // R, added))

if __name__ == '__main__':
    main()
