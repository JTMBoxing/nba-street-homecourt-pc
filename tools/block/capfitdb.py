#!/usr/bin/env python3
"""capfitdb.py - the created player wears the accessory meshes re-made for HIS body (11 Dec 2026, user: gear must fit a created baller
of any size).  tools/block/capfit.py makes cap-<piece>-msh.f1 from an NBA player's <piece>-msh.f1; this points the create-a-player
records of those pieces (cpsubobjectDB.bin, the 0x1EB / 0x1EC records blockcpkits.py added, slot 8) at the cap- file whenever it is
in the models folder.  The NBA players keep their own meshes (characterModelDB.bin is not touched).
Run after blockcpkits.py (which writes the plain names again).  Idempotent.
usage: capfitdb.py <game data/database folder> <mods/charplatform/data/characters/models folder>
"""
import os, struct, sys
db, models = sys.argv[1:3]
p = os.path.join(db, 'cpsubobjectDB.bin'); cp = bytearray(open(p, 'rb').read()); R = 684; n = 0
for o in range(0, len(cp), R):
    h, i, s = struct.unpack('>III', cp[o:o + 12])
    if (h >> 20) not in (0x1EB, 0x1EC) or s != 8: continue
    mesh = cp[o + 16:o + 80].split(b'\0')[0].decode('latin1')
    if mesh.startswith('cap-'): continue
    new = 'cap-' + mesh
    if os.path.exists(os.path.join(models, new)) and len(new) < 64:
        cp[o + 16:o + 80] = new.encode().ljust(64, b'\0'); n += 1
open(p, 'wb').write(cp); print('%d create-a-player accessory records now use the cap- meshes' % n)
