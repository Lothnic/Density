"""Reads Silver's numbers off the maker's data sheet and prints the tables of core/film/silver.cpp.

    python tools/silver_sheet.py H-1-5219t.pdf          (needs pymupdf, numpy, scipy)

The sheet is Kodak publication H-1-5219t, July 2015, VISION3 500T 5219/7219:
https://www.kodak.com/content/products-brochures/Film/VISION3-500T-Color-Negative-Film-7219-TECHNICAL-DATA.pdf
Its graphs are drawn as vectors: each curve is read from its own path, scaled by the frame of its graph (checked
against the tick marks: density and wavelength to 0.001 and 0.2 nm). Nothing is traced by eye. See docs/silver.md.
"""
import sys
import numpy as np
import pymupdf
from scipy.optimize import nnls

pages = pymupdf.open(sys.argv[1])
drawn = {n: pages[n].get_drawings() for n in (3, 4)}


def points(items):
    out = []
    for it in items:
        if it[0] == 'l':
            out += [(it[1].x, it[1].y), (it[2].x, it[2].y)]
        elif it[0] == 'c':
            p = np.array([(q.x, q.y) for q in it[1:5]])
            for t in np.linspace(0, 1, 40):
                out.append((1 - t)**3 * p[0] + 3 * (1 - t)**2 * t * p[1] + 3 * (1 - t) * t * t * p[2] + t**3 * p[3])
    a = np.array(out)
    return a[np.argsort(a[:, 0], kind='stable')]


def axis(a, va, b, vb):
    return lambda v: va + (np.asarray(v) - a) * (vb - va) / (b - a)


def read(page, index, x, y, at, part=None):
    items = drawn[page][index]['items']
    if part is not None:  # two curves in one path
        cut = next(i for i in range(1, len(items)) if items[i][1] != items[i - 1][2])
        items = items[cut:] if part else items[:cut]
    p = points(items)
    px = x(p[:, 0])
    v = np.interp(at, px, y(p[:, 1]))
    return np.where((at < px[0] - .5) | (at > px[-1] + .5), np.nan, v) if page == 3 and index >= 110 else v


stops = np.arange(-8, 8.01, .5)
curve = np.stack([read(3, k, axis(353.63, -8, 538.15, 8), axis(306.79, 0, 122.30, 3), stops) for k in (95, 93, 94)], 1)
steps = np.arange(0, 5.01, .1)  # log relative exposure of the granularity graph
gx, sigma = axis(66.8, 0, 250.89, 5), axis(345.015, -3, 229.34, -1)
own = np.stack([read(3, k, gx, axis(345.05, 0, 161.2, 3), steps) for k in (47, 46, 45)], 1)
grain = 1000 * 10**np.stack([read(3, 49, gx, sigma, steps, 1), read(3, 49, gx, sigma, steps, 0), read(3, 48, gx, sigma, steps)], 1)
wave = np.arange(400, 701, 10.)
sens = np.stack([read(3, k, axis(352.7, 250, 553.1, 750), axis(669.8, 0, 518.3, 4), wave) for k in (112, 111, 110)], 1)
nm, d = axis(81.57, 400, 265.89, 800), axis(339.93, -.2, 155.45, 1.8)
dyes = np.stack([read(4, k, nm, d, wave) for k in (30, 29, 28)], 1)
neutral, mask = read(4, 31, nm, d, wave), read(4, 32, nm, d, wave)

# Status M, ANSI/NAPM IT2.18-1996 (ISO 5-3:1995) table 4: log10 spectral products from 410, 470 and 620 nm.
status = np.zeros((31, 3))
for k, first, logs in ((2, 410, (2.103, 4.111, 4.632, 4.871, 5, 4.955, 4.743, 4.343, 3.743, 2.990, 1.852)),
                       (1, 470, (1.152, 2.207, 3.156, 3.804, 4.272, 4.626, 4.872, 5, 4.995, 4.818, 4.458, 3.915, 3.172, 2.239, 1.070)),
                       (0, 620, (2.109, 4.479, 5, 4.899, 4.578, 4.252, 3.875, 3.491, 3.099))):
    for i, v in enumerate(logs):
        status[(first - 400) // 10 + i, k] = 10**(v - 5)
status /= status.sum(0)
density = lambda a: -np.log10(10**-(mask + dyes @ a) @ status)
clear = density(np.zeros(3))
slope = lambda a: np.stack([(density(a + e) - density(a)) / 1e-3 for e in np.eye(3) * 1e-3], 1)


def amounts(net):  # dye that reads `net` above the mask: a densitometer sees a little of every dye in each colour
    a = np.array(net, float)
    for _ in range(30):
        a -= np.linalg.solve(slope(a), density(a) - clear - net)
    return a


def table(name, rows, form='%.3f'):
    print(f'// {name}')
    for r in rows:
        print('    {' + ', '.join('-9' if v != v else form % v for v in r) + '},')


table('stops from grey: Status M density red, green, blue', np.column_stack([stops, curve])[::2])
table('400..700 nm: log sensitivity red, green, blue; dye cyan, magenta, yellow; minimum density', np.column_stack([sens, dyes, mask]))
dye = np.array([amounts(c - curve[0]) for c in curve])
rate = 4 * 10**(3.6 - 4.8 * np.arange(16) / 15)
q = np.minimum(10**(-1.5 + stops * np.log10(2))[:, None] * rate, 32)
hit = 1 - np.exp(-q) * (1 + q * (1 + q * (.5 + q / 6)))
smooth = np.zeros((14, 16))
for i in range(14):
    smooth[i, i:i + 3] = .02, -.04, .02
mass = np.stack([nnls(np.vstack([hit, smooth]), np.r_[dye[:, k], np.zeros(14)])[0] for k in range(3)], 1)
table('dye density per sensitivity class', mass, '%.6ff')
print('// rms misfit', np.sqrt(((hit @ mass - dye)**2).mean(0)).round(4), 'sum', mass.sum(0).round(4))
# Noise of each dye alone: the three layers' grains are independent, so their variances add in each colour read.
net = own - own[:4].mean(0)
each = [(a, np.sqrt(np.maximum(np.linalg.solve(slope(a)**2, g**2), 0))) for a, g in ((amounts(n), g) for n, g in zip(net, grain))]
for k in range(3):
    a, s = np.array([e[0][k] for e in each]), np.array([e[1][k] for e in each])
    at = [v for v in (.06, .12, .2, .32, .48, .66, .85, 1.05, 1.3, 1.55, 1.8) if v < a.max()]
    print('// granularity of', ('cyan', 'magenta', 'yellow')[k], ', '.join('{%.2f, %.1f}' % (v, np.interp(v, a[8:], s[8:])) for v in at))
# The sheet against itself.
mix, off = nnls(dyes, neutral - mask)
print('// clear film reads', clear.round(3), 'and the curves begin at', curve[0].round(3))
print('// the neutral patch holds', mix.round(3), 'of the dyes, misfit', round(off / 31**.5, 4), '; the curves at grey', dye[16].round(3))
