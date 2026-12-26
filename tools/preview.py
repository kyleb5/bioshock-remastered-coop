"""Draws what tools/preview.cpp wrote: preview.py joints.txt out.png name name ... (side view on top, front below)"""
import sys, math
from PIL import Image, ImageDraw
L = open(sys.argv[1]).read().split('\n'); h = list(map(int, L[0].split())); n = h[0]; par = h[1:]
want = sys.argv[3:]; rows = {}
for l in L[1:]:
    w = l.split()
    if not w or (want and w[0] not in want): continue
    v = list(map(float, w[3:])); rows.setdefault(w[0], []).append((float(w[1]), int(w[2]), [v[3*i:3*i+3] for i in range(n)], v[3*n:3*n+6]))
if not want: want = list(rows)
S = 1.05; W = 190; H = 200
cols = max(len(rows[w]) for w in want)
im = Image.new('RGB', (W * cols, 2 * H * len(want)), (24, 26, 30)); d = ImageDraw.Draw(im)
def thick(i):
    if i <= 1: return 12
    if i in (2, 3, 4): return 17
    if i == 5: return 9
    if i in (62, 66): return 11
    if i in (63, 67): return 9
    if i in (64, 68): return 8
    if i in (11, 34): return 9
    if i in (12, 35): return 8
    if i in (13, 36): return 6
    return 2
skip = set([0, 7, 8, 9, 29, 30, 31, 32, 53, 54, 55, 56, 57, 58, 59, 60, 69, 70, 71, 72, 52])
for r, w in enumerate(want):
    for c, (t, prop, J, hand) in enumerate(rows[w]):
        for view in (0, 1):
            ox = c * W + W // 2 + (-15 if view == 0 and J[6][2] < 60 else 0); oy = (2 * r + view + 1) * H - 14
            pr = (lambda p: (ox + p[0] * S, oy - p[2] * S, p[1])) if view == 0 else (lambda p: (ox + p[1] * S, oy - p[2] * S, p[0]))
            d.line([(c * W, oy), (c * W + W, oy)], fill=(70, 74, 80))
            seg = []
            for i in range(n):
                if i in skip or par[i] < 0: continue
                a, b = pr(J[par[i]]), pr(J[i]); seg.append(((a[2] + b[2]) / 2, a, b, i))
            hd = J[6]; seg.append((pr(hd)[2] + 3, pr(hd), pr([hd[k] + (hd[k] - J[5][k]) * 1.6 + (5 if k == 0 and abs(hd[2]-J[5][2])>3 else 0) for k in range(3)]), 100))
            g = J[36]; 
            if prop == 0: seg.append((pr(g)[2] + 1, pr([g[k] + hand[k] * 9 for k in range(3)]), pr([g[k] + hand[k] * 30 for k in range(3)]), 101)); seg.append((pr(g)[2], pr(g), pr([g[k] + hand[3+k] * 9 for k in range(3)]), 102))
            for z, a, b, i in sorted(seg, key=lambda s: s[0]):
                k = max(0.45, min(1.15, 0.8 + z / 110)); base = (225, 190, 160) if i in range(13, 29) or i in range(36, 52) or i in (5, 100) else (90, 130, 190) if 10 <= i <= 12 else (200, 100, 80) if 33 <= i <= 35 else (100, 170, 120) if 61 <= i <= 64 else (190, 170, 90) if 65 <= i <= 68 else (170, 170, 180)
                t_ = 19 if i == 100 else 5 if i == 101 else 3 if i == 102 else thick(i)
                if i == 101: base = (255, 255, 255)
                if i == 102: base = (255, 60, 255)
                col = tuple(int(min(255, x * k)) for x in base); wd = max(1, int(t_ * S))
                d.line([a[:2], b[:2]], fill=col, width=wd)
                for q in (a, b): d.ellipse([q[0] - wd / 2, q[1] - wd / 2, q[0] + wd / 2, q[1] + wd / 2], fill=col)
            d.text((c * W + 4, oy - H + 18), '%s %.2f %s' % (w, t, ['', 'none', 'hypo', 'kit'][prop]), fill=(230, 230, 230))
im.save(sys.argv[2]); print(im.size)
