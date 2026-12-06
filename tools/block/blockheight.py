#!/usr/bin/env python3
"""blockheight.py - ground height map for free roam (6 Dec 2026).

Input: capture/geo.txt written by the game with "dumpgeo <pixel shader hashes>" in nbash_rtest (see renderer_d3d11.cpp):
every triangle the venue drew in one frame, raw vertex positions plus each draw's world-view matrix.
Venue geometry is the group of draws sharing the most common world-view matrix (model = identity -> world coordinates).
Walkable = triangles facing up (|normal.y| > 0.7) between -1 and 2.6 m. They are rasterised at 0.1 m into the court frame
(world - (4.1, 20.1)) keeping the highest surface, and written as height_<court>.bin:
  "HMAP", x0 z0 cell (float32), nx nz (int32), nx*nz uint16 = height cm + 1 (0 = unknown).
usage: blockheight.py geo.txt out.bin [x0 x1 z0 z1]
"""
import sys, struct, collections
import numpy as np

def main():
    src, out = sys.argv[1], sys.argv[2]
    X0, X1, Z0, Z1 = map(float, sys.argv[3:7]) if len(sys.argv) > 6 else (-80.0, 80.0, -90.0, 50.0)
    S, OX, OZ = 0.1, 4.1, 20.1
    draws, cur = [], None
    for l in open(src):
        if l[0] == 'd':
            p = l.split(); cur = {'wv': tuple(round(float(x), 2) for x in p[8:24]), 't': []}; draws.append(cur)
        elif l[0] == 't' and cur is not None:
            cur['t'].append(list(map(float, l.split()[1:])))
    wv = collections.Counter(d['wv'] for d in draws if d['t'] and np.abs(np.array(d['t'])).max() > 1.0).most_common(1)[0][0]
    T = np.concatenate([np.array(d['t']) for d in draws if d['wv'] == wv and d['t']]).reshape(-1, 3, 3)
    n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0]); L = np.linalg.norm(n, axis=1); ok = L > 1e-6
    T, n = T[ok], n[ok] / L[ok, None]
    keep = (np.abs(n[:, 1]) > 0.7) & (T[:, :, 1].max(1) < 2.6) & (T[:, :, 1].min(1) > -1)
    W = T[keep].copy(); W[:, :, 0] -= OX; W[:, :, 2] -= OZ
    nx, nz = int((X1 - X0) / S), int((Z1 - Z0) / S)
    H = np.full((nz, nx), -1.0, np.float32)
    for t in W:
        xs, zs, ys = t[:, 0], t[:, 2], t[:, 1]
        if xs.max() < X0 or xs.min() > X1 or zs.max() < Z0 or zs.min() > Z1: continue
        i0 = max(0, int((xs.min() - X0) / S)); i1 = min(nx - 1, int((xs.max() - X0) / S) + 1)
        j0 = max(0, int((zs.min() - Z0) / S)); j1 = min(nz - 1, int((zs.max() - Z0) / S) + 1)
        gx, gz = np.meshgrid(X0 + (np.arange(i0, i1 + 1) + 0.5) * S, Z0 + (np.arange(j0, j1 + 1) + 0.5) * S)
        (x0, x1, x2), (z0, z1, z2) = xs, zs
        den = (z1 - z2) * (x0 - x2) + (x2 - x1) * (z0 - z2)
        if abs(den) < 1e-9: continue
        l0 = ((z1 - z2) * (gx - x2) + (x2 - x1) * (gz - z2)) / den; l1 = ((z2 - z0) * (gx - x2) + (x0 - x2) * (gz - z2)) / den; l2 = 1 - l0 - l1
        m = (l0 >= -1e-4) & (l1 >= -1e-4) & (l2 >= -1e-4)
        y = l0 * ys[0] + l1 * ys[1] + l2 * ys[2]
        sub = H[j0:j1 + 1, i0:i1 + 1]; sub[m] = np.maximum(sub[m], y[m])
    q = np.where(H < 0, 0, np.clip(np.round(H * 100) + 1, 1, 65000)).astype('<u2')
    with open(out, 'wb') as f:
        f.write(b'HMAP' + struct.pack('<fffii', X0, Z0, S, nx, nz)); f.write(q.tobytes())
    print('%d walkable triangles, %dx%d cells, %.0f%% known' % (len(W), nx, nz, 100 * (H >= 0).mean()))

if __name__ == '__main__':
    main()
