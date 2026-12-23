"""Extract RGB patch pairs from aligned, evenly spaced color charts."""
import argparse
import csv
from io import BytesIO
from pathlib import Path

import numpy as np
from PIL import Image, ImageOps

HEADER = ('split', 'input_r', 'input_g', 'input_b', 'target_r', 'target_g', 'target_b')


def _srgb(path):
    with Image.open(path) as original:
        if getattr(original, 'n_frames', 1) != 1:
            raise ValueError(f'{path} must be a single image')
        image = ImageOps.exif_transpose(original)
        profile = image.info.get('icc_profile')
        if image.mode in ('RGBA', 'LA', 'P', 'PA') or 'transparency' in image.info:
            if image.convert('RGBA').getchannel('A').getextrema()[0] != 255:
                raise ValueError(f'{path} contains transparency. Flatten the chart first.')
            image = image.convert('L' if image.mode == 'LA' else 'RGB')
        if profile:
            from PIL import ImageCms
            try:
                image = ImageCms.profileToProfile(
                    image, BytesIO(profile), ImageCms.createProfile('sRGB'), outputMode='RGB')
            except (ImageCms.PyCMSError, ValueError, OSError) as exc:
                raise ValueError(f'Cannot convert the ICC profile in {path} to sRGB') from exc
        elif image.mode not in ('RGB', 'L'):
            raise ValueError(f'{path} has unsupported mode {image.mode}. Export an sRGB chart first.')
        return np.array(image.convert('RGB'))


def _spans(length, count, inset):
    for i in range(count):
        start = (i * length) // count
        stop = ((i + 1) * length) // count
        trim = int((stop - start) * inset)
        yield slice(start + trim, stop - trim)


def swatches(path, rows=4, columns=6, inset=.25):
    """Return row-major channel medians, measured independently at native resolution."""
    if rows < 1 or columns < 1:
        raise ValueError('Rows and columns must be positive')
    if not 0 <= inset < .5:
        raise ValueError('Use 0 ≤ inset < 0.5 or 0 < center ≤ 1')
    rgb = _srgb(path)
    h, w = rgb.shape[:2]
    if w < columns or h < rows:
        raise ValueError(f'{path} is {w} × {h}, too small for a {columns} × {rows} grid')
    xs = list(_spans(w, columns, inset))
    return [np.median(rgb[y, x], axis=(0, 1)).tolist()
            for y in _spans(h, rows, inset) for x in xs]


def extract(output, train=(), test=(), rows=4, columns=6, inset=.25):
    output = Path(output)
    if output.exists() or output.is_symlink():
        raise FileExistsError(f'Choose a new filename. {output} already exists')
    if not train and not test:
        raise ValueError('Supply at least one --train or --test pair')
    records = []
    training_pairs = set()
    for split, pairs in [('train', train), ('test', test)]:
        for source, target in pairs:
            pair = (Path(source).resolve(), Path(target).resolve())
            if split == 'train':
                training_pairs.add(pair)
            elif pair in training_pairs:
                raise ValueError('The same chart pair appears in both train and test')
            a = swatches(source, rows, columns, inset)
            b = swatches(target, rows, columns, inset)
            for u, v in zip(a, b):
                records.append([split, *(f'{channel:g}' for channel in u + v)])
    # Validate every chart before creating the CSV. Exclusive mode also closes
    # the race between checking the output path and actually opening the file.
    with output.open('x', encoding='utf-8', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(HEADER)
        writer.writerows(records)
    return len(records)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description='Pair sRGB medians from already-cropped rectangular color charts for fit_profile.py.',
        epilog='Match the swatch order and orientation. Both images must contain the same evenly spaced '
               'grid, but resolutions may differ. Cells run left to right, then top to bottom. '
               'Embedded ICC profiles are converted to sRGB. Untagged RGB is assumed sRGB. '
               'Output values are on the 0–255 scale. Example: patches.py --train a.png a-scan.png '
               '--train b.png b-scan.png --test c.png c-scan.png -o samples.csv')
    for split in ('train', 'test'):
        parser.add_argument('--'+split, action='append', nargs=2, type=Path, default=[],
                            metavar=('INPUT', 'TARGET'), help=f'Add a {split} pair. Repeat for more charts.')
    parser.add_argument('--rows', type=int, default=4, help='Number of rows (default 4)')
    parser.add_argument('--columns', '--cols', type=int, default=6, help='Number of columns (default 6)')
    crop = parser.add_mutually_exclusive_group()
    crop.add_argument('--inset', type=float, default=.25,
                      help='Fraction removed per edge, rounded down to pixels (default 0.25)')
    crop.add_argument('--center', type=float, help='Fraction retained per axis (0–1, exclusive of 0)')
    parser.add_argument('-o', '--output', type=Path, required=True, help='New CSV file. Existing files are protected.')
    args = parser.parse_args(argv)
    inset = args.inset if args.center is None else (1 - args.center) / 2
    try:
        count = extract(args.output, args.train, args.test, args.rows, args.columns, inset)
    except (ValueError, OSError, Image.DecompressionBombError) as exc:
        parser.error(str(exc))
    print(f'Wrote {count} patches from {len(args.train)} training and {len(args.test)} test pairs to {args.output}')


if __name__ == '__main__':
    main()
