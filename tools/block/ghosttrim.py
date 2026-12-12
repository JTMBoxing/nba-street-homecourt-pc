#!/usr/bin/env python3
"""ghosttrim.py <in.bin> <out.bin> [first] [last] [tracks] [blend] [stretch: axis(x|z) middle scale]

Background-game recordings (game\\mods\\theblock\\*.bin, written by the game with the file nbash_ghostrec) made ready to loop:
  * only frames first..last are kept (default: the longest stretch where the ball and players 0..tracks-1 are seen);
  * a player missing for a few frames (the game does not skin players that are off screen) is filled in between the frames around
    the gap; the same for the ball;
  * stretch (optional): the game is made longer or shorter along one axis (each player moved as a whole, his body unchanged), so a
    recording from one court fits another whose baskets are further apart (hometown: main court 22.7 m pole to pole, red court 23.7);
  * the loop's ends are picked where the players stand closest to where they started, and the last `blend` frames are blended into
    the first ones, so the loop has no jump.
File: "GHS2", then per frame u32 n, n x (u8 track + 212 x 4 floats: bones c10..c221), u8 has-ball (+ 16 floats: ball matrix c4..c7).
"""
import struct, sys, math

BONES = 212 * 4
TURN_REGS = 116 - 10        # c10..c115 hold bone turns (quaternions), c116.. bone places


def load(path):
    d = open(path, 'rb').read()
    magic, = struct.unpack_from('<I', d, 0)
    assert magic in (0x31534847, 0x32534847), 'not a background-game recording'
    o = 4; frames = []
    while o + 4 <= len(d):
        n, = struct.unpack_from('<I', d, o); o += 4; tr = {}
        for _ in range(n):
            t = d[o]; o += 1; tr[t] = list(struct.unpack_from('<%df' % BONES, d, o)); o += BONES * 4
        ball = None
        if magic == 0x32534847:
            hb = d[o]; o += 1
            if hb: ball = list(struct.unpack_from('<16f', d, o)); o += 64
        frames.append([tr, ball])
    return frames


def lerp_block(a, b, t):
    out = [0.0] * BONES
    for r in range(212):
        i = r * 4; qa = a[i:i + 4]; qb = b[i:i + 4]
        if r < TURN_REGS:
            if sum(x * y for x, y in zip(qa, qb)) < 0: qb = [-x for x in qb]
            q = [x + (y - x) * t for x, y in zip(qa, qb)]; l = math.sqrt(sum(x * x for x in q)) or 1.0
            out[i:i + 4] = [x / l for x in q]
        else:
            out[i:i + 4] = [x + (y - x) * t for x, y in zip(qa, qb)]
    return out


def lerp_ball(a, b, t):
    # (the turn part of the ball matrix is lerped as well - good enough over a few frames)
    return [x + (y - x) * t for x, y in zip(a, b)]


def fill(frames, tracks, maxgap=30):
    for k in list(range(tracks)) + ['ball']:
        get = (lambda f: f[1]) if k == 'ball' else (lambda f, k=k: f[0].get(k))
        i = 0
        while i < len(frames):
            if get(frames[i]) is None:
                j = i
                while j < len(frames) and get(frames[j]) is None: j += 1
                if i > 0 and j < len(frames) and j - i <= maxgap:
                    a, b = get(frames[i - 1]), get(frames[j])
                    for m in range(i, j):
                        t = (m - i + 1) / (j - i + 1)
                        if k == 'ball': frames[m][1] = lerp_ball(a, b, t)
                        else: frames[m][0][k] = lerp_block(a, b, t)
                i = j
            else:
                i += 1


def root(block): return block[(116 - 10) * 4], block[(116 - 10) * 4 + 2]


def stretch(frames, axis, mid, scale):
    c = 0 if axis == 'x' else 2
    for tr, ball in frames:
        for k, b in tr.items():
            rx, rz = root(b); r = (rx, rz)[c // 2]; dlt = (r - mid) * (scale - 1)
            for reg in range(TURN_REGS, 212):     # bone places: world points near the player's root (the other registers there are not)
                i = reg * 4
                if abs(b[i] - rx) < 2.5 and abs(b[i + 2] - rz) < 2.5: b[i + c] += dlt
        if ball: ball[12 + c] += (ball[12 + c] - mid) * (scale - 1)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    tracks = int(sys.argv[5]) if len(sys.argv) > 5 else 6
    blend = int(sys.argv[6]) if len(sys.argv) > 6 else 30
    frames = load(src)
    fill(frames, tracks)
    if len(sys.argv) > 9: stretch(frames, sys.argv[7], float(sys.argv[8]), float(sys.argv[9]))
    ok = [all(k in f[0] for k in range(tracks)) and f[1] is not None for f in frames]
    if len(sys.argv) > 4:
        a0, b0 = int(sys.argv[3]), int(sys.argv[4])
    else:
        best = (0, 0, -1); s = None
        for i, g in enumerate(ok + [False]):
            if g and s is None: s = i
            if not g and s is not None:
                if i - 1 - s > best[2] - best[1]: best = (0, s, i - 1)
                s = None
        a0, b0 = best[1], best[2]
    print('clean stretch: frames %d..%d (%.1f s)' % (a0, b0, (b0 - a0 + 1) / 60))
    # loop ends: players and ball closest to the start
    def dist(i, j):
        fi, fj = frames[i], frames[j]
        s = sum(math.dist(root(fi[0][k]), root(fj[0][k])) for k in range(tracks))
        return s + math.dist(fi[1][12:15], fj[1][12:15])
    best = None
    for a in range(a0, min(b0, a0 + 300), 2):
        for b in range(max(a + 1200, b0 - 900), b0 + 1, 2):
            v = dist(a, b)
            if best is None or v < best[0]: best = (v, a, b)
    v, a, b = best
    print('loop: frames %d..%d (%.1f s), players %.1f m in all from where they started' % (a, b, (b - a) / 60, v))
    out = frames[a:b]
    # blend the end into the start
    n = min(blend, len(out) // 4)
    for m in range(n):
        t = (m + 1) / (n + 1); fe = out[len(out) - n + m]
        # aim: the frame that follows the end blends into the frame the loop starts with
        tgt = out[m]
        for k in range(tracks): fe[0][k] = lerp_block(fe[0][k], tgt[0][k], t * t)
        fe[1] = lerp_ball(fe[1], tgt[1], t * t)
    with open(dst, 'wb') as f:
        f.write(struct.pack('<I', 0x32534847))
        for tr, ball in out:
            ks = [k for k in range(tracks) if k in tr]
            f.write(struct.pack('<I', len(ks)))
            for k in ks: f.write(struct.pack('<B', k)); f.write(struct.pack('<%df' % BONES, *tr[k]))
            f.write(struct.pack('<B', 1 if ball else 0))
            if ball: f.write(struct.pack('<16f', *ball))
    xs = [root(tr[k])[0] for tr, _ in out for k in range(tracks)]; zs = [root(tr[k])[1] for tr, _ in out for k in range(tracks)]
    print('wrote %s: %d frames, %d ballers; players x %.1f..%.1f z %.1f..%.1f' % (dst, len(out), tracks, min(xs), max(xs), min(zs), max(zs)))


if __name__ == '__main__':
    main()
