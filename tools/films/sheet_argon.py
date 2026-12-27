"""Reads the numbers of Argon off Kodak publication H-1-5207t (April 2009), VISION3 250D 5207/7207. Vector paths, nothing traced by eye."""
import numpy as np, pymupdf, os
d = pymupdf.open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sheets/H-1-5207t.pdf')); drawn = {n: d[n].get_drawings() for n in (2, 3)}
def parts(items):
    out = []; run = []
    for it in items:
        if it[0] == 'l': p = [(it[1].x, it[1].y), (it[2].x, it[2].y)]
        elif it[0] == 'c':
            q = np.array([(v.x, v.y) for v in it[1:5]]); p = [tuple((1-t)**3*q[0]+3*(1-t)**2*t*q[1]+3*(1-t)*t*t*q[2]+t**3*q[3]) for t in np.linspace(0, 1, 30)]
        else: continue
        if run and np.hypot(run[-1][0]-p[0][0], run[-1][1]-p[0][1]) > .02: out.append(run); run = []
        run += p
    out.append(run); return [np.array(r) for r in out]
def axis(a, va, b, vb): return lambda v: va+(np.asarray(v)-a)*(vb-va)/(b-a)
def read(page, i, x, y, at, clip=False):
    p = np.concatenate(parts(drawn[page][i]['items'])); p = p[np.argsort(p[:, 0], kind='stable')]; px = x(p[:, 0]); v = np.interp(at, px, y(p[:, 1]))
    return np.where((at < px[0]-1) | (at > px[-1]+1), np.nan, v) if clip else v
stops = np.arange(-8, 8.01, .5); X, Y = axis(369.1, -8, 553.6, 8), axis(274.7, 0, 90.2, 3)
curve = np.stack([read(2, k, X, Y, stops) for k in (32, 30, 31)], 1)
if __name__ == '__main__':
    print('curve ends', curve[[0, 8, 16, 24, 32]].round(3))
    for i in (108, 109, 110): print(i, 'sens', [round(v, 1) for v in drawn[3][i]['rect']], len(parts(drawn[3][i]['items'])))
    for i in (128, 129, 130, 131, 132): print(i, 'dye', len(parts(drawn[3][i]['items'])), [p[:, 0].min().round() for p in parts(drawn[3][i]['items'])][:8])
    for i in (46, 47, 48): p = np.concatenate(parts(drawn[3][i]['items'])); print(i, 'mtf', p[0], p[-1])
    for i in (51, 52, 53): p = np.concatenate(parts(drawn[3][i]['items'])); print(i, 'own', p[0], p[-1])
    r = parts(drawn[3][54]['items']); print(len(r)); print([(p[0].round(1).tolist(), p[-1].round(1).tolist()) for p in r])
wave = np.arange(400, 701, 10.); W, S = axis(352.7, 250, 553.2, 750), axis(208.7, 0, 57.0, 4)
sens = np.stack([read(3, k, W, S, wave, True) for k in (110, 109, 108)], 1)
nm, D = axis(354.3, 400, 538.7, 800), axis(526.6, -.2, 342.3, 1.8)
dyes = {i: read(3, i, nm, D, wave) for i in (128, 129, 130, 131, 132)}
gx, sig = axis(67.2, 0, 251.8, 5), axis(554.5, -3, 438.8, -1); steps = np.arange(0, 5.01, .1)
own = np.stack([read(3, k, gx, axis(554.5, 0, 370.1, 3), steps) for k in (53, 52, 51)], 1)
runs = parts(drawn[3][54]['items'])
grain = 1000*10**np.stack([np.interp(steps, gx(p[:, 0]), sig(p[:, 1])) for p in (runs[2], runs[1], runs[0])], 1)
fx, fy = axis(72.7, 0, 218.5, 2), axis(142.9, 1, 76.4, 2); cycles = np.array([3, 5, 7, 10, 14, 20, 28, 40, 50, 60, 75.])
def mtfof(i): p = np.concatenate(parts(drawn[3][i]['items'])); return 10**np.interp(np.log10(cycles), fx(p[:, 0]), fy(p[:, 1]))/100
mtf = np.stack([mtfof(k) for k in (48, 47, 46)], 1)
if __name__ == '__main__':
    np.set_printoptions(linewidth=200, suppress=True, precision=3)
    print('sens', np.nanmax(sens, 0), wave[np.nanargmax(sens, 0)])
    for i, v in dyes.items(): print('dye', i, wave[v.argmax()], v.max().round(3), v[[0, 10, 20, 30]].round(2))
    print('grain', np.c_[steps, own, grain][::5]); print('mtf', np.c_[cycles, mtf])
about = "// Argon, a daylight colour negative. Density's own numbers, made by tools/films/fit.py from Kodak publication H-1-5207t (curves, sensitivity, dyes,\n// grain, sharpness); the halo is worked out for a 125 um base without its black backing. Nothing here comes from another program."
