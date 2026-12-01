"""Rasterize tests/rayman.obj (+ tests/atlas.rgba) into a PNG from 3 views: python tools/objview.py out.png"""
import sys, numpy as np
from PIL import Image
W = 1024
atlas = np.frombuffer(open('tests/atlas.rgba', 'rb').read(), np.uint8).reshape(W, W, 4)
V, C, T, F = [], [], [], []
for l in open(sys.argv[2] if len(sys.argv) > 2 else 'tests/rayman.obj'):
    p = l.split()
    if not p: continue
    if p[0] == 'v': V.append([float(x) for x in p[1:4]]); C.append([float(x) for x in p[4:7]])
    elif p[0] == 'vt': T.append([float(p[1]), 1 - float(p[2])])
    elif p[0] == 'f': F.append([int(q.split('/')[0]) - 1 for q in p[1:4]])
V, C, T = np.array(V), np.array(C), np.array(T)
# NEAR: keep only triangles near Rayman (drops far-off extras such as a flying fist)
med = np.median(V, 0); F = [f for f in F if np.abs(V[f] - med).max() < 3.0]
# Emulate the RDP sampler: texel s/t per corner + per-texture wrap (0 wrap, 1 mirror, 2 clamp), like a host would.
import os
ST, TI, TEX = None, None, {}
if os.path.exists('tests/rayman_st.txt'):
    rows = []; ti = []
    for l in open('tests/rayman_st.txt'):
        p = l.split()
        if p[0] == 'tex': TEX[int(p[1])] = [int(x) for x in p[2:8]]
        else: ti.append(int(p[0])); rows.append([float(x) for x in p[1:7]])
    if len(ti) == len(F): ST = np.array(rows).reshape(-1, 3, 2); TI = ti
def wrapc(x, n, m):
    if m & 2: return min(max(x, 0), n - 1)
    if m & 1:
        k = int(np.floor(x / n)); x = x - k * n
        return (n - 1 - x) if k & 1 else x
    return x % n
S = 400
def render(axes, flip):
    img = np.full((S, S, 3), 60, np.uint8); zb = np.full((S, S), -1e9)
    P = V[:, axes].copy(); depth = V[:, 3 - sum(axes)] * flip
    c = (P.max(0) + P.min(0)) / 2; sc = S * 0.9 / max(P.max(0) - P.min(0))
    P = (P - c) * sc + S / 2
    for fi, f in enumerate(F):
        a, b, cc = P[f]
        mn = np.floor(np.minimum(np.minimum(a, b), cc)).astype(int); mx = np.ceil(np.maximum(np.maximum(a, b), cc)).astype(int)
        mn = np.clip(mn, 0, S - 1); mx = np.clip(mx, 0, S - 1)
        den = (b[0] - a[0]) * (cc[1] - a[1]) - (cc[0] - a[0]) * (b[1] - a[1])
        if abs(den) < 1e-9: continue
        for y in range(mn[1], mx[1] + 1):
            for x in range(mn[0], mx[0] + 1):
                w1 = ((x - a[0]) * (cc[1] - a[1]) - (cc[0] - a[0]) * (y - a[1])) / den
                w2 = ((b[0] - a[0]) * (y - a[1]) - (x - a[0]) * (b[1] - a[1])) / den
                w0 = 1 - w1 - w2
                if w0 < 0 or w1 < 0 or w2 < 0: continue
                z = w0 * depth[f[0]] + w1 * depth[f[1]] + w2 * depth[f[2]]
                if z < zb[S - 1 - y, x]: continue
                uv = w0 * T[f[0]] + w1 * T[f[1]] + w2 * T[f[2]]
                if ST is not None and TI[fi] >= 0 and TI[fi] in TEX:
                    ax, ay, tw, th, ws, wt = TEX[TI[fi]]
                    s_ = w0 * ST[fi][0][0] + w1 * ST[fi][1][0] + w2 * ST[fi][2][0]
                    t_ = w0 * ST[fi][0][1] + w1 * ST[fi][1][1] + w2 * ST[fi][2][1]
                    tx = atlas[ay + int(wrapc(np.floor(t_), th, wt)), ax + int(wrapc(np.floor(s_), tw, ws))]
                elif ST is not None and TI[fi] < 0: tx = np.array([255, 255, 255, 255])
                else: tx = atlas[int(np.clip(uv[1] * W, 0, W - 1)), int(np.clip(uv[0] * W, 0, W - 1))]
                col = w0 * C[f[0]] + w1 * C[f[1]] + w2 * C[f[2]]
                zb[S - 1 - y, x] = z; img[S - 1 - y, x] = np.clip(tx[:3] * col, 0, 255)
    return img
import os
if os.environ.get('HEAD'):  # only the head: triangles above 1.3 units
    F = [f for f in F if V[f][:, 1].min() > 1.3]
views = [render([0, 1], 1), render([0, 1], -1), render([2, 1], 1)]
Image.fromarray(np.concatenate(views, 1)).save(sys.argv[1])
