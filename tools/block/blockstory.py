# blockstory.py  <database folder> <locale stloc.en (unpacked)> <group> <out file>
# Writes The Block's on-court challenger roster for one court from the INSTALLED game database: playerchallenges.bin (the Homecourt
# Challenge: group = court stage, f2 = round, 3 opponents, challenge list), challenges.bin (title / description keys, reward), playerstats.bin (names),
# locale text (djb2 keys, upper case).  One line per crew:  round|kind|names|title|description|xp|player ids      kind: crew / recruit / boss
import struct, sys, re
db, locf, group, out = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
d = open(locf, 'rb').read(); L = 20; n = struct.unpack('<I', d[L+12:L+16])[0]; offs = struct.unpack('<%dI' % n, d[L+16:L+16+4*n])
T = d.find(b'LOCT'); H = {}
for i in range(n):
    h, ix = struct.unpack('<II', d[T+12+8*i:T+20+8*i]); H[h] = ix
def s(o):
    p = L + o; e = p
    while d[e:e+2] != b'\0\0': e += 2
    return d[p:e].decode('utf-16le', 'replace')
def loc(k):
    h = 5381
    for c in k.upper().encode(): h = (h * 33 + c) & 0xffffffff
    return s(offs[H[h]]) if h in H else None
ps = open(db + '/playerstats.bin', 'rb').read(); P = {}
for i in range(0, len(ps) - 287, 288):
    pid = struct.unpack('>I', ps[i:i+4])[0]
    P[pid] = (ps[i+40:i+72].split(b'\0')[0].decode('latin1') + ' ' + ps[i+8:i+40].split(b'\0')[0].decode('latin1')).strip()
ch = open(db + '/challenges.bin', 'rb').read()
def chal(c):
    if c < 0 or c >= len(ch) // 224: return None
    r = ch[c*224:(c+1)*224]; k = [r[4+32*j:36+32*j].split(b'\0')[0].decode() for j in range(2)]
    w = struct.unpack('>24I', r[128:224]); t, de = loc(k[0]), loc(k[1])
    if not t: return None
    return t, (de or t), w[10] if w[10] < 0x80000000 else 0
pc = open(db + '/playerchallenges.bin', 'rb').read(); rows = []
for i in range(0, len(pc), 64):
    w = struct.unpack('>16i', pc[i:i+64])
    if w[1] != group: continue
    ids = [x for x in w[3:6] if x >= 0 and P.get(x)]; names = [P[x] for x in ids]
    if w[6] == 1 and names: rows.append((w[2], 'recruit', names, '1 On 1', 'Beat %s one on one to recruit him to your crew.' % names[0], 400, ids)); continue
    cs = [c for c in w[8:16] if c > 0]
    special = [c for c in cs if c >= 1000]
    got = None
    for c in cs:
        got = chal(c)
        if got: break
    if special and not got:
        rows.append((w[2], 'boss', names, 'Boss Game', 'The crew that runs this round: %s. Beat them to move up.' % ', '.join(names), 2500, ids)); continue
    if got:
        t = got[0]; who = ', '.join(names[:-1]) + ' & ' + names[-1] if len(names) > 1 else (names[0] if names else 'them')
        if t.startswith('Lead By'): de = 'Pick up game against %s. First team to lead by %s wins.' % (who, t.split()[-1])
        elif t.startswith('Dunks Only'): de = 'Dunks only, to %s, against %s. Only finishes at the rim count.' % (t.split()[-1], who)
        elif t.startswith('Shots Only'): de = 'Shots only, to %s, against %s. Only jumpers count.' % (t.split()[-1], who)
        elif t.startswith('GB Battle'): de = 'Gamebreaker battle to %s against %s.' % (t.split()[-1], who)
        else: de = 'Pick up game to %s against %s.' % (t.split()[-1], who)
        rows.append((w[2], 'crew', names, t, de, max(150, min(2500, got[2] // 20)), ids))
with open(out, 'w', newline='\r\n') as f:
    f.write('# The Block on-court challengers, made by _tools\\block\\blockstory.py from the installed database (Homecourt Challenge group %d)\n' % group)
    for r in rows: f.write('%d|%s|%s|%s|%s|%d|%s\n' % (r[0], r[1], ', '.join(r[2]), r[3], r[4].replace('|', '/'), r[5], ','.join(str(x) for x in r[6])))
print(len(rows), 'challengers ->', out)
