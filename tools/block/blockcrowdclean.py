# The Block (5 Dec 2026, user: get rid of the people standing on the court): the court's crowd spots (crowdlocator.bin, 56-byte
# records: kind, ?, x, y, z, ...) that lie on or within 3 m of a basketball court (any court rectangle in courtdata.bin) -
# and every seat (kind 3: the game sat people on the court in the air from them) - are moved
# 60 m under the ground, so the game's crowd never stands a person there. Written as a mod file (the game's own archive stays as it
# is): game/mods/envdb/data/environment/<court>/crowdlocator.bin (the crowd files are read from envdb.big). Delete that file to undo. Made from the INSTALLED data.
#   python blockcrowdclean.py <game/data/environment> <game/mods/envdb/data/environment> court [court ...]
import struct, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from blockspots import big_files
# (6 Dec 2026, user: I don't see the extras all around the map, only keep them off the courts) - standing spots go only when they
# are ON a court or within 1 m of its lines, seats only within 2 m; the west-seat rule is gone (no seat is on a court - checked)
MARGIN = 1.0
SEATNEAR = 2.0
# per court, seats taken out on one side (world x below this): tested 5 Dec on the hometown playground - with the seats west of the
# match court in, the game sat crowd members in the air on the courts; with them out, nobody
SEATS_WEST_OF = {}
# (6 Dec 2026, user: people back on the court - to him the court is the whole fenced playground): every crowd spot INSIDE the fence
# goes (world x0, x1, z0, z1 of the fence, measured for free roam - fence_<court>.txt is the same line in court frame); outside it
# (the lot, the sidewalks, the street, the far blocks) everyone stays
ENCLOSURE = { 'hometown_playground': (-8.9, 16.1, -26.9, 32.5) }
# ...except the seats of the real bleachers inside it (user: I do want people sitting on the bleachers) - checked in the game: the east
# stand beside the red court and the north stand behind its north basket. The other inside seats (along the west fence, by the field
# fence) have no bench under them - that is where people sat on nothing.
BLEACHERS = { 'hometown_playground': [(9.9, 14.0, -9.6, 8.6), (-4.2, 3.7, -18.7, -14.8)] }   # seats this close to a court go (tested: one of them sat a person on the court); the bleachers further out stay
def courts(cd):
    pts = [struct.unpack('>3f', cd[i:i+12]) for i in range(0, len(cd) - 11, 32)]; out = []
    for i in range(len(pts) - 3):
        q = pts[i:i+4]; xs = [p[0] for p in q]; zs = [p[2] for p in q]; w, l = max(xs) - min(xs), max(zs) - min(zs)
        if (abs(w - 14.7) < 0.8 and abs(l - 22.6) < 0.8) or (abs(l - 14.7) < 0.8 and abs(w - 22.6) < 0.8):
            r = (min(xs), max(xs), min(zs), max(zs))
            if r not in out: out.append(r)
    return out
def gone(d, i):
    # (6 Dec 2026, seen in the game: a man sitting in the air on the court exactly over a removed standing spot - the game ignores the
    # spot's height, so sinking it 60 m did not take the person away, it only made him sit on nothing). A removed spot now goes 2 km
    # away (x and z), far past anything drawn.
    x, z = struct.unpack('>f', d[i*56+8:i*56+12])[0], struct.unpack('>f', d[i*56+16:i*56+20])[0]
    d[i*56+8:i*56+12] = struct.pack('>f', x + 2000.0); d[i*56+16:i*56+20] = struct.pack('>f', z + 2000.0)
env, out = sys.argv[1], sys.argv[2]
for court in sys.argv[3:]:
    fs = big_files(os.path.join(env, court, 'environment.big'), ['courtdata.bin', 'crowdlocator.bin'])
    if 'crowdlocator.bin' not in fs: print(court, 'no crowd'); continue
    rects = courts(fs.get('courtdata.bin', b'')); d = bytearray(fs['crowdlocator.bin']); n = 0
    for i in range(len(d) // 56):
        x, y, z = struct.unpack('>3f', d[i*56+8:i*56+20])
        west = court in SEATS_WEST_OF and x < SEATS_WEST_OF[court]
        near = west or any(r[0] - SEATNEAR < x < r[1] + SEATNEAR and r[2] - SEATNEAR < z < r[3] + SEATNEAR for r in rects)
        if struct.unpack('>I', d[i*56:i*56+4])[0] == 3 and near:
            # kind 3 = a seat. Tested 5 Dec: with the seats in, the game sat crowd members on the court next to you (in the air);
            # with every seat taken out they are gone - so all seats go (the bleachers are empty)
            gone(d, i); n += 1; continue
        enc = ENCLOSURE.get(court)
        kind = struct.unpack('>I', d[i*56:i*56+4])[0]
        if kind == 3 and any(b[0] < x < b[1] and b[2] < z < b[3] for b in BLEACHERS.get(court, [])): continue   # a bleacher seat stays
        if enc and enc[0] < x < enc[1] and enc[2] < z < enc[3]:
            gone(d, i); n += 1; continue
        if any(r[0] - MARGIN < x < r[1] + MARGIN and r[2] - MARGIN < z < r[3] + MARGIN for r in rects):
            gone(d, i); n += 1
    os.makedirs(os.path.join(out, court), exist_ok=True)
    open(os.path.join(out, court, 'crowdlocator.bin'), 'wb').write(bytes(d))
    print(court, len(rects), 'courts,', n, 'of', len(d) // 56, 'crowd spots taken off the courts')
