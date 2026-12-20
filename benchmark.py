"""Measure the native Gold 200 stage including host transfers and tiling.
Example on a GPU machine: python3 benchmark.py --require-gpu --width 1920 --height 1080
"""
import argparse
from time import perf_counter

import numpy as np
import filmcore
from engine import defaults, looks


def positive(text):
    value = int(text)
    if value < 1:
        raise argparse.ArgumentTypeError('must be positive')
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--width', type=positive, default=640)
    parser.add_argument('--height', type=positive, default=360)
    parser.add_argument('--runs', type=positive, default=3, help='measured frames per backend')
    parser.add_argument('--tile', type=positive, default=512)
    parser.add_argument('--backend', choices=['auto', 'both', 'cpu', 'vulkan'], default='both')
    parser.add_argument('--require-gpu', action='store_true',
                        help='fail unless Vulkan selects a hardware GPU on this machine')
    args = parser.parse_args()
    if not 16 <= args.tile <= 1024:
        parser.error('--tile must be between 16 and 1024')
    if args.require_gpu and args.backend == 'cpu':
        parser.error('--require-gpu requires a Vulkan run')
    backends = ['cpu', 'vulkan'] if args.backend == 'both' else [args.backend]
    if backends == ['auto']:
        # Pin the selected backend so a dispatch failure cannot silently change the timing.
        backends = ['vulkan' if filmcore.device('auto').startswith('Vulkan') else 'cpu']
    devices = {b: filmcore.device(b) for b in backends}
    if args.require_gpu:
        vk = devices.get('vulkan', '')
        if not vk.startswith('Vulkan') or 'software' in vk:
            raise RuntimeError(f'No hardware Vulkan GPU selected. Detected {vk}')
    p = defaults | looks['Kodak Gold 200'] | dict(Physical=1, Seed=123, Chroma=40)
    print(f'Gold 200 / physical grain, halation and editor LUT / {args.width} × {args.height}')
    print(f'Tile {args.tile} / {args.runs} timed frames / excludes startup, UI, codecs and other filters')
    x = np.random.default_rng(12).random((args.height, args.width, 3), dtype=np.float32)
    results = {}
    for backend, name in devices.items():
        print(name, flush=True)

        def run(index):
            return filmcore.process(x, p, frame=index, backend=backend, tile=args.tile)

        warm = run(0)
        if not np.isfinite(warm).all() or warm.min() < 0 or warm.max() > 1:
            raise RuntimeError('Invalid pixel values')
        times = []
        for i in range(1, args.runs+1):
            start = perf_counter()
            out = run(i)
            times.append(perf_counter() - start)
            if not np.isfinite(out).all():
                raise RuntimeError('Nonfinite frame')
        if not np.array_equal(warm, run(0)):
            raise RuntimeError(f'{name} did not repeat the first frame exactly')
        results[backend] = warm
        median, p95 = np.percentile(times, [50, 95])
        fps = len(times) / sum(times)
        print(f'  Median {median*1000:.2f} ms / p95 {p95*1000:.2f} ms / '
              f'{fps:.2f} frames/s / {args.width * args.height * fps * 1e-6:.2f} MP/s')
        print('  Frame 0 repeated exactly')
    if len(results) == 2:
        diff = np.abs(results['vulkan'] - results['cpu']) * 255
        print('CPU vs Vulkan absolute error for frame 0 in 8-bit levels')
        print(f'  Mean {diff.mean():.6f} / p99.9 {np.percentile(diff, 99.9):.6f} / max {diff.max():.6f}')


if __name__ == '__main__':
    try:
        main()
    except RuntimeError as exc:
        raise SystemExit(str(exc))
