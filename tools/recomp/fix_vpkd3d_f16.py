# 6 Dec 2026: XenonRecomp's float16_4 vpkd3d128 (vpkd3d128 vD,vS,5,2,2) packs IN PLACE when vD == vS: writing the halves into
# vD.u16[4..7] overwrites vS.u32[2..3] before they are read, and the sign of lane 3 is read back AFTER its own half was written -
# so every packed value lost its sign (the crowd's instance positions: a seat at z -17 was drawn at z +17, on the main court).
# This rewrites each such block in the generated ppc_recomp.*.cpp to read from a copy of the source register.
#   python3 fix_vpkd3d_f16.py <ppc dir>
import re, sys, glob
n = 0
for f in sorted(glob.glob(sys.argv[1] + '/ppc_recomp.*.cpp')):
    lines = open(f).read().split('\n'); out = []; i = 0; changed = False
    while i < len(lines):
        m = re.match(r'\s*// vpkd3d128 (v\d+),(v\d+),5,2,2\s*$', lines[i])
        if m and i + 1 < len(lines) and 'vpk_src' not in lines[i + 1]:
            src = m.group(2); out.append(lines[i]); i += 1
            # the block: the flush-mode line plus 4 lanes x 5 lines
            blk = []
            while i < len(lines) and len(blk) < 21 and not lines[i].lstrip().startswith('//'):
                blk.append(lines[i]); i += 1
            if len(blk) == 21 and 'fpscr' in blk[0] and sum(('ctx.' + src + '.u32[') in b for b in blk) == 16:
                out.append('\t{ auto vpk_src = ctx.%s;' % src)
                out += [b.replace('ctx.%s.u32[' % src, 'vpk_src.u32[') for b in blk]
                out.append('\t}'); n += 1; changed = True
            else:
                out += blk
            continue
        out.append(lines[i]); i += 1
    if changed: open(f, 'w').write('\n'.join(out))
print(n, 'float16_4 packs fixed')
