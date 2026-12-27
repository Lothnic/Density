"""Fits a film to its maker's data sheet and writes <out>/<film>_data.cpp. Own numbers only: sheet, physics of the base, or a choice marked as such.
   python fit.py copper|xenon|argon|krypton [options as JSON, over those of <film>.json] [out folder]"""
import numpy as np, sys, json, os, importlib
from scipy.optimize import least_squares, nnls
from scipy.special import j0
np.set_printoptions(linewidth=190, suppress=True, precision=4)
opt = dict(halo=1.0, inter=.12, gamma=2.2, slope=2.7, spread=.25, speed=.35, clr=.005, cream=0., shade=0., gold=1., bal=1., grey=.18, most=14., cloud=.55, size=1., base=125., floor=0., bloom=0., wide=260., warm=0., rosy=.5, behind=0., split=[1., 1., 1.], lift=0., cast=0., shadow=2.5); name = sys.argv[1]; S = importlib.import_module('sheet_'+name); here = os.path.dirname(os.path.abspath(__file__))
if os.path.exists(f'{here}/{name}.json'): opt.update(json.load(open(f'{here}/{name}.json')))
opt.update(json.loads(sys.argv[2]) if len(sys.argv) > 2 else {}); out = sys.argv[3] if len(sys.argv) > 3 else f'{here}/../../engine/native'
ln10 = np.log(10)
# --- dye amounts from the sheet's Status M densities
status = np.zeros((31, 3))
for k, first, logs in ((2, 410, (2.103, 4.111, 4.632, 4.871, 5, 4.955, 4.743, 4.343, 3.743, 2.990, 1.852)), (1, 470, (1.152, 2.207, 3.156, 3.804, 4.272, 4.626, 4.872, 5, 4.995, 4.818, 4.458, 3.915, 3.172, 2.239, 1.070)), (0, 620, (2.109, 4.479, 5, 4.899, 4.578, 4.252, 3.875, 3.491, 3.099))):
    for i, v in enumerate(logs): status[(first-400)//10+i, k] = 10**(v-5)
status /= status.sum(0); reversal = getattr(S, 'reversal', False)
if reversal: status = S.status
dyes = np.stack([S.dyes[130], S.dyes[129], S.dyes[128]], 1); mask = S.dyes[132]
density = lambda a: -np.log10(10**-(mask+dyes@a)@status); clear = density(np.zeros(3))
slope = lambda a: np.stack([(density(a+e)-density(a))/1e-3 for e in np.eye(3)*1e-3], 1)
def amounts(net):
    a = np.array(net, float)
    for _ in range(30): a -= np.linalg.solve(slope(a), density(a)-clear-net)
    return a
if reversal:                                                      # a slide's dyes, made of what light leaves. Halved, to fit the tables
    stops = S.stops-opt['lift']; slide = np.minimum.accumulate(np.array([amounts(c-S.positive.min(0)) for c in S.positive]), 0); half = .55; dye = half*slide
    ga = np.linspace(0, 1, 40)[:, None]*dye[0]; gs = half*S.rms*np.sqrt(np.maximum(ga/half, .02))
else:
    stops = S.stops; dye = np.array([amounts(c-S.curve[0]) for c in S.curve]); dye = np.maximum.accumulate(dye, 0)
if not reversal: gnet = S.own-S.own[:3].mean(0); each = [(a := amounts(n), np.sqrt(np.maximum(np.linalg.solve(slope(a)**2, g**2), 0))) for n, g in zip(gnet, S.grain)]
if not reversal: ga, gs = np.array([e[0] for e in each]), np.array([e[1] for e in each])/1000
# --- crystals: three coatings a record, a crystal develops after four photons
bell = (np.arange(24)+.5)/24*5-2.5; bw = np.exp(-.5*bell**2); bw /= bw.sum(); s, v = opt['spread'], opt['speed']
size = np.exp(2*(s*bell-.5*s*s))                                   # radius^2 over the middle one
def chances(lam):                                                # lam: photons of the middle crystal. -> E[p r^2], E[p r^4]
    x = lam[..., None, None]*size[:, None]*np.exp(v*bell)[None]; p = 1-np.exp(-x)*(1+x*(1+x*(.5+x/6))); p = (p*bw).sum(-1); p = 1-p if reversal else p
    return (p*size*bw).sum(-1), (p*size**2*bw).sum(-1)
area = np.pi*24**2; E = .09*2.**stops
layers = []; fogs = []
for k in range(3):
    top = dye[:, k].max()
    def parts(q):
        g = np.exp(q[:3]); D = np.exp(q[3:6]); m = np.exp(q[6:9]); return g, D, m
    def resid(q):
        g, D, m = parts(q); one = [chances(E*x) for x in g]; d = sum(D[j]*one[j][0] for j in range(3)); var = sum(D[j]*m[j]*one[j][1] for j in range(3))/area
        want = np.interp(d, ga[:, k], gs[:, k]); ok = (stops > -5) & (d < ga[-1, k]) & (d > .01*reversal)
        return np.r_[(d-dye[:, k])*60, ok*np.log(np.sqrt(var+1e-9)/want)*(2*10**(-d/half/opt["shadow"]) if reversal else 2), np.maximum(0, (D/m).sum()-3*opt['most'] if reversal else D/m-opt['most'])*40, np.maximum(0, .008-m)*300]
    best = None
    for start in ((5.5, 3.5, 1.5), (5, 2.5, .5), (6, 4, 2)):
        r = least_squares(resid, np.r_[np.array(start)*np.log(2)*1.2, np.log([top/4, top/3, top/2.5]), np.log([.15, .08, .05])])
        if best is None or r.cost < best.cost: best = r
    g, D, m = parts(best.x); o = np.argsort(-g); g, D, m = g[o], D[o], m[o]
    one = [chances(E*x) for x in g]; d = sum(D[j]*one[j][0] for j in range(3)); sg = np.sqrt(sum(D[j]*m[j]*one[j][1] for j in range(3))/area)
    print('record', k, 'rms curve', np.sqrt(((d-dye[:, k])**2).mean()).round(4), 'crystals/um2', (D/m).round(2), 'dye each', m, 'Dmax', D); print('   grain sheet', (np.interp(d, ga[:, k], gs[:, k])*1000)[8::4].round(1), 'fit', (sg*1000)[8::4].round(1))
    layers.append((g, D, m))
radii = np.array([[.62, .42, .30], [.60, .42, .30], [.72, .50, .36]]); radii = radii*opt['size']; cloud = opt['cloud']          # um: a choice, the sheet doesn't say
stain = np.array([[.84, .015, .002], [.08, .98, .04], [.025, .17, .92]])                 # the engine's, positive.cpp
def seen(k, j, c):                                               # what channel c sees of a cloud, per dye: small dense clouds cover less than their dye would, spread out
    r = radii[k][j]; a = ln10*stain[c, k]*layers[k][2][j]/(2*np.pi*(1.21*r*r+cloud**2)); t, s_ = 1., 0.
    for i in range(1, 24): t *= a/i*(1 if i == 1 else -1); s_ += t/i
    return s_/a*stain[c, k]
def seendye(k, x): g, D, m = layers[k]; q = [D[j]*chances(np.atleast_1d(x)*g[j])[0] for j in range(3)]; return np.stack([sum(seen(k, j, c)*q[j] for j in range(3)) for c in range(3)], 1)      # one record alone, all channels
# --- softness: the sheet's MTF, less what clouds take, as thin rings
f = S.cycles/1000; rr = np.array([2, 3.5, 5.5, 8, 11.5, 16, 22, 30.]); soft = []
for k in range(3):
    var = 1.21*np.mean(radii[k]**2)+cloud**2; clouds = np.exp(-2*np.pi**2*var*f**2); A = np.c_[np.ones(len(f)), j0(2*np.pi*f[:, None]*rr)]*clouds[:, None]
    w, _ = nnls(np.r_[A, 30*np.ones((1, len(rr)+1))], np.r_[np.minimum(S.mtf[:, k], 1), 30]); w /= w.sum(); soft.append(w); print('mtf', k, 'sheet', S.mtf[[3, 5, 7, 8, 10], k], 'fit', (A@w)[[3, 5, 7, 8, 10]], 'direct', w[0].round(3))
# --- colour: the sheet's sensitivity under 5500 K, with a spectrum for each of the picture's colours
wave = S.wave; bs = np.exp(-.5*((wave[:, None]-[634, 543, 446])/[32, 28, 30])**2); bs /= bs.sum(1, keepdims=True)
ill = 1/((wave*1e-9)**5*np.expm1(.01438776877/(wave*1e-9*5500))); sees = np.where(np.isnan(S.sens), 0, 10**np.nan_to_num(S.sens))
passes = 1-.4*sees/sees.max(0); under = 10**-np.maximum(0, mask-mask[-1]); red = passes[:, 0]*np.where(wave >= 500, under, 1); green = passes[:, 1]*np.where(wave >= 500, 1, under); yellow = 10**-np.maximum(0, dyes[:, 2])
first = .6*np.stack([red, green*red**2, passes[:, 2]*yellow**2*green**2*red**2], 1)        # what gets out below, and through the layers again
direct = (sees*ill[:, None]).T@bs; back = (sees*first*ill[:, None]).T@bs                   # rows: record, columns: r g b
# the base, without a black backing
n, t, absorb, plate, narrow = 1.48, opt['base'], .03, .05, .2
def reflect(c):
    s2 = (1-c*c)*n*n; out = np.sqrt(np.maximum(1-s2, 0)); a = (n*c-out)/(n*c+out); p = (c-n*out)/(c+n*out); fr = (a*a+p*p)/2; return np.where(s2 >= 1, 1, fr+(1-fr)**2*plate/(1-plate*fr))
enter = lambda c: (1-narrow)*c/np.pi+narrow*21/(2*np.pi)*c**20
hr = np.geomspace(24, 1500, 110); edge = np.sqrt(hr[1:]*hr[:-1]); lo, hi = np.r_[0, edge], np.r_[edge, 1650]; share = np.zeros(len(hr))
for i in range(len(hr)):
    r = np.linspace(lo[i], hi[i], 60); path = np.hypot(2*t, r); c = 2*t/path; share[i] = np.trapezoid(enter(c)*reflect(c)*c/path**2*10**(-absorb*path/t)*2*np.pi*r, r)
once = share.sum(); print('returned share of light', once.round(3))
rounds = np.array([.35, .35, 0]); back *= (1+once*rounds*(1+once*rounds))[:, None]*opt['halo']; back[1] *= opt['gold']     # gold: more of it in the green record, a choice
white = direct.sum(1)+opt['bal']*once*back.sum(1); direct /= white[:, None]; back /= white[:, None]; print('direct\n', direct, '\nhalo\n', back*once)
# neighbouring layers hold each other back (couplers): one number for all, a choice; greys stay as they are
K = (1+3*opt['inter'])*np.eye(3)-opt['inter']; direct2 = K@direct
# loaded back to front: light meets the red record first, without the yellow filter that keeps blue light from it; blue comes last, behind it all
if opt['behind']:
    veiled = np.where(wave < 500, 10**1.3, 1.); each_ = .30                # the filter's density and what a record lets through: choices
    turned = np.stack([sees[:, 0]*veiled, sees[:, 1]*each_, sees[:, 2]*each_**2/veiled], 1); back = back*0
    direct2 = opt['behind']*((turned*ill[:, None]).T@bs)/white[:, None]; print('from behind\n', direct2)
rings = [(0., np.stack([soft[k][0]*direct2[k] for k in range(3)]))]
rings += [(rr[i], np.stack([soft[k][i+1]*direct2[k] for k in range(3)])) for i in range(len(rr))]
rings += [(hr[i], share[i]*(K@back)) for i in range(len(hr))]
# light the lens and the emulsion scatter wide, the same for every colour: a choice, 0 for none
if opt['bloom']:
    veil = np.exp(-hr/opt['wide'])*hr*(hi-lo); veil /= veil.sum(); rings = [(r, m*(1-opt['bloom'])) for r, m in rings]
    rings = rings[:1+len(rr)]+[(r, m+opt['bloom']*veil[i]*direct2) for i, (r, m) in enumerate(rings[1+len(rr):])]
rings.sort(key=lambda r: r[0]); total = sum(r[1] for r in rings); print('white lands as', total.sum(1), '\nall\n', total)
# --- response and print
ex = 2.**(-20+40*np.arange(256)/255); resp = np.stack([seendye(k, ex)@np.linalg.inv(stain).T for k in range(3)], 0)     # record, step, dye: stained() gives what is seen
fine = .09*2.**np.linspace(-14, 12, 4000); fa = sum(seendye(k, fine) for k in range(3))
want = np.stack([np.interp(np.log2(fine/.09), np.r_[-14, stops, 12], np.r_[dye[0, k]*reversal, dye[:, k], dye[-1, k]*1.004]) for k in range(3)], 1)      # the sheet's own curve
g18 = np.array([np.interp(0, stops, dye[:, k]) for k in range(3)]); gam = np.array([(np.interp(2, stops, dye[:, k])-np.interp(-2, stops, dye[:, k]))/(4*np.log10(2)) for k in range(3)]); print('contrast of the negative', gam)
light = .18*(10**((want-g18)/gam))**np.array(opt['split'])*2.**(opt['warm']*np.array([opt['rosy'], 0., -1.]))                                 # what the paper gets, .18 for grey
sp = lambda x: np.log1p(np.exp(np.minimum(x, 60)))
def paper(L, sl=opt['slope'], middle=None, rng=2.43, sh=.85, clr=opt['clr']):
    L = L*L/(L+clr)+1e-7; toe = sp(middle-sl*np.log10(L/.18)); return sh*(sp(rng/sh)-sp((rng-toe)/sh))
from scipy.optimize import brentq
mid = brentq(lambda m: 10**-paper(np.array([.18]), middle=m)[0]-opt['grey'], -3, 3); bl = 10**-paper(np.array([0.]), middle=mid)[0]
tone = lambda L: np.clip((10**-paper(L, middle=mid)-bl)/(1-bl), 0, 1)
# clear film prints as the darkest there is, the same in every colour; 0 leaves it as the paper makes it
dark = tone(.18*10**(-g18/gam)); blacks = lambda T: T if not opt['floor'] else (T-dark)/(1-dark)*(1-opt['floor'])+opt['floor']
# the print's own tint, a choice: cream in the light, a little warmth left out of the dark
tinted = lambda T: T*(1+opt['cream']*T**1.5*np.array([.0, -.25, -1.]))+opt['shade']*T*(1-T)**8*np.array([.0, .15, .5])
def seenslide(at):                                               # looked at against the light; 'lift' puts a grey card that many stops higher on the sheet's curve
    d = np.stack([np.interp(at, stops, S.positive[:, k]-S.positive[:, k].min()) for k in range(3)], 1); m = d.mean(1, keepdims=True); return 10**-(m+opt['cast']*(d-m))
if reversal: low = seenslide(np.array([-14.])); light = None; print('grey card', seenslide(np.array([0.])).round(3))
norm = 1-np.exp(-.7*3.4); gm = opt['gamma']; T = np.minimum(tinted((seenslide(np.log2(fine/.09))-low)/(1-low)*(1-opt['floor'])+opt['floor'] if reversal else blacks(tone(light))), .9995); y = -np.log(1-norm*T**(1/gm))/.7
eng = np.array([[.89480007, -.01346, -.0013600001], [-.0726, .77274996, -.033439998], [-.010900001, -.142425, .82199997]])/.75052124     # the engine's, positive.cpp
y = y@np.linalg.inv(eng).T                                       # so that a grey is one after the engine has parted the dyes
c = fa; grid = np.arange(256)*.01; corr = np.zeros((256, 3))
for k in range(3):
    u, i = np.unique(c[:, k].round(7), return_index=True); yy = np.interp(grid, u, y[i, k]); far = grid > u[-1]; yy[far] = y[i[-1] if reversal else -1, k]; corr[:, k] = yy-grid
print('print of greys -5..+5 stops\n', np.stack([np.interp(np.arange(-5, 6), np.log2(fine/.09), T[:, k]) for k in range(3)], 1).T.round(3))
base = dict(base=[0, 0, 0])
F = lambda x: f'{x:.7g}'+('' if ('.' in f'{x:.7g}' or 'e' in f'{x:.7g}') else '.')+'f'
salts = [15485863, 32452867, 49979687, 67867967, 86028121, 104395301, 122949823, 141650939, 160481183]
with open(f'{out}/{name}_data.cpp', 'w') as o:
    o.write(S.about+'\n#include "film.h"\nnamespace film {\nnamespace {\n')
    o.write(f'const Ring rings[{len(rings)}] = {{\n'+''.join('    {'+F(r)+', {'+', '.join('{'+', '.join(F(q) for q in row)+'}' for row in m)+'}},\n' for r, m in rings)+'};\n')
    o.write('const Layer layers[9] = {\n')
    for k in range(3):
        g, D, m = layers[k]
        for j in range(3):
            r = radii[k][j]; n_ = D[j]/m[j]; o.write('    {'+', '.join(F(q) for q in (r, 4., s, n_, g[j]/r**2, m[j]/(4.*r*r), .0, cloud))+f', {k}, {salts[3*k+j]}, {F(v)}}},\n')
    o.write('};\nconst float correction[256][3] = {\n'+''.join('    {'+', '.join(F(q) for q in r)+'},\n' for r in corr)+'};\n')
    o.write('const float dyes[3][256][3] = {\n'+''.join('{\n'+''.join('    {'+', '.join(F(q) for q in resp[k, i])+'},\n' for i in range(256))+'},\n' for k in range(3))+'};\n')
    o.write(f'const Profile film = {{rings, layers, {{0, 0, 0}}, {{{F(norm)}, {F(norm)}, {F(norm)}}}, {{{F(gm)}, {F(gm)}, {F(gm)}}}, 0, correction, nullptr, false{", true" if reversal else ""}}};\n}}\nconst Profile &{name}() {{ return film; }}\nconst float (*{name}Response(int record))[3] {{ return dyes[record]; }}\n}}\n')
# --- colours: a chart's patches through the average film
def through(rgb, ev=0):
    x = np.maximum(total@rgb, 1e-9)*.5*2**ev; c_ = sum(seendye(k, x[k])[0] for k in range(3)); y_ = np.array([c_[k]+np.interp(c_[k], grid, corr[:, k]) for k in range(3)]); v_ = eng@y_
    return (np.clip((1-np.exp(-.7*v_))/norm, 0, 1))**gm
hexes = 'dark skin 735244,light skin c29682,blue sky 627a9d,foliage 576c43,blue flower 8580b1,bluish green 67bdaa,orange d67e2c,purplish blue 505ba6,moderate red c15a63,purple 5e3c6c,yellow green 9dbc40,orange yellow e0a32e,blue 383d96,green 469449,red af363c,yellow e7c71f,magenta bb5695,cyan 0885a1,white f3f3f2,neutral8 c8c8c8,neutral65 a0a0a0,neutral5 7a7a79,neutral35 555555,black 343434'
enc = lambda L: np.where(L <= .0031308, 12.92*L, 1.055*np.maximum(L, 1e-9)**(1/2.4)-.055); dec = lambda e: np.where(e <= .04045, e/12.92, ((e+.055)/1.055)**2.4)
def lab(L):
    X = np.array([[.4124, .3576, .1805], [.2126, .7152, .0722], [.0193, .1192, .9505]])@L/np.array([.9505, 1, 1.089]); q = np.where(X > .008856, np.cbrt(X), 7.787*X+16/116); return np.array([116*q[1]-16, 500*(q[0]-q[1]), 200*(q[1]-q[2])])
print('patch: L C h of the scene -> print'); rows = []
for p in hexes.split(','):
    name, h = p.rsplit(' ', 1); L = dec(np.array([int(h[i:i+2], 16) for i in (0, 2, 4)])/255); a, b = lab(L), lab(through(L)); ch = lambda q: (q[0], np.hypot(q[1], q[2]), np.degrees(np.arctan2(q[2], q[1]))%360); A_, B_ = ch(a), ch(b); rows.append((A_, B_)); print(f'{name:15s} {A_[0]:5.0f}{A_[1]:5.0f}{A_[2]:5.0f} -> {B_[0]:5.0f}{B_[1]:5.0f}{B_[2]:5.0f}')
c_ = [(b[1]/a[1]) for a, b in rows[:18]]; print('colourfulness', np.mean(c_).round(3))
