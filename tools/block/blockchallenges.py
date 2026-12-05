# blockchallenges.py <database folder> <locale stloc.en (unpacked)> <out file>
# Every Homecourt Challenge challenge from the INSTALLED game database, for The Block's story free roam: the game hands the hub a list
# of challenge ids (playerchallenges.bin word 8, the first challenges.bin rule; unique); the free roam looks each one up here to know who plays it, what it is called and what
# the rules are, exactly as the original story has it.  The output holds EA names and text: it stays LOCAL (game\mods\theblock).
# One line per challenge:  id (word 8; recruits, which have none: -word 0)|group|stage|kind|title|rules|player ids (lead first)      kind: crew / recruit / boss
import struct, sys
db, locf, out = sys.argv[1], sys.argv[2], sys.argv[3]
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
ch = open(db + '/challenges.bin', 'rb').read()
def chal(c):
    if c < 0 or c >= len(ch) // 224: return None
    r = ch[c*224:(c+1)*224]; k = [r[4+32*j:36+32*j].split(b'\0')[0].decode() for j in range(2)]
    t, de = loc(k[0]), loc(k[1])
    return (t, de or '') if t else None
pc = open(db + '/playerchallenges.bin', 'rb').read(); rows = []
for i in range(0, len(pc), 64):
    w = struct.unpack('>16i', pc[i:i+64])
    ids = [x for x in w[3:6] if x >= 0]
    cs = [c for c in w[8:16] if c > 0]
    got = None
    for c in cs:
        got = chal(c)
        if got: break
    if w[6] == 1: kind = 'recruit'
    elif any(c >= 1000 for c in cs) and not got: kind = 'boss'
    else: kind = 'crew'
    title, rules = got if got else ('1 On 1' if kind == 'recruit' else 'Boss Game' if kind == 'boss' else 'Pick Up Game', '')
    rows.append((w[8] if w[8] >= 0 else -w[0], w[1], w[2], kind, title, rules.replace('|', '/').replace('\n', ' '), ids))
with open(out, 'w', newline='\r\n') as f:
    f.write('# Homecourt Challenge challenges, made by _tools\\block\\blockchallenges.py from the installed database (LOCAL ONLY)\n')
    for r in rows: f.write('%d|%d|%d|%s|%s|%s|%s\n' % (r[0], r[1], r[2], r[3], r[4], r[5], ','.join(str(x) for x in r[6])))
print(len(rows), 'challenges ->', out)
