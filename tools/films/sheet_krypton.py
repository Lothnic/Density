"""Reads the numbers of Krypton off Kodak publication E-4051 (January 2025), a 160 daylight film for portraits. Vector paths, nothing traced by eye."""
import numpy as np, pymupdf, os
import sheet_argon as D250                                              # what this sheet leaves out: the three dyes one by one, and the grain
from sheet_argon import parts, axis, wave, cycles
drawn = pymupdf.open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sheets/E-4051.pdf'))[3].get_drawings()
def read(i, x, y, at, clip=False):
    p = np.concatenate(parts(drawn[i]['items'])); p = p[np.argsort(p[:, 0], kind='stable')]; px = x(p[:, 0]); v = np.interp(at, px, y(p[:, 1]))
    return np.where((at < px[0]-1) | (at > px[-1]+1), np.nan, v) if clip else v
# density over log exposure; a grey card gets -1.051, the sheet's "Log H Ref" (14.2 lux seconds over the speed)
stops = np.arange(-6.5, 6.51, .5); X, Y = axis(81.4, -4, 266., 1), axis(286.6, 0, 102.1, 4)
curve = np.stack([read(k, X, Y, -1.051+stops*np.log10(2)) for k in (33, 32, 31)], 1)
W, S = axis(73.8, 250, 274.2, 750), axis(499.6, -1, 348., 3); sens = np.stack([read(k, W, S, wave, True) for k in (51, 50, 49)], 1)
nm, D = axis(355.1, 400, 539.5, 700), axis(285.5, 0, 101.2, 2.5); mid, least = read(65, nm, D, wave), read(66, nm, D, wave)
fx, fy = axis(349., 0, 551.3, np.log10(600)), axis(436.9, 1, 370.4, 2)
def mtfof(i): p = np.concatenate(parts(drawn[i]['items'])); return 10**np.interp(np.log10(cycles), fx(p[:, 0]), fy(p[:, 1]))/100
mtf = np.stack([mtfof(k) for k in (112, 111, 110)], 1)
# This sheet draws only a neutral, not its three dyes: they are the other film's, each moved along the spectrum until they add up to it
from scipy.optimize import least_squares
from scipy.interpolate import PchipInterpolator
_w = np.r_[300, 350, wave, 760, 800.]; _d = [PchipInterpolator(_w, np.r_[D250.dyes[k][0]*.6, D250.dyes[k][0]*.8, D250.dyes[k], D250.dyes[k][-1]*.5, D250.dyes[k][-1]*.3]) for k in (130, 129, 128)]
moved = lambda q: np.stack([_d[k](wave-q[k]) for k in range(3)], 1)
_fit = least_squares(lambda q: np.r_[moved(q)@q[3:]-(mid-least), q[:3]*.001], [0, 0, 0, .8, .7, .9]); shift = _fit.x[:3]; _m = np.maximum(moved(shift), 0)
dyes = {130: _m[:, 0], 129: _m[:, 1], 128: _m[:, 2], 132: least}
# Nor does it say how strong the grain is in numbers that can be used ("Print Grain Index"): a choice, the other film's by the root of the speeds
steps = D250.steps; own = D250.own; grain = D250.grain*np.sqrt(160/250)
about = "// Krypton, a daylight colour negative for people. Density's own numbers, made by tools/films/fit.py from Kodak publication E-4051 (curves,\n// sensitivity, sharpness, the neutral of its dyes). The sheet has no single dyes and no grain in numbers: those follow Argon's, see tools/films.\n// Nothing here comes from another program."
if __name__ == '__main__':
    np.set_printoptions(linewidth=200, suppress=True, precision=3); print('dyes moved by nm', shift, 'amounts', _fit.x[3:], 'worst', np.abs(_m@_fit.x[3:]-(mid-least)).max())
