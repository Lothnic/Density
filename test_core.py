"""Offline regression tests for the native film core. Use --require-vulkan in GPU CI."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from itertools import product
import numpy as np
import filmcore
import stocks
from engine import defaults, looks

GOLD = defaults | looks['Kodak Gold 200'] | dict(Physical=1, Seed=123, Chroma=40)
# Test-only profiles for monochrome and reversal behaviour. Mix=0 keeps their tables unused.
for _key, _extra in [('TEST_MONO', dict(is_bw=True)), ('TEST_SLIDE', dict(category='Positive'))]:
    stocks.profiles[_key] = stocks.BUILTIN['GOLD_200'] | _extra
    stocks.ids.append(_key)


def frame(backend, x, p, index=0, tile=512):
    result = filmcore.process(x, p, frame=index, backend=backend, tile=tile)
    assert result.dtype == np.float32 and result.shape == x.shape
    assert np.isfinite(result).all() and result.min() >= 0 and result.max() <= 1
    return result


def check_luts(backend):
    x = np.random.default_rng(9).random((19, 37, 3), dtype=np.float32)
    x[0, :8] = list(product((0, 1), repeat=3))
    assert stocks.builtin_keys[0] == 'GOLD_200' or stocks.private
    peak = 0.
    for index, key in enumerate(stocks.builtin_keys, 1):
        p = defaults | dict(Stock=index, Camera=0)
        reference = stocks.sample(stocks.table(key), x)
        result = frame(backend, x, p)
        peak = max(peak, np.abs(result - reference).max())
        np.testing.assert_allclose(result, reference, rtol=0, atol=2e-6, err_msg=key)
    for mode in [1, 2]:
        p = defaults | dict(Stock=GOLD['Stock'], Camera=mode, Mix=37)
        target = stocks.sample(stocks.camera('GOLD_200', mode), x)
        np.testing.assert_allclose(frame(backend, x, p), x*.63 + target*.37, atol=2e-6)
    np.testing.assert_array_equal(frame(backend, x, p | dict(Mix=0)), x)
    print(f'  {len(stocks.builtin_keys)} direct tables, camera and editor mix, bypass. Peak table error {peak:.3g}')


def check_spread(backend):
    # White impulses must produce warm, bounded halos in all four directions.
    x = np.zeros((41, 43, 3), dtype=np.float32)
    x[20, 21] = 1
    p = GOLD | dict(Halation=60, Grain=0, Mix=0)
    glow = frame(backend, x, p, tile=16)
    r, g, b = glow[20, 22]
    assert r > g > b > 0 and glow[20, 23, 0] < r
    np.testing.assert_allclose(glow, glow[::-1], atol=2e-6)
    np.testing.assert_allclose(glow, glow[:, ::-1], atol=2e-6)
    np.testing.assert_array_equal(glow[0], 0)
    # The halation source rises steeply with exposure, so a half-level impulse barely spreads.
    assert frame(backend, x*.5, p)[20, 22, 0] < .1 * r
    np.testing.assert_array_equal(frame(backend, x, p | dict(Halation=0)), x)
    for size in [(1, 1), (39, 1), (1, 31)]:
        tiny = np.full((*size, 3), .43, dtype=np.float32)
        np.testing.assert_array_equal(frame(backend, tiny, GOLD, tile=16), frame(backend, tiny, GOLD))
    print('  Halation warmth, symmetry, threshold and one-pixel edges')


def check_physics(backend):
    p = GOLD | dict(Halation=0, Mix=0, Chroma=100)
    grey = np.full((64, 811, 3), .46, dtype=np.float32)
    original = grey.copy()
    a = frame(backend, grey, p, 7)
    b = frame(backend, grey, p, 8)
    c = frame(backend, grey, p | dict(Seed=124), 7)
    np.testing.assert_array_equal(grey, original)
    np.testing.assert_array_equal(a, frame(backend, grey, p, 7))
    assert abs(a.mean() - .46) < .005 and a.std() > 1e-4
    for other in (b, c):
        assert abs(np.corrcoef(a.ravel(), other.ravel())[0, 1]) < .05
    assert np.std(a[..., 0] - a[..., 1]) > 1e-4
    for mono in [dict(Stock=stocks.ids.index('TEST_MONO')), dict(Chroma=0)]:
        out = frame(backend, grey, p | mono)
        assert out.std() > 1e-4 and np.ptp(out, axis=2).max() < 2e-6
    # Positive emulsions and negative stock respond oppositely to the same draws.
    slide = frame(backend, grey, p | dict(Stock=stocks.ids.index('TEST_SLIDE')), 7)
    assert np.corrcoef(a.ravel(), slide.ravel())[0, 1] < -.05
    # Resolved dye clouds produce stronger spatial correlation.
    def adjacent(size):
        out = frame(backend, grey, p | dict(Size=size))[:, :, 0]
        return np.corrcoef(out[:, 1:].ravel(), out[:, :-1].ravel())[0, 1]
    small, large = adjacent(1), adjacent(10)
    assert large > small + .1, (small, large)
    patches = np.repeat(np.array([0., .10, .46, .78], dtype='f'), 64)
    chart = np.broadcast_to(patches[None, :, None], (96, 256, 3)).copy()
    residual = frame(backend, chart, p) - chart
    sigma = [part.std() for part in np.split(residual, 4, axis=1)]
    assert sigma[0] == 0 and 0 < sigma[1] < sigma[2]
    assert sigma[3] > 0 and abs(sigma[3] / sigma[2] - 1) > .05
    print(f'  Seed, seek, chroma, monochrome, reversal. Adjacent correlation {small:.3f} → {large:.3f}')
    print('  Grain SD by input level 0, 0.10, 0.46, 0.78:', *[f'{s:.5f}' for s in sigma])


def check_tiles(backend):
    # Use uneven two-axis tile boundaries and put highlights across the junction.
    x = np.random.default_rng(11).random((141, 813, 3), dtype=np.float32)
    x[125:132, 122:134] = 1
    p = GOLD | dict(Size=10, Halation=45)
    full = frame(backend, x, p, 42, 1024)
    tiled = frame(backend, x, p, 42, 127)
    np.testing.assert_array_equal(full, tiled)
    print('  Exact tiled repeat with grain, halation and stock')
    return full


def check_concurrent(backend):
    # Reuse the device across two differently sized jobs, as preview and export do.
    x = np.random.default_rng(31).random((63, 231, 3), dtype=np.float32)
    jobs = [(x, GOLD, 101, 64),
            (x[::2, ::-1], GOLD | dict(Stock=stocks.ids.index('TEST_MONO')), 105, 48)]
    expected = [frame(backend, *job) for job in jobs]
    with ThreadPoolExecutor(2) as pool:
        futures = [pool.submit(frame, backend, *job) for job in jobs * 2]
        for future, target in zip(futures, expected * 2):
            np.testing.assert_array_equal(future.result(), target)
    print('  Concurrent jobs match serial output')


def suite(backend):
    print(filmcore.device(backend))
    check_luts(backend)
    check_spread(backend)
    check_physics(backend)
    check_concurrent(backend)
    return check_tiles(backend)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--require-vulkan', action='store_true')
    args = parser.parse_args()
    cpu = suite('cpu')
    try:
        filmcore.device('vulkan')
    except RuntimeError as exc:
        if args.require_vulkan:
            raise
        print(f'SKIP Vulkan unavailable ({exc})')
    else:
        vk = suite('vulkan')
        # Transcendental rounding can move rare samples into adjacent response bins.
        delta = np.abs(vk - cpu) * 255.
        print(f'  CPU vs Vulkan, 8-bit levels. Mean {delta.mean():.6f}, '
              f'p99.9 {np.percentile(delta, 99.9):.6f}, max {delta.max():.6f}')
        assert delta.mean() < .01 and np.percentile(delta, 99.9) < .15 and delta.max() < 4
    print('PASS native film core')


if __name__ == '__main__':
    main()
