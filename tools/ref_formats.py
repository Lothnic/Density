"""References for the formats lane from 1.0 formats.py, userstocks.py and recipes.py. Run from the repo root:
  .venv/bin/python tools/ref_formats.py
Writes tests/ref/formats/, read by tests/test_formats.cpp:
  checksums.json   formats.checksum of awkward content (floats, unicode, nesting)
  validate.json    formats.validate verdicts (error text or null) for mutated records
  meta.json        userstocks.meta verdicts and userstocks.digest of accepted metadata
  files/           records written by 1.0 formats.save and userstocks.export, the .cube they came from
  films/           the user profiles 1.0 userstocks.install wrote for them
  install.json     keys 1.0 install returned
  recipes.json     recipes.MODULES, recipes.missing/apply/capture results on built-in stocks"""
import base64
import json
import os
import shutil
os.environ.pop('LUMEN_PRIVATE_ASSETS', None)
import refcommon
OUT = refcommon.ROOT / 'tests/ref/formats'
shutil.rmtree(OUT, ignore_errors=True)
(OUT / 'files').mkdir(parents=True)
os.environ['LUMEN_PROFILE_DIR'] = str(OUT / 'films')
os.environ['LUMEN_RECIPE_DIR'] = str(OUT / 'no-recipes')
import formats
import lutio
import recipes
import stocks
import userstocks
from engine import defaults


def verdict(f):
    try:
        return {'ok': f()}
    except ValueError as e:
        return {'error': str(e)}


def checksums():
    contents = [{}, {'settings': {'Grain': 32, 'Size': 4.5}},
                {'b': [1, 2.0, -0.0, 0.1, 1e-07, 1e16, 1.5e300, 123456789.123, True, False, None], 'a': 'x'},
                {'name': 'Ünïcode 𝄞 "q" \\ \n\t\x7f\x01 ·', 'z': {'y': {'x': []}}, 'É': 1, 'e': 2},
                {'settings': {'k': -3, 'big': 9007199254740993, 'neg': -1e-05, 'third': 1 / 3}}]
    return [{'content': c, 'sha256': formats.checksum(c)} for c in contents]


def validation():
    good = formats.make('.lgrain', {'settings': {'Grain': 3}}, status='Calibrated', reference='measurement')
    stock = formats.make('.lstock', {'name': 'x', 'edge': 2, 'table': ''})
    cases = [(good, ''), (good, '.lgrain'), (good, '.lprint'), (stock, '.lstock'), ([], ''), ('x', ''),
             (dict(good, format='.lrecipe'), ''), (dict(good, format=None), ''),
             (dict(good, format_version=99), ''), (dict(good, format_version=0), ''),
             (dict(good, format_version=True), ''), (dict(good, format_version=1.0), ''),
             (dict(good, origin=''), ''), (dict(good, origin='  '), ''), (dict(good, origin='a' * 121), ''),
             (dict(good, origin='é' * 120), ''), (dict(good, origin='tab\there'), ''), (dict(good, version=3), ''),
             (dict(good, version='v' * 33), ''), (dict(good, status='Great'), ''), (dict(good, reference='x'), ''),
             (dict(good, reference='none'), ''), (dict(good, status='Experimental', reference='none'), ''),
             (dict(good, content=[]), ''), (dict(good, content={'settings': {'Grain': '3'}}), ''),
             (dict(good, content={'settings': {'Grain': True}}), ''), (dict(good, content={'settings': []}), ''),
             (dict(good, content={'other': 1}), ''), (dict(good, sha256='0' * 64), ''),
             (dict(good, content={'settings': {'Grain': 3.0}}), ''),
             (dict(stock, content={'name': 'y', 'edge': 2, 'table': ''}), ''), (dict(stock, content={}), '')]
    out = []
    for doc, kind in cases:
        v = verdict(lambda: formats.validate(doc, kind or None))
        out.append({'doc': doc, 'kind': kind, 'error': v.get('error')})
    return out


def metas():
    base = dict(name='Look', iso=400, kind='negative', grain=1.2, source='Test', edge=33)
    cases = [{}, dict(kind='slide'), dict(iso=5), dict(iso=6400), dict(iso=6401), dict(grain=0), dict(grain=2.5),
             dict(edge=1), dict(edge=65), dict(edge=66), dict(name='   '), dict(name='  Padded  '),
             dict(name='n' * 65), dict(name='Ünïcode 𝄞'), dict(name='tab\t'), dict(source='s' * 121),
             dict(source=''), dict(status='Calibrated', reference='measurement'),
             dict(status='Calibrated', reference='none'), dict(status='Experimental', reference='datasheet'),
             dict(status='Gone', reference='datasheet'), dict(grain=1), dict(grain=1e-05)]
    out = []
    raw = bytes(range(24))
    for c in cases:
        args = base | c
        v = verdict(lambda: userstocks.meta(**args))
        if 'ok' in v:
            v['digest'] = userstocks.digest(v['ok'], raw)
        out.append({'args': args} | v)
    return out


def files():
    f = OUT / 'files'
    for kind in formats.KINDS:
        c = {'name': 'x', 'edge': 2, 'table': ''} if kind == '.lstock' else {'settings': {'Grain': 32, 'Size': 4.5}}
        formats.save(f / ('t' + kind), c, origin='Test bench', version='2.1', status='Calibrated', reference='measurement')
    cube = f / 'look.cube'
    cube.write_text('LUT_3D_SIZE 2\n' + ''.join(f'{r*.9:.6f} {g*.8:.6f} {b:.6f}\n' for b in (0, 1) for g in (0, 1) for r in (0, 1)))
    key, _ = userstocks.install(cube, 'Look', 400, 'negative', 1.2, 'Test', {})
    userstocks.export(key, f / 'look.lstock', origin='Test bench')
    d = json.loads((f / 'look.lstock').read_text())
    formats.save(f / 'cal.lstock', d['content'], status='Calibrated', reference='measurement')
    cal, _ = userstocks.install(f / 'cal.lstock', 'Look cal', 400, 'negative', 1.2, 'Test', {})
    userstocks.export(cal, f / 'cal2.lstock')
    d['content']['iso'] = 800
    (f / 'bad.lstock').write_text(json.dumps(d))
    bad = json.loads((f / 'look.lstock').read_text())
    bad['content']['table'] = bad['content']['table'][:-4] + '!!!!'
    bad['sha256'] = formats.checksum(bad['content'])
    (f / 'badtable.lstock').write_text(json.dumps(bad))
    return {'look': key, 'cal': cal,
            'bad': verdict(lambda: userstocks.install(f / 'bad.lstock', 'Bad', 400, 'negative', 1, 'Test', {}))['error'],
            'badtable': verdict(lambda: userstocks.install(f / 'badtable.lstock', 'Bad', 400, 'negative', 1, 'Test', {}))['error'],
            # test_calibration: the Delta study cube as a mono profile (key only; the table is the repo's cube).
            'delta': userstocks.digest(userstocks.meta('Delta 100 study', 100, 'mono', .7, 'Published curve study', 33),
                                       lutio.load(refcommon.ROOT / 'Delta100_study.cube').astype('<f4').tobytes()),
            'table': base64.b64encode((OUT / 'films' / (key + '.rgb')).read_bytes()).decode()}


def sparse(p):
    return {k: v for k, v in p.items() if v != defaults[k]}


def recipe_cases():
    starters = {r['name']: r for r in recipes.available()}
    base = defaults | dict(Exposure=-7, Warmth=-15, Tint=9, Midtones=30, Years=12)
    gold = stocks.ids.index('GOLD_200')
    cases = [(defaults, starters['Golden Summer'], False), (base, starters['Golden Summer'], False),
             (base, starters['Golden Summer'], True), (defaults, starters['Tokyo After Midnight'], False),
             (defaults, starters['Himalayan Documentary'], False), (defaults, dict(name='x', modules={}), False),
             (defaults, dict(name='l', modules={'Light': {'Exposure': 3, 'Future knob': 1}}), False),
             (defaults, dict(name='g', modules={'Stock': {'Stock': 'USER_' + '0' * 64}}), False),
             (defaults, dict(name='b', modules={'Light': {'Exposure': 99}}), False),
             (defaults, dict(name='b', modules={'Light': {'Exposure': True}}), False),
             (defaults, dict(name='b', modules={'Light': {'Exposure': 2.0}}), False),
             (defaults | dict(Renderer=1, Stock=gold), dict(name='n', modules={'Stock': {'Stock': ''}}), False),
             (defaults | dict(Renderer=1, Stock=gold), dict(name='n', modules={'Stock': {'Stock': 'NIGHT_500T'}}), False),
             (defaults | dict(Renderer=1, Stock=gold), dict(name='n', modules={'Light': {'Exposure': 1}}), False),
             (defaults | dict(Stock=3, Mix=40, Grain=9), dict(name='s', modules={'Stock': {'Renderer': 2}}), True),
             (defaults | dict(Grain=9), dict(name='u', modules={'Mystery': {'Grain': 4, 'Size': 3}}), False)]
    out = []
    for p, r, preserve in cases:
        v = verdict(lambda: sparse(recipes.apply(p, r, preserve)))
        out.append({'base': sparse(p), 'modules': r['modules'], 'preserve': preserve, 'missing': recipes.missing(r)} | v)
    captures = []
    for p, mods in [(defaults | dict(Exposure=5, Grain=40, Years=3), ['Light', 'Texture']),
                    (defaults | dict(Stock=gold, Mix=80, Warmth=10, **{'Bypass Color': 1}), list(recipes.MODULES)),
                    (defaults | dict(Stock=2, Mix=80, Exposure=-3, Renderer=2), ['Stock', 'Light'])]:
        captures.append({'p': sparse(p), 'modules': mods, 'recipe': recipes.capture(p, 'Cap', mods)})
    return {'modules': recipes.MODULES, 'ids': stocks.ids, 'cases': out, 'captures': captures,
            'starters': {n: sorted(sparse(recipes.apply(defaults, r)).items()) for n, r in starters.items()}}


def main():
    (OUT / 'checksums.json').write_text(json.dumps(checksums(), indent=1) + '\n')
    (OUT / 'validate.json').write_text(json.dumps(validation(), indent=1) + '\n')
    (OUT / 'meta.json').write_text(json.dumps(metas(), indent=1) + '\n')
    (OUT / 'install.json').write_text(json.dumps(files(), indent=1) + '\n')
    (OUT / 'recipes.json').write_text(json.dumps(recipe_cases(), indent=1) + '\n')


if __name__ == '__main__':
    main()
