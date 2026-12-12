#!/usr/bin/env python3
"""ghostmatch.py <in.bin> <out.bin> [--stretch x|z middle scale] [--blend frames] [--min seconds]

Turns a raw background-game recording of a whole match (game\\mods\\theblock\\ghostgame.bin, written by the game while the file
nbash_ghostrec is present - GHS4: every player's skeleton per frame with his team, plus the ball) into the compact file the game
plays (GHS3):
  * each player's team is the one he was seen on most;
  * a player or the ball missing for a moment (the game skips players off screen) is filled in from the frames around the gap;
  * the match is cut into its clean stretches - three players a side and the ball in play (cut scenes, replays and the result
    screens drop out) - and the stretches are joined in match order. At each join the players walk over from where they were
    within --blend frames (default 30 = 1 s at 30 a second), and each team keeps its side: the three of a team are matched to the
    three of the stretch before by nearest place;
  * the end runs into the start the same way, so the game loops without a jump;
  * kept at 30 frames a second (the game blends between them), each bone register as 16 bits: turns x 32000, places x 500.
GHS3: "GHS3", fps, tracks, frames (u32 each), team per track (i8), then per frame: u16 mask, per track in the mask 212*4 int16,
u8 has-ball (+ 16 floats: the ball's matrix c4..c7).
"""
import struct, sys, math, itertools

R = 212 * 4
TURNS = (116 - 10)          # registers c10..c115 are bone turns, c116.. bone places
ROOT = (116 - 10) * 4


def load(path):
    d = open(path, 'rb').read()
    magic, = struct.unpack_from('<I', d, 0)
    assert magic in (0x32534847, 0x34534847), 'expects a GHS2 / GHS4 recording'
    team = magic == 0x34534847
    o = 4; frames = []
    while o + 4 <= len(d):
        n, = struct.unpack_from('<I', d, o); o += 4
        if n > 16: break
        tr = {}; tm = {}
        ok = True
        for _ in range(n):
            if o + 1 + (1 if team else 0) + R * 4 > len(d): ok = False; break
            t = d[o]; o += 1
            if team: tm[t] = struct.unpack_from('<b', d, o)[0]; o += 1
            tr[t] = list(struct.unpack_from('<%df' % R, d, o)); o += R * 4
        if not ok or o >= len(d): break
        hb = d[o]; o += 1; ball = None
        if hb:
            if o + 64 > len(d): break
            ball = list(struct.unpack_from('<16f', d, o)); o += 64
        frames.append((tr, tm, ball))
    return frames


def lerp_block(a, b, t):
    out = [0.0] * R
    for r in range(212):
        i = r * 4
        if r < TURNS:
            qa = a[i:i + 4]; qb = b[i:i + 4]
            if sum(x * y for x, y in zip(qa, qb)) < 0: qb = [-x for x in qb]
            q = [x + (y - x) * t for x, y in zip(qa, qb)]; l = math.sqrt(sum(x * x for x in q)) or 1.0
            out[i:i + 4] = [x / l for x in q]
        else:
            out[i:i + 4] = [x + (y - x) * t for x, y in zip(a[i:i + 4], b[i:i + 4])]
    return out


def lerp_list(a, b, t): return [x + (y - x) * t for x, y in zip(a, b)]


def main():
    args = sys.argv[1:]
    src, dst = args[0], args[1]
    blend = 30; minsec = 4.0; stretch = None
    i = 2
    while i < len(args):
        if args[i] == '--blend': blend = int(args[i + 1]); i += 2
        elif args[i] == '--min': minsec = float(args[i + 1]); i += 2
        elif args[i] == '--stretch': stretch = (args[i + 1], float(args[i + 2]), float(args[i + 3])); i += 4
        else: raise SystemExit('unknown option ' + args[i])
    raw = load(src)
    print('recording: %d frames (%.0f s at 60 a second)' % (len(raw), len(raw) / 60))
    # 1. teams
    votes = {}
    for tr, tm, _ in raw:
        for t, v in tm.items():
            if v >= 0: votes.setdefault(t, [0, 0])[v & 1] += 1
    team = {t: (0 if v[0] >= v[1] else 1) for t, v in votes.items()}
    # 2. fill short gaps (players and ball)
    ids = sorted({t for tr, _, _ in raw for t in tr})
    for t in ids:
        k = 0
        while k < len(raw):
            if t not in raw[k][0]:
                j = k
                while j < len(raw) and t not in raw[j][0]: j += 1
                if k > 0 and j < len(raw) and j - k <= 30 and t in raw[k - 1][0]:
                    a, b = raw[k - 1][0][t], raw[j][0][t]
                    for m in range(k, j): raw[m][0][t] = lerp_block(a, b, (m - k + 1) / (j - k + 1))
                k = j
            else: k += 1
    k = 0
    while k < len(raw):
        if raw[k][2] is None:
            j = k
            while j < len(raw) and raw[j][2] is None: j += 1
            if k > 0 and j < len(raw) and j - k <= 30:
                a, b = raw[k - 1][2], raw[j][2]
                for m in range(k, j): raw[m] = (raw[m][0], raw[m][1], lerp_list(a, b, (m - k + 1) / (j - k + 1)))
            k = j
        else: k += 1
    # 3. clean frames: three a side and the ball
    def side_ids(tr):
        a = [t for t in tr if team.get(t) == 0]; b = [t for t in tr if team.get(t) == 1]
        return (tuple(sorted(a)), tuple(sorted(b))) if len(a) == 3 and len(b) == 3 else None
    segs = []; cur = None
    for k, (tr, _, ball) in enumerate(raw):
        s = side_ids(tr) if ball is not None else None
        if s is not None and cur is not None and cur[2] == s: cur[1] = k
        else:
            if cur is not None: segs.append(cur)
            cur = [k, k, s] if s is not None else None
    if cur is not None: segs.append(cur)
    segs = [s for s in segs if (s[1] - s[0] + 1) >= minsec * 60]
    print('clean stretches: ' + ', '.join('%.1f-%.1f s' % (s[0] / 60, s[1] / 60) for s in segs))
    if not segs: raise SystemExit('nothing clean to play')
    # 4. join them, 30 a second, each team kept on its own three places
    out = []; prev = None
    for si, (a0, a1, (ta, tb)) in enumerate(segs):
        order = []
        for grp, base in ((ta, 0), (tb, 3)):
            if prev is None: order.extend(grp); continue
            best = None
            for perm in itertools.permutations(grp):
                dsum = sum(math.dist((raw[a0][0][p][ROOT], raw[a0][0][p][ROOT + 2]), (prev[base + n][ROOT], prev[base + n][ROOT + 2])) for n, p in enumerate(perm))
                if best is None or dsum < best[0]: best = (dsum, perm)
            order.extend(best[1])
        frames = [([raw[k][0][p] for p in order], raw[k][2]) for k in range(a0, a1 + 1, 2)]
        if prev is not None:      # walk over from where the last stretch ended
            n = min(blend, len(frames) // 3)
            for m in range(n):
                w = (m + 1) / (n + 1); w = w * w * (3 - 2 * w)
                frames[m] = ([lerp_block(prev[q], frames[m][0][q], w) for q in range(6)], lerp_list(prev_ball, frames[m][1], w))
        out.extend(frames); prev = frames[-1][0]; prev_ball = frames[-1][1]
    # 5. the end runs into the start
    n = min(blend, len(out) // 4)
    first = out[0]
    for m in range(n):
        w = (m + 1) / (n + 1); w = w * w * (3 - 2 * w); k = len(out) - n + m
        out[k] = ([lerp_block(out[k][0][q], first[0][q], w) for q in range(6)], lerp_list(out[k][1], first[1], w))
    # 6. stretch to the target court (each player moved as a whole)
    if stretch:
        ax, mid, sc = stretch; c = 0 if ax == 'x' else 2
        for blocks, ball in out:
            for b in blocks:
                rx, rz = b[ROOT], b[ROOT + 2]; r = rx if c == 0 else rz; dl = (r - mid) * (sc - 1)
                for reg in range(TURNS, 212):
                    i = reg * 4
                    if abs(b[i] - rx) < 2.5 and abs(b[i + 2] - rz) < 2.5: b[i + c] += dl
            ball[12 + c] += (ball[12 + c] - mid) * (sc - 1)
    # 7. write
    def q(b):
        v = []
        for i, x in enumerate(b):
            s = 32000.0 if (i // 4) < TURNS else 500.0
            v.append(max(-32767, min(32767, int(round(x * s)))))
        return v
    with open(dst, 'wb') as f:
        f.write(struct.pack('<IIII', 0x33534847, 30, 6, len(out)))
        f.write(struct.pack('<6b', 0, 0, 0, 1, 1, 1))
        for blocks, ball in out:
            f.write(struct.pack('<H', 0x3F))
            for b in blocks: f.write(struct.pack('<%dh' % R, *q(b)))
            f.write(struct.pack('<B', 1)); f.write(struct.pack('<16f', *ball))
    xs = [b[ROOT] for bl, _ in out for b in bl]; zs = [b[ROOT + 2] for bl, _ in out for b in bl]
    print('wrote %s: %d frames = %.0f s of play, 6 ballers (3 a side); players x %.1f..%.1f z %.1f..%.1f'
          % (dst, len(out), len(out) / 30, min(xs), max(xs), min(zs), max(zs)))


if __name__ == '__main__':
    main()
