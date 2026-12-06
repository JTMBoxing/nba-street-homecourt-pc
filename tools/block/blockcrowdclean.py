# The Block (5 Dec 2026, user: get rid of the people standing on the court): the court's crowd spots (crowdlocator.bin, 56-byte
# records: kind, ?, x, y, z, ...) that lie on or within 3 m of a basketball court (any court rectangle in courtdata.bin) -
# except the bleacher seats (kind 3) - are moved
# 60 m under the ground, so the game's crowd never stands a person there. Written as a mod file (the game's own archive stays as it
# is): game/mods/environment/data/environment/<court>/crowdlocator.bin. Delete that file to undo. Made from the INSTALLED data.
#   python blockcrowdclean.py <game/data/environment> <game/mods/environment/data/environment> court [court ...]
import struct, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from blockspots import big_files
MARGIN = 3.0
def courts(cd):
    pts = [struct.unpack('>3f', cd[i:i+12]) for i in range(0, len(cd) - 11, 32)]; out = []
    for i in range(len(pts) - 3):
        q = pts[i:i+4]; xs = [p[0] for p in q]; zs = [p[2] for p in q]; w, l = max(xs) - min(xs), max(zs) - min(zs)
        if (abs(w - 14.7) < 0.8 and abs(l - 22.6) < 0.8) or (abs(l - 14.7) < 0.8 and abs(w - 22.6) < 0.8):
            r = (min(xs), max(xs), min(zs), max(zs))
            if r not in out: out.append(r)
    return out
env, out = sys.argv[1], sys.argv[2]
for court in sys.argv[3:]:
    fs = big_files(os.path.join(env, court, 'environment.big'), ['courtdata.bin', 'crowdlocator.bin'])
    if 'crowdlocator.bin' not in fs: print(court, 'no crowd'); continue
    rects = courts(fs.get('courtdata.bin', b'')); d = bytearray(fs['crowdlocator.bin']); n = 0
    for i in range(len(d) // 56):
        x, y, z = struct.unpack('>3f', d[i*56+8:i*56+20])
        if struct.unpack('>I', d[i*56:i*56+4])[0] == 3: continue   # kind 3: a seat on the bleachers - people sitting there stay
        if any(r[0] - MARGIN < x < r[1] + MARGIN and r[2] - MARGIN < z < r[3] + MARGIN for r in rects):
            d[i*56+12:i*56+16] = struct.pack('>f', y - 60.0); n += 1
    os.makedirs(os.path.join(out, court), exist_ok=True)
    open(os.path.join(out, court, 'crowdlocator.bin'), 'wb').write(bytes(d))
    print(court, len(rects), 'courts,', n, 'of', len(d) // 56, 'crowd spots taken off the courts')
