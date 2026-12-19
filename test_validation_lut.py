"""Identity and grid-point LUT checks: .cube parse, native CPU/Vulkan, Pillow and the full engine."""
from pathlib import Path
from tempfile import TemporaryDirectory
import numpy as np
from PIL import Image
import filmcore, lutio, stocks
from engine import defaults, render

rng = np.random.default_rng(5)
backends = ['cpu']
try:
    filmcore.device('vulkan'); backends.append('vulkan')
except RuntimeError as exc:
    print(f'SKIP Vulkan unavailable ({exc})')


def install(key, table, folder):
    path = Path(folder)/f'{key}.cube'
    lutio.save_cube(path, table)
    # Absolute cube path: stocks.table joins it onto root unchanged.
    stocks.profiles[key] = stocks.BUILTIN['GOLD_200'] | dict(cube=str(path))
    stocks.ids.append(key)
    np.testing.assert_allclose(stocks.table(key), table, atol=1e-7)
    return defaults | dict(Stock=stocks.ids.index(key), Camera=0, Mix=100)


def identity(n):
    g = np.linspace(0, 1, n, dtype=np.float32)
    b, gg, r = np.meshgrid(g, g, g, indexing='ij')  # [blue, green, red] layout, red fastest
    return np.stack([r, gg, b], -1)


def level_error(a, b):
    return np.abs(np.asarray(a, dtype=np.int16) - np.asarray(b, dtype=np.int16)).max()


codes = rng.integers(0, 256, (37, 41, 3), dtype=np.uint8)
codes[0, :8] = [[r*255, g*255, b*255] for r in (0, 1) for g in (0, 1) for b in (0, 1)]
photo = Image.fromarray(codes)
with TemporaryDirectory() as tmp:
    # Identity tables of several sizes reproduce every 8-bit code within one level on every path.
    for n in (2, 17, 33, 65):
        p = install(f'TEST_IDENTITY_{n}', identity(n), tmp)
        x = codes.astype(np.float32)/255
        for backend in backends:
            out = filmcore.process(x, p, backend=backend)
            assert np.abs(out - x).max()*255 <= 1, (n, backend)
        assert level_error(stocks.apply(photo, stocks.ids[p['Stock']], 0, 100), codes) <= 1, n
        assert level_error(render(photo, p), codes) <= 1, n
        filmcore.requested = 'python'
        try:
            assert level_error(render(photo, p), codes) <= 1, n
        finally:
            filmcore.requested = 'auto'
    # A random table: every grid node maps to its stored value, and channels stay in order.
    n = 9
    table = rng.random((n, n, n, 3), dtype=np.float32)
    p = install('TEST_RANDOM_GRID', table, tmp)
    idx = np.stack(np.meshgrid(*[np.arange(n)]*3, indexing='ij'), -1).reshape(-1, 3)  # (r, g, b)
    x = (idx/(n-1)).astype(np.float32).reshape(-1, 1, 3)
    want = table[idx[:, 2], idx[:, 1], idx[:, 0]].reshape(-1, 1, 3)
    for backend in backends:
        np.testing.assert_allclose(filmcore.process(x, p, backend=backend), want, atol=1/255, err_msg=backend)
    # 8-bit grid nodes exist where (n-1) divides 255: n=6 gives codes 0, 51, ... 255.
    n = 6
    table = rng.random((n, n, n, 3), dtype=np.float32)
    p = install('TEST_RANDOM_GRID8', table, tmp)
    idx = np.stack(np.meshgrid(*[np.arange(n)]*3, indexing='ij'), -1).reshape(-1, 1, 3)
    image = Image.fromarray((idx*51).astype(np.uint8))
    want = np.clip(table[idx[..., 2], idx[..., 1], idx[..., 0]]*255+.5, 0, 255).astype(np.uint8)
    assert level_error(render(image, p), want) <= 1
    assert level_error(stocks.apply(image, stocks.ids[p['Stock']], 0, 100), want) <= 1
    # Channel order: a red-to-blue rotation table sends pure red to pure blue.
    rot = identity(5)[..., [1, 2, 0]]
    p = install('TEST_ROTATE', rot, tmp)
    pure = Image.fromarray(np.array([[[255, 0, 0], [0, 255, 0], [0, 0, 255]]], dtype=np.uint8))
    expect = [[[0, 0, 255], [255, 0, 0], [0, 255, 0]]]
    assert level_error(render(pure, p), expect) == 0
    assert level_error(stocks.apply(pure, stocks.ids[p['Stock']], 0, 100), expect) == 0
    for backend in backends:
        out = filmcore.process(np.asarray(pure, dtype=np.float32)/255, p, backend=backend)
        assert level_error(np.round(out*255), expect) == 0, backend
print(f'PASS identity LUTs 2–65 within 1 level, grid nodes and channel order on {", ".join(backends)}, Pillow and engine')
