# The Block (5 Dec 2026, user: get rid of the people standing on the court): the court's crowd spots (crowdlocator.bin, 56-byte
# records: kind, ?, x, y, z, ...) that lie on or within 3 m of a basketball court (any court rectangle in courtdata.bin) -
# and every seat (kind 3: the game sat people on the court in the air from them) - are moved
# 60 m under the ground, so the game's crowd never stands a person there. Written as a mod file (the game's own archive stays as it
# is): game/mods/envdb/data/environment/<court>/crowdlocator.bin AND the same file under game/mods/environment/... (the crowd files are in envdb.big and in the court's environment.big; copy the output to both). Delete those files to undo. Made from the INSTALLED data.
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
# (6 Dec 2026, confirmed in memory with only the north stand's seats switched on: the seated man's skeleton was at world (1.97, 18.37),
# the mirror of seat (2.22, -18.46) - the game puts every crowd spot at z NEGATED. The spots themselves are laid out right (the seats
# match the bleachers in the world), so every kept spot is written with z negated and lands where it was made for; the in/out tests
# below use the spot as laid out.
# (6 Dec 2026, later: WRONG - the 'skeleton at (1.97, 18.37)' was the user's own player (he starts at (2.03, 18.16)). Traced in memory
# over three more loads with the north stand kept: the crowd table is used exactly as written, nobody was put on the main court, so
# there is no mirror. What did change between loads: the court's crowd file is in TWO archives - envdb.big (modded) and the court's
# own environment.big (it was NOT modded, so some loads used the original spots). The mod file now goes into both:
# game/mods/envdb/... and game/mods/environment/data/environment/<court>/crowdlocator.bin.)
MIRROR_EITHER = {}
# (6 Dec 2026, later still: the runtime now fixes a flipped load itself - blockmode.cpp CrowdKeeper puts anyone the flip lands on a
#  court back on his bleacher, using game/mods/theblock/crowdzone_<court>.txt - so both bleachers keep their seats again.)
# (6 Dec 2026, user's screen right after: two men sitting in the air on the main court, between the player (world -0.6, 22.2) and the
#  red court - exactly where the north stand's seats land mirrored. So the mirror IS real, just not every load (three loads in a row
#  had none). Back to the both-ways test: the north stand stays empty, nobody sits on the main court.)
COMPENSATE_Z = {}
BLEACHERS = { 'hometown_playground': [(9.9, 14.0, -9.8, 9.8), (-4.2, 4.6, -18.8, -14.8)] }   # seats this close to a court go (tested: one of them sat a person on the court); the bleachers further out stay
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
# --designed: keep every spot that is fine AS LAID OUT (no mirror test) - for testing whether the game really mirrors
args = [a for a in sys.argv[1:] if a != '--designed']
if '--designed' in sys.argv: MIRROR_EITHER = {}
env, out = args[0], args[1]
for court in args[2:]:
    fs = big_files(os.path.join(env, court, 'environment.big'), ['courtdata.bin', 'crowdlocator.bin'])
    if 'crowdlocator.bin' not in fs: print(court, 'no crowd'); continue
    rects = courts(fs.get('courtdata.bin', b'')); d = bytearray(fs['crowdlocator.bin']); n = 0
    enc = ENCLOSURE.get(court); stands = BLEACHERS.get(court, [])
    def ok(kind, x, z):
        # a spot is fine where it would put a person: outside the fence, or (a seat) on one of the real bleachers inside it
        if kind == 3 and any(b[0] < x < b[1] and b[2] < z < b[3] for b in stands): return True
        if enc and enc[0] - 0.5 < x < enc[1] + 0.5 and enc[2] - 0.5 < z < enc[3] + 0.5: return False
        if any(r[0] - MARGIN < x < r[1] + MARGIN and r[2] - MARGIN < z < r[3] + MARGIN for r in rects): return False
        return True
    for i in range(len(d) // 56):
        x, y, z = struct.unpack('>3f', d[i*56+8:i*56+20]); kind = struct.unpack('>I', d[i*56:i*56+4])[0]
        # (6 Dec 2026, traced over several loads: the same seats put people on their stand on one load and on the main court on the
        #  next - the game lays the venue's crowd out either as made or mirrored front-to-back (z negated), its choice each load. So a
        #  spot stays only if BOTH ways it puts its person somewhere fine. The east stand is symmetric and keeps everyone; the north
        #  stand's mirror is the middle of the main court, so it stays empty.)
        if MIRROR_EITHER.get(court) and not (ok(kind, x, z) and ok(kind, x, -z)): gone(d, i); n += 1; continue
        if not MIRROR_EITHER.get(court) and not ok(kind, x, z): gone(d, i); n += 1; continue
    os.makedirs(os.path.join(out, court), exist_ok=True)
    open(os.path.join(out, court, 'crowdlocator.bin'), 'wb').write(bytes(d))
    if False:   # (walker points: not shown to be mirrored - left as the game has them)
        # the walkers' path points (crowdkeypoint.bin, 32-byte records: x, y, z, heading, ...) get the same z fix, so the people walking
        # by use the sidewalks they were laid out on
        kp = big_files(os.path.join(env, court, 'environment.big'), ['crowdkeypoint.bin']).get('crowdkeypoint.bin')
        if kp:
            k = bytearray(kp)
            for j in range(len(k) // 32):
                zz = struct.unpack('>f', k[j*32+8:j*32+12])[0]; k[j*32+8:j*32+12] = struct.pack('>f', -zz)
            open(os.path.join(out, court, 'crowdkeypoint.bin'), 'wb').write(bytes(k)); print(court, len(k) // 32, 'walker points fixed')
    print(court, len(rects), 'courts,', n, 'of', len(d) // 56, 'crowd spots taken off the courts')
