"""Reads the numbers of Xenon off Kodak publication E-4000 (August 2018), a 100 daylight slide film. Vector paths, nothing traced by eye."""
import numpy as np, pymupdf, os
from sheet_argon import parts, axis, wave, cycles
_d = pymupdf.open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sheets/E-4000.pdf')); drawn = {n: _d[n].get_drawings() for n in (2, 3)}
def path(page, i): p = np.concatenate([q for q in parts(drawn[page][i]['items']) if len(q)]); return p[np.argsort(p[:, 0], kind='stable')]
def read(page, i, x, y, at, clip=False):
    p = path(page, i); px = x(p[:, 0]); v = np.interp(at, px, y(p[:, 1])); return np.where((at < px[0]-1) | (at > px[-1]+1), np.nan, v) if clip else v
reversal = True
# density over log exposure, Status A; a grey card gets .1 lux seconds at ISO 100
stops = np.arange(-6.5, 3.51, .25); X, Y = axis(368.6, -3, 553.6, 1), axis(542.9, 0, 358.6, 4)
positive = np.stack([read(2, k, X, Y, -1+stops*np.log10(2)) for k in (64, 65, 66)], 1)
W, S = axis(74.3, 250, 274.9, 750), axis(258.5, -2, 107., 2); sens = np.stack([read(3, k, W, S, wave, True) for k in (41, 39, 40)], 1)
nm, D = axis(71.2, 400, 271.7, 700), axis(501.1, 0, 349.2, 1.4); _c = sorted(([read(3, k, nm, D, wave), k] for k in (73, 76, 77)), key=lambda v: -wave[v[0].argmax()])
dyes = {130: _c[0][0], 129: _c[1][0], 128: _c[2][0], 132: np.full(len(wave), positive.min())}      # cyan, magenta, yellow, and the clear film
neutral = read(3, 78, nm, D, wave)
fx, fy = axis(357.1, 0, 560.2, np.log10(600)), axis(279.4, 0, 126.7, np.log10(200))
def mtfof(i): p = path(2, i); return 10**np.interp(np.log10(cycles), fx(p[:, 0]), fy(p[:, 1]))/100
mtf = np.stack([mtfof(k) for k in (49, 48, 47)], 1)
rms = .008                                                             # at a density of one
# Status A, the filters slides are measured with, as bells round their peaks
status = np.exp(-.5*((wave[:, None]-[618, 532, 442])/[13, 13, 16])**2); status /= status.sum(0)
about = "// Xenon, a daylight slide film. Density's own numbers, made by tools/films/fit.py from Kodak publication E-4000 (curves, sensitivity, dyes,\n// sharpness, grain at a density of one). Nothing here comes from another program."
if __name__ == '__main__':
    np.set_printoptions(linewidth=200, suppress=True, precision=3); print(np.c_[stops, positive][::4]); print(np.c_[wave, sens, neutral, *[dyes[k] for k in (130, 129, 128)]][::3]); print('dyes add up to the neutral', np.abs(dyes[130]+dyes[129]+dyes[128]-neutral).max()); print(np.c_[cycles, mtf])
