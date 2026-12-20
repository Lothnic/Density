"""Apply one saved grade or stock recipe to local media, without a GUI."""
import argparse
import json
import math
import os
from pathlib import Path
import sys

import filmcore,stocks,keyframes
import recipes
from engine import defaults, limits, looks
from media import Media
import stills
import vcodec


def arguments():
    parser = argparse.ArgumentParser(
        description="Render photos and videos into a folder. Existing outputs are never replaced.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""Examples
  python3 batch.py --list-presets
  python3 batch.py -o renders --preset "Kodak Gold 200" --physical --seed 42 photo.jpg video.mp4
  python3 batch.py -o prints --project grade.lumen --format jpg *.png

Output names use <stem>_lumen.<format>, .mp4 or .mov. Each input starts with the
same seed. LUMEN_BACKEND selects the renderer. LUMEN_ENCODER selects the
video encoder. Output paths go to stdout and progress goes to stderr.""")
    parser.add_argument('inputs', nargs='*', type=Path, metavar='FILE', help='one or more photos, camera RAW files (needs rawpy) or clips')
    parser.add_argument('-o', '--output', type=Path, metavar='DIR', help='destination folder, created if missing')
    parser.add_argument('--list-presets', action='store_true', help='list look and stock names, then exit')
    grade = parser.add_mutually_exclusive_group()
    grade.add_argument('--preset', '--look', metavar='NAME', help='named look or stock (default Clean)')
    grade.add_argument('--tube',action='store_true',help='simulate a colour tube camera with time-dependent target charge')
    grade.add_argument('--physical-gold',action='store_true',help='render the Gold 200 negative and scan simulation')
    grade.add_argument('--project', type=Path, metavar='FILE', help='read only the grade from a .lumen edit, ignoring its media and trim')
    parser.add_argument('--recipe', metavar='NAME|FILE', help='apply a recipe (.lrecipe file or recipe name) on top of the grade')
    parser.add_argument('--keep-exposure-wb', action='store_true', help='with --recipe, keep the grade exposure and white balance')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--physical', dest='physical', action='store_const', const=1, help='use physical grain')
    mode.add_argument('--classic', dest='physical', action='store_const', const=0, help='use classic grain')
    parser.add_argument('--grain', type=int, help='override grain amount (0–100)')
    parser.add_argument('--seed', type=int, help='override grain seed (0–9999)')
    parser.add_argument('--format', choices=[e[1:] for e in stills.PHOTO], default='png', help='photo output format (default png)')
    parser.add_argument('--sequence', choices=[e[1:] for e in stills.SEQUENCE], help='write clips as numbered frames in <stem>_lumen/')
    parser.add_argument('--start', type=float, default=0, help='start of each clip in seconds')
    parser.add_argument('--end', type=float, help='end of each clip in seconds (default full duration)')
    parser.add_argument('--codec', choices=list(vcodec.CODECS), help='video codec (default LUMEN_ENCODER, else x264); mov for ProRes and DNxHR')
    return parser


def grade_for(args):
    if args.tube:settings=dict(Renderer=2)
    elif args.physical_gold:
        settings=dict(Renderer=1,Stock=stocks.ids.index('GOLD_200'),Grain=32,Size=4,Halation=15)
    elif args.project:
        data = json.loads(args.project.read_text(encoding='utf-8'))
        if not isinstance(data, dict) or type(data.get('version')) != int or data['version'] not in (1,2,3,4,5):
            raise ValueError('Unsupported project version')
        settings = data.get('settings')
        if not isinstance(settings, dict):
            raise ValueError('Missing project settings')
        settings=stocks.resolve(data)
        args.keys=keyframes.clean(data.get('keyframes',{}))
    else:
        name = args.preset if args.preset is not None else 'Clean'
        if name not in looks:
            raise ValueError(f'Unknown preset {name!r}. Run --list-presets to see available names.')
        settings = looks[name]
    p = defaults | settings
    if args.recipe:p = recipes.apply(p, recipes.find(args.recipe), args.keep_exposure_wb)
    for key, value in p.items():
        if key not in defaults or type(value) != int or not limits[key][0] <= value <= limits[key][1]:
            raise ValueError(f'Invalid setting {key!r}')
    for key, value in [('Grain', args.grain), ('Seed', args.seed), ('Physical', args.physical)]:
        if value is not None:
            lo, hi = limits[key]
            if not lo <= value <= hi:
                raise ValueError(f'{key} must be between {lo} and {hi}')
            p[key] = value
    if p['Renderer']==1 and stocks.ids[p['Stock']]!='GOLD_200':raise ValueError('Physical mode requires Gold 200')
    return p


def export_one(src, args, grade, tag):
    if not src.is_file():
        raise ValueError('Input is missing or is not a regular file')
    media = Media(src)
    photo = media.photo is not None
    codec = args.codec or os.environ.get('LUMEN_ENCODER', 'x264').strip().lower()
    ext = args.format if photo else args.sequence or vcodec.CODECS.get(codec, ('', 'mp4'))[1]
    dest = args.output / f'{src.stem}_lumen.{ext}'
    if dest.exists() or dest.is_symlink():
        raise FileExistsError(f'Output already exists at {dest}')
    if not photo and (args.start >= media.duration or
                      (args.end is not None and args.end > media.duration + .001)):
        raise ValueError(f'Trim exceeds clip duration of {media.duration:.3f} seconds')

    last = 0
    def progress(pct):
        nonlocal last
        if pct >= last + 10 or pct == 100:
            print(f'{tag} {pct}%', file=sys.stderr, flush=True)
            last = pct

    media.export(dest, grade, start=0 if photo else args.start, end=None if photo else args.end,
                 progress=progress, encoder=args.codec, keys=getattr(args, 'keys', None))
    if media.last_encoder:
        print(f'{tag}  Encoder  {media.last_encoder}', file=sys.stderr)
    print(media.last_output, flush=True)


def main(argv=None):
    parser = arguments()
    args = parser.parse_args(argv)
    if args.list_presets:
        print(*looks, sep='\n')
        print(*(f"recipe: {r['name']}" for r in recipes.available()), sep='\n')
        return 0
    if not args.inputs or args.output is None:
        parser.error('Supply at least one input and an output folder with -o')
    if (not math.isfinite(args.start) or args.start < 0 or
            args.end is not None and (not math.isfinite(args.end) or args.end <= args.start)):
        parser.error('Trim times must be finite, with 0 <= start < end')
    try:
        grade = grade_for(args)
        device = filmcore.device()
        args.output.mkdir(parents=True, exist_ok=True)
    except (ValueError, OSError, RuntimeError) as exc:
        parser.error(str(exc))

    if grade['Renderer']:device='Tube CPU' if grade['Renderer']==2 else 'Physical CPU'
    print(f'Renderer  {device}', file=sys.stderr)
    if args.physical and not grade['Grain']:
        print('Grain is zero. Use --grain 32 to see the physical grain effect.', file=sys.stderr)
    total = len(args.inputs)
    failures = 0
    for index, src in enumerate(args.inputs, 1):
        tag = f'[{index}/{total}] {src}'
        print(tag, file=sys.stderr, flush=True)
        try:
            export_one(src, args, grade, tag)
        except KeyboardInterrupt:
            print('Stopped. Earlier completed files are preserved.', file=sys.stderr)
            return 130
        except Exception as exc:
            failures += 1
            print(f'{tag}  Failed  {exc or type(exc).__name__}', file=sys.stderr)
    print(f'{total - failures} rendered, {failures} failed', file=sys.stderr)
    return int(bool(failures))


if __name__ == '__main__':
    sys.exit(main())
