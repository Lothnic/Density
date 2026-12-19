"""Halation threshold, clip boost, broad halo and backing on native and Python paths; Gold push/pull."""
import numpy as np
from PIL import Image
import engine, filmcore, gold_physics, halation, stocks
from engine import defaults

NEW = [k for k, _, _ in halation.controls + halation.develop]
assert all(defaults[k] == 0 for k in NEW) and halation.options(defaults) == (0, 0, 1, 0)
# Older projects omit the new keys and load with defaults.
assert set(defaults | {'Halation': 40}) == set(defaults)
y = np.linspace(0, 1, 257, dtype=np.float32)
np.testing.assert_array_equal(halation.source_mask(y, defaults), np.clip((y-.64)/.36, 0, 1))

# Dark frame with a clipped patch, a bright but unclipped patch and empty space far away.
x = np.full((240, 360, 3), .05, dtype=np.float32)
x[40:70, 40:70] = 1
x[170:200, 40:70] = .86
P = defaults | dict(Stock=stocks.ids.index('GOLD_200'), Mix=0, Halation=80, Gauge=3)
near_clip, near_mid = (slice(30, 80), slice(70, 80)), (slice(160, 210), slice(70, 80))
far = (slice(30, 80), slice(95, 115))


def python_path(p):
    enabled, filmcore.enabled = filmcore.enabled, lambda: False
    try:
        return np.asarray(engine.render(engine.to_image(x), p), dtype='f')/255
    finally:
        filmcore.enabled = enabled


backends = [('python', python_path)]
if filmcore.library():
    backends.append(('cpu', lambda p: filmcore.process(x, p, backend='cpu')))
    try:
        filmcore._device('vulkan')
        backends.append(('vulkan', lambda p: filmcore.process(x, p, backend='vulkan')))
    except RuntimeError:
        pass

for name, run in backends:
    off = run(P | dict(Halation=0))
    base = run(P)
    glow = lambda out, region: float((out - off)[region].mean())
    assert glow(base, near_clip) > 1e-3 and glow(base, near_mid) > 1e-4, name
    t = run(P | {'Halation threshold': 85})
    assert glow(t, near_mid) < .5*glow(base, near_mid), name
    c = run(P | {'Clip boost': 100})
    assert glow(c, near_clip) > 1.3*glow(base, near_clip), name
    assert abs(glow(c, near_mid) - glow(base, near_mid)) < .2*glow(base, near_mid), name
    b = run(P | {'Broad halo': 100})
    assert glow(b, far) > 2*glow(base, far) + 1e-4, name
    np.testing.assert_allclose(run(P | {'AH backing': 100, 'Broad halo': 100}), off, atol=1/255+1e-5)
    half = run(P | {'AH backing': 50})
    assert .3 < glow(half, near_clip)/glow(base, near_clip) < .7, name
    print(f'  {name}: threshold, clip boost, broad halo and backing')

if len(backends) == 3:
    q = P | {'Halation threshold': 30, 'Clip boost': 60, 'Broad halo': 70, 'AH backing': 20}
    np.testing.assert_allclose(backends[1][1](q), backends[2][1](q), atol=2e-5)

# Push/pull in the physical Gold model.
g = np.random.default_rng(3).random((48, 64, 3)).astype('f')
ref = gold_physics.render(g, grain=0)
np.testing.assert_array_equal(gold_physics.render(g, grain=0, push=0), ref)
spread = lambda s: float(np.std(gold_physics.render(g, grain=0, push=s)))
assert spread(-2) < spread(0) < spread(2), 'push raises contrast'
assert gold_physics.render(g, grain=0, push=2).mean() > ref.mean() > gold_physics.render(g, grain=0, push=-2).mean()
noise = lambda s: float(np.std(gold_physics.render(g, grain=.5, seed=4, push=s) - gold_physics.render(g, grain=0, push=s)))
assert noise(-2) < noise(0) < noise(3), 'push coarsens grain'
for bad in (-3, 4):
    try:
        gold_physics.push_pull(bad)
        raise AssertionError('range')
    except ValueError:
        pass
sim = defaults | dict(Stock=stocks.ids.index('GOLD_200'), Renderer=1)
im = engine.to_image(g)
assert engine.render(im, sim | {'Push pull': 1}) != engine.render(im, sim)
print('PASS halation controls on', ', '.join(n for n, _ in backends), 'and Gold push/pull')
