# The Block (5 Dec 2026): where the story's ballers stand on each court, taken from the court's OWN crowd data.
# Reads data/environment/<court>/environment.big -> courtdata.bin (court geometry: the main court rectangle) and crowdlocator.bin
# (56-byte records: id, type, x, y, z, scale, scale, heading ...), keeps the locators right at the main court's edge (0.3 - 1.8 m
# outside the lines, the spots where the game stands people watching), picks up to 6 that are at least 4 m apart, and writes
# game/mods/theblock/spots_<court>.txt as "court_x court_z heading" lines (court frame: x along the length, z across).
import struct, math, sys, os
def big_files(path, want):
    f = open(path, 'rb'); h = f.read(16); n = struct.unpack('>I', h[8:12])[0]; hl = struct.unpack('>I', h[12:16])[0]; d = f.read(hl); p = 0; out = {}
    for i in range(n):
        off, sz = struct.unpack('>II', d[p:p+8]); p += 8; e = d.index(b'\0', p); nm = d[p:e].decode('latin1'); p = e + 1
        for w in want:
            if nm.endswith(w): f.seek(off); out[w] = f.read(sz)
    return out
def main_court(cd):
    pts = [struct.unpack('>3f', cd[i:i+12]) for i in range(0, len(cd), 32)]
    for i in range(len(pts) - 3):
        q = pts[i:i+4]; xs = [p[0] for p in q]; zs = [p[2] for p in q]
        w, l = max(xs) - min(xs), max(zs) - min(zs)
        if abs(w - 14.7) < 0.6 and abs(l - 22.6) < 0.8: return ((max(xs) + min(xs)) / 2, (max(zs) + min(zs)) / 2, 'z')
        if abs(l - 14.7) < 0.6 and abs(w - 22.6) < 0.8: return ((max(xs) + min(xs)) / 2, (max(zs) + min(zs)) / 2, 'x')
    return (0.0, 0.0, 'z')
def spots(court_dir):
    fs = big_files(os.path.join(court_dir, 'environment.big'), ['courtdata.bin', 'crowdlocator.bin'])
    if 'crowdlocator.bin' not in fs: return [], None
    cx0, cz0, axis = main_court(fs.get('courtdata.bin', b''))
    d = fs['crowdlocator.bin']; cand = []
    for i in range(len(d) // 56):
        fl = struct.unpack('>14f', d[i*56:i*56+56]); wx, wz, head = fl[2] - cx0, fl[4] - cz0, fl[7]
        x, z = (wz, -wx) if axis == 'z' else (wx, wz)
        edge = math.hypot(max(abs(x) - 11.33, 0), max(abs(z) - 7.355, 0))
        if 0.3 < edge < 1.8: cand.append((edge, x, z, head))
    cand.sort(); pick = []
    for e, x, z, h in cand:
        if all(math.hypot(x - p[0], z - p[1]) >= 4.0 for p in pick): pick.append((x, z, h))
        if len(pick) == 6: break
    return pick, (cx0, cz0, axis)
if __name__ == '__main__':
    # writes game/mods/theblock/crowd_<court>.txt: EVERY crowd spot of the court in WORLD coordinates ("x z heading"); the game itself
    # converts them to the court frame (its own conversion) and picks the courtside ones (theblock.cpp)
    env, out = sys.argv[1], sys.argv[2]
    for court in sys.argv[3:]:
        fs = big_files(os.path.join(env, court, 'environment.big'), ['crowdlocator.bin'])
        d = fs.get('crowdlocator.bin', b''); n = 0
        with open(os.path.join(out, 'crowd_%s.txt' % court), 'w', newline='\r\n') as f:
            f.write("# crowd spots of %s in world coordinates (x z heading type) - made by _tools\\block\\blockspots.py from the court's crowdlocator.bin\n" % court)
            f.write("# type = the record's first word: the kind of spot (1 = leaning back against the fence, as the story's own recruits do; 3 = a seat; 8 = standing)\n")
            for i in range(len(d) // 56):
                kind = struct.unpack('>I', d[i*56:i*56+4])[0]
                fl = struct.unpack('>14f', d[i*56:i*56+56]); f.write('%.3f %.3f %.1f %d\n' % (fl[2], fl[4], fl[7], kind)); n += 1
        print(court, n, 'spots')
