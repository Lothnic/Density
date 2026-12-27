"""Reads the numbers of Copper off Kodak publication E-7022 (June 2023), a 200 daylight film for everyone. Vector paths, nothing traced by eye."""
import numpy as np, pymupdf, os
import sheet_argon as D250                                              # what this sheet leaves out: the three dyes one by one, the grain, the sharpness
from sheet_argon import parts, axis, wave, cycles
drawn = pymupdf.open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sheets/E7022.pdf'))[3].get_drawings()
def read(which, x, y, at, clip=False):
    p = np.concatenate([q for i in which for q in parts(drawn[i]['items']) if len(q)]); p = p[np.argsort(p[:, 0], kind='stable')]; px = x(p[:, 0]); v = np.interp(at, px, y(p[:, 1]))
    return np.where((at < px[0]-1) | (at > px[-1]+1), np.nan, v) if clip else v
# density over log exposure; a grey card gets the sheet's "Log H Ref"
stops = np.arange(-6.5, 6.51, .5); X, Y = axis(81.7, -3, 266.2, 1), axis(256.4, 0, 71.9, 4)
curve = np.stack([read([k], X, Y, -1.14+stops*np.log10(2)) for k in (38, 37, 36)], 1)
W, S = axis(74.9, 250, 275.4, 750), axis(469.4, 0, 317.9, 4); sens = np.stack([read(range(a, b), W, S, wave, True) for a, b in ((104, 133), (82, 104), (68, 82))], 1)
nm, D = axis(357.1, 400, 541.4, 700), axis(239.7, 0, 55.4, 2.5); mid, least = read([138], nm, D, wave), read([139], nm, D, wave)
mtf = D250.mtf
# This sheet draws only a neutral, not its three dyes: they are the other film's, each moved along the spectrum until they add up to it
from scipy.optimize import least_squares
from scipy.interpolate import PchipInterpolator
_w = np.r_[300, 350, wave, 760, 800.]; _d = [PchipInterpolator(_w, np.r_[D250.dyes[k][0]*.6, D250.dyes[k][0]*.8, D250.dyes[k], D250.dyes[k][-1]*.5, D250.dyes[k][-1]*.3]) for k in (130, 129, 128)]
moved = lambda q: np.stack([_d[k](wave-q[k]) for k in range(3)], 1)
_fit = least_squares(lambda q: np.r_[moved(q)@q[3:]-(mid-least), q[:3]*.001], [0, 0, 0, .8, .7, .9]); shift = _fit.x[:3]; _m = np.maximum(moved(shift), 0)
dyes = {130: _m[:, 0], 129: _m[:, 1], 128: _m[:, 2], 132: least}
steps = D250.steps; own = D250.own; grain = D250.grain
about = "// Copper, a warm daylight colour negative. Density's own numbers, made by tools/films/fit.py from Kodak publication E-7022\n// (curves, sensitivity, the neutral of its dyes). The sheet has no single dyes, no sharpness and no grain in numbers: those follow Argon's.\n// Halo, grain and the print's warmth are choices, see tools/films. Nothing here comes from another program."
if __name__ == '__main__':
    np.set_printoptions(linewidth=200, suppress=True, precision=3); print('dyes moved by nm', shift, 'amounts', _fit.x[3:], 'worst', np.abs(_m@_fit.x[3:]-(mid-least)).max()); print(np.c_[stops, curve][::2]); print(np.c_[wave, sens][::2])
