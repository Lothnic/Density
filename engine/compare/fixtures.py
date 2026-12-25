"""Synthetic pictures for the renderer, the same bytes on every machine.

    python3 fixtures.py OUTDIR [NAME...]        write them all, or these; --list says what each is for

Only + - * / and sqrt are used on the way to a pixel (no pow, exp or log), and random.random(), whose sequence Python
keeps, so the files do not depend on a maths library. The renderer cuts a picture by film area: micrometres per pixel
("pitch") = min(36000 / long side, 24000 / short side), a tile is min(96, floor(384 / pitch)) pixels, and a strip costs
a fraction of a whole frame. No side may be under 32 pixels: the renderer refuses such a RAW.
"""
import argparse
from array import array
from hashlib import sha256
from math import sqrt
from pathlib import Path
from random import Random
import struct
import sys

ALL = {}                                                        # name -> (file name, what it is for, function giving bytes)


def fixture(name, suffix, about):
    def keep(f):
        ALL[name] = (name + suffix, about, f)
        return f
    return keep


def pitch(width, height):
    return min(36000 / max(width, height), 24000 / min(width, height))


def tile(width, height):
    return max(1, min(96, int(384 / pitch(width, height))))


# ---- pictures of light: "LIGHT1 width height kelvin most\n", then linear sRGB as little-endian floats

def light(width, height, pixel, kelvin=5000, most=1):
    values = array("f")
    for y in range(height):
        for x in range(width):
            values.extend(pixel(x, y))
    if sys.byteorder == "big":
        values.byteswap()
    return f"LIGHT1 {width} {height} {kelvin} {most}\n".encode() + values.tobytes()


@fixture("ramp", ".light", "320 x 240, a whole frame: the picture reference/verify.py pins. Enough batches for every shader trial")
def ramp():
    return light(320, 240, lambda x, y: (x / 320, y / 240, .15))


@fixture("steps", ".light", "960 x 40, 24 greys half a stop apart from 2^-9 up to 5.8")
def steps():
    grey = [(1 if k % 2 == 0 else 1.4142135623730951) * 2.0 ** (k // 2 - 9) for k in range(24)]
    return light(960, 40, lambda x, y: (grey[x // 40],) * 3, most=8)


@fixture("patches", ".light", "1200 x 36, twelve saturated colours at three levels, touching each other")
def patches():
    colours = [(1, 0, 0), (0, 1, 0), (0, 0, 1), (0, 1, 1), (1, 0, 1), (1, 1, 0), (1, .25, 0), (.5, 1, 0), (0, 1, .5), (0, .25, 1), (.5, 0, 1), (1, 0, .25)]
    level = (4, .5, .05)
    return light(1200, 36, lambda x, y: tuple(level[y // 12] * c for c in colours[x // 100]), most=4)


@fixture("points", ".light", "3000 x 64, single bright points (60, where grey is 0.18) and 2 x 2 blocks on black, on every colour of the sensor, near corners and tile edges")
def points():
    lit = {}
    for k in range(24):                                         # one pixel is one colour of the Bayer pattern
        x, y = 60 + 97 * k, 7 + 9 * k % 50
        lit[x, y] = (60, 60, 60)
    for k, colour in enumerate([(60, 60, 60), (60, 0, 0), (0, 60, 0), (0, 0, 60), (60, 30, 5), (8, 8, 8)]):
        for q in range(4):
            lit[2400 + 90 * k + q % 2, 30 + q // 2] = colour
    for x, y in ((0, 0), (2999, 0), (0, 63), (2999, 63), (1023, 31), (1024, 32)):
        lit[x, y] = (60, 60, 60)
    return light(3000, 64, lambda x, y: lit.get((x, y), (0, 0, 0)), most=64)


def flat(name, value, about):
    @fixture(name, ".light", f"800 x 33, {about}")
    def _():
        return light(800, 33, lambda x, y: value)


flat("black", (0, 0, 0), "no light at all")
flat("grey", (.18, .18, .18), "an even mid grey")
flat("white", (1, 1, 1), "even, where the sensor is full")
flat("amber", (.5, .2, .03), "an even lamp colour")


@fixture("edges", ".light", "6000 x 70 at the pitch of a 24 MP photo: hard edges on, just before and just after the tile borders, and a diagonal")
def edges():
    side = tile(6000, 70)
    dark, bright = (.01, .012, .02), (.9, .7, .4)

    def border(k):
        return side * k + (k % 3 - 1)                           # the last pixel of a tile, its first, its second

    def pixel(x, y):
        if x >= 4000:                                           # a diagonal through every place in a tile
            return bright if (x - 4000) // 7 % 20 < y // 7 else dark
        k = x // side
        across = (k + (x >= border(k)) + (x >= border(k + 1))) % 2
        down = y >= side + (k // 3 % 3 - 1)
        return bright if across ^ down else dark
    return light(6000, 70, pixel)


def small_scene(width, height):
    """A gradient with a lamp and coloured windows: something of everything in few pixels."""
    def pixel(x, y):
        u, v = x / width, y / height
        far = (x - width * .3) ** 2 + (y - height * .5) ** 2
        lamp = 1.6 / (1 + far / 6)
        window = ((.5, .08, .02), (.03, .3, .08), (.04, .06, .5))[int(u * 12) % 3] if .55 < u < .9 and .25 < v < .75 else (0, 0, 0)
        return .02 + .3 * u * u + lamp + window[0], .015 + .2 * u * v + .7 * lamp + window[1], .03 + .1 * v + .25 * lamp + window[2]
    return pixel


def scene(name, width, height, about, kelvin=5000, most=1):
    @fixture(name, ".light", f"{width} x {height}, {about}")
    def _():
        return light(width, height, small_scene(width, height), kelvin, most)


scene("odd", 641, 33, "odd in both directions, long side over 640 so proofs are reduced")
scene("portrait", 47, 701, "upright and odd: tiles cut at the right and the bottom")
scene("limit", 94, 32, "383 um per pixel, the most the graphics card takes: tiles of one pixel")
scene("tiny", 93, 32, "387 um per pixel, too coarse for the graphics card: the processor develops it")
scene("wide", 9700, 33, "3.7 um per pixel, tiles at their limit of 96 pixels", most=2)
scene("band", 3000, 200, "over 64 full batches in a part of a frame: the shader trials without groups of brightness")
for number, (kelvin, most) in enumerate(((1667, 1), (2222, 1), (3200, .5), (4000, 1), (4300, 4), (6504, .25), (25000, 1), (1000, 1), (99999, 2), ("3456.789", "0.333"))):
    scene(f"header{number}", 480, 32, f"kelvin {kelvin}, most {most}" + (" (kelvin out of range: 4300 is taken)" if kelvin in (1000, 99999) else ""), kelvin, most)


@fixture("noise", ".light", "1200 x 40, noise around almost nothing, a third of it below zero")
def noise():
    random = Random(20261225).random
    return light(1200, 40, lambda x, y: tuple((.0005 + .001 * (x // 300)) + .004 * (sum(random() for _ in range(4)) - 2) for _ in range(3)), kelvin=3200)


# ---- RAW files

TYPES = {"byte": (1, "B"), "text": (2, None), "short": (3, "H"), "long": (4, "I"), "ratio": (5, "II"), "raw": (7, None), "signed": (10, "ii")}


def tiff(tags, picture, order="<"):
    """A TIFF of one directory, its Exif directory (tags under "exif") and one strip."""
    def directory(tags, start):
        entries, more, far = b"", b"", start + 2 + 12 * len(tags) + 4
        for id, (kind, values) in sorted(tags.items()):
            code, form = TYPES[kind]
            if kind == "text":
                data = values.encode() + b"\0"
            elif kind == "raw":
                data = values
            elif kind in ("ratio", "signed"):
                data = b"".join(struct.pack(order + form, round(v * 1000000), 1000000) for v in values)
            else:
                data = struct.pack(order + form * len(values), *values)
            entries += struct.pack(order + "HHI", id, code, len(data) if kind in ("text", "raw") else len(values))
            if len(data) <= 4:
                entries += data.ljust(4, b"\0")
            else:
                entries += struct.pack(order + "I", far + len(more))
                more += data + b"\0" * (len(data) % 2)
        return struct.pack(order + "H", len(tags)) + entries + b"\0\0\0\0" + more

    tags = dict(tags)
    exif = tags.pop("exif", None)
    tags[273], tags[279] = ("long", [0]), ("long", [len(picture)])
    if exif:
        tags[34665] = ("long", [0])
    at = 8 + len(directory(tags, 8))                            # sizes do not depend on the offsets
    if exif:
        tags[34665] = ("long", [at])
        extra = directory(exif, at)
    else:
        extra = b""
    data = (at + len(extra) + 15) // 16 * 16
    tags[273] = ("long", [data])
    head = (b"II" if order == "<" else b"MM") + struct.pack(order + "HI", 42, 8)
    return (head + directory(tags, 8) + extra).ljust(data, b"\0") + picture


# Camera matrices (XYZ to camera) of an ordinary sensor, made up in the range of published ones.
LAMP = [.9741, -.4013, -.0322, -.4873, 1.3106, .1949, -.0714, .1668, .5922]
DAY = [.8532, -.3324, -.0726, -.4512, 1.2384, .2371, -.0628, .1503, .5581]
CFA = {"RGGB": (0, 1, 1, 2), "GRBG": (1, 0, 2, 1), "GBRG": (1, 2, 0, 1), "BGGR": (2, 1, 1, 0)}


def bayer(width, height, cfa="RGGB", black=(256, 256, 256, 256), white=4095, iso=800, exposure=None, neutral=(.7, 1, .4), seed=1,
          matrices=((17, LAMP), (21, DAY)), calibration=None, balance=None, orientation=1, opcodes=None, across=None, down=None, order="<", dng=True, make="Synthetic", model="Bayer One"):
    """A night street seen by a noisy sensor: lamps well past full, coloured signs, deep shadow."""
    random, colours = Random(seed).random, CFA[cfa]
    lamps = [(width * u, height * v, r * r) for u, v, r in ((.13, .4, 5), (.37, .7, 9), (.62, .25, 3), (.93, .55, 14))]
    signs = ((.9, .05, .03), (.04, .5, .1), (.05, .1, .9), (.7, .6, .05), (.5, .05, .6))
    gain = (iso or 100) / 100 * .00004                          # shot noise; read noise beside it
    values = array("H")
    for y in range(height):
        for x in range(width):
            c = colours[y % 2 * 2 + x % 2]
            v = .004 + .05 * x / width * (1 + y / height)
            for lx, ly, r2 in lamps:
                far = (x - lx) ** 2 + (y - ly) ** 2
                v += (6 if far < r2 else .5 * r2 / far) * (1, .8, .5)[c]
            if height * .4 < y < height * .8 and (sign := int(x * 23 / width)) % 4 == 2:
                v += signs[sign // 4 % 5][c]
            v *= neutral[c]
            v += sqrt(gain * v + gain * gain * 4) * (random() + random() + random() + random() + random() + random() - 3) * 1.4142135623730951
            b = black[y % 2 * 2 + x % 2]
            values.append(max(0, min(white, int(b + v * (white - b) + .5))))
    if sys.byteorder != ("little" if order == "<" else "big"):
        values.byteswap()
    tags = {254: ("long", [0]), 256: ("long", [width]), 257: ("long", [height]), 258: ("short", [16]), 259: ("short", [1]), 262: ("short", [32803]),
            271: ("text", make), 272: ("text", model), 274: ("short", [orientation]), 277: ("short", [1]), 278: ("long", [height]), 284: ("short", [1]),
            33421: ("short", [2, 2]), 33422: ("byte", colours)}
    if dng:
        tags |= {50706: ("byte", [1, 4, 0, 0]), 50707: ("byte", [1, 1, 0, 0]), 50708: ("text", f"{make} {model}"), 50710: ("byte", [0, 1, 2]), 50711: ("short", [1]),
                 50713: ("short", [2, 2]), 50714: ("long", black), 50717: ("long", [white]), 50728: ("ratio", neutral)}
        for k, (illuminant, matrix) in enumerate(matrices):
            tags[50721 + k], tags[50778 + k] = ("signed", matrix), ("short", [illuminant])
            if calibration:
                tags[50723 + k] = ("signed", calibration[k])
        if across:                                              # BlackLevelDeltaH, a number for each column, repeated from these few
            tags[50715] = ("signed", [across[x % len(across)] for x in range(width)])
        if down:                                                # BlackLevelDeltaV, a number for each row
            tags[50716] = ("signed", [down[y % len(down)] for y in range(height)])
        if balance:
            tags[50727] = ("ratio", balance)
        if exposure is not None:
            tags[50730] = ("signed", [exposure])
        if opcodes:
            tags[51022] = ("raw", opcodes)
    if iso:
        tags["exif"] = {34855: ("short", [iso])}
    return tiff(tags, values.tobytes(), order)


def radial(k, x, y):
    """OpcodeList3 with one FixVignetteRadial; opcode lists are always big-endian."""
    return struct.pack(">IIIII7d", 1, 3, 0x01030000, 0, 56, *k, x, y)


def raw(name, about, *size, **settings):
    @fixture(name, ".dng" if settings.get("dng", True) else ".tif", f"{size[0]} x {size[1]}, {about}")
    def _():
        return bayer(*size, **settings)


raw("night", "a whole 3:2 frame, ISO 3200: every shader trial, with dark and bright batches", 900, 600, iso=3200, exposure=.5, black=(256, 256, 256, 256), seed=11)
raw("rggb", "14 bits, a black level for each place, ISO 100", 1200, 64, cfa="RGGB", black=(512, 515, 509, 520), white=16383, iso=100, exposure=0, seed=21)
raw("grbg", "turned by 180 degrees, calibration and analog balance", 1200, 64, cfa="GRBG", iso=400, exposure=-1, orientation=3, seed=22,
    calibration=([1.02, 0, 0, 0, 1, 0, 0, 0, .97], [.99, 0, 0, 0, 1, 0, 0, 0, 1.03]), balance=(1.1, 1, .95))
raw("gbrg", "turned clockwise, ISO 6400", 1200, 64, cfa="GBRG", iso=6400, exposure=.33, orientation=6, seed=23)
raw("bggr", "turned anticlockwise, big-endian", 1201, 65, cfa="BGGR", iso=1600, exposure=.7, orientation=8, order=">", seed=24)
raw("bright", "BaselineExposure +3: light far over 1", 1200, 64, exposure=3, seed=25)
raw("plain", "one matrix, no ISO (no noise filter), no BaselineExposure, full 16 bits, no black level", 1200, 64, iso=None, black=(0, 0, 0, 0), white=65535, matrices=((21, DAY),), seed=26)
raw("vignette", "OpcodeList3 with a radial vignette off the centre, turned clockwise", 1200, 64, exposure=0, orientation=6, opcodes=radial((.6, .3, -.2, .1, .05), .42, .6), seed=27)
raw("sunken", "BlackLevelDeltaV below zero beside a black level for each place: the renderer takes no delta below zero", 1200, 64, black=(64, 64, 64, 64), white=1023, down=(-3,), seed=32)
raw("tilted", "BlackLevelDeltaH up and BlackLevelDeltaV down: only the first counts", 1200, 64, across=(20, 24.5, 31), down=(-38, -44), seed=33)
raw("balanced", "matrices for numbers that are already white-balanced: the adapter repairs them", 1200, 64, neutral=(.5, 1, .6), seed=28,
    matrices=((21, [m / (sum(a * b for a, b in zip(DAY[i // 3 * 3:i // 3 * 3 + 3], (.9505, 1, 1.089)))) for i, m in enumerate(DAY)]),))
raw("strange", "a matrix that gives white a negative red: the renderer falls back to LibRaw's own colours", 1200, 64, matrices=((21, [-m for m in DAY[:3]] + DAY[3:]),), seed=29)
raw("large", "over 1950 pixels long, so `small` averages 2 x 2 of each colour", 2802, 134, exposure=.25, cfa="GRBG", orientation=6, seed=30)
raw("foreign", "a RAW that is no DNG, which the adapter wraps", 1200, 64, dng=False, white=16383, black=(512,) * 4, make="SONY", model="ILCE-7M3", seed=31)

# ---- files to be refused

raw("narrow", "a side under 32 pixels", 1200, 24, seed=41)


@fixture("cut", ".dng", "a DNG that ends in the middle of its picture")
def cut():
    whole = bayer(1200, 64, seed=42)
    return whole[:len(whole) // 2]


@fixture("junk", ".bin", "bytes that are no picture")
def junk():
    return Random(43).randbytes(5000)


@fixture("empty", ".dng", "an empty file")
def empty():
    return b""


@fixture("short", ".light", "a picture of light that ends early")
def short():
    return light(64, 48, lambda x, y: (.2, .2, .2))[:-5000]


@fixture("headless", ".light", "a picture of light without its size")
def headless():
    return b"LIGHT1 320 -240 5000 1\n" + b"\0" * 4000


def write(folder, names=None):
    """Writes the fixtures; returns name -> (path, SHA-256). They are read-only: every program gets the same bytes."""
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    out = {}
    for name in names or ALL:
        file, _, make = ALL[name]
        data = make()
        path = folder / file
        path.unlink(missing_ok=True)
        path.write_bytes(data)
        path.chmod(0o444)
        out[name] = path, sha256(data).hexdigest()
    return out


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("outdir", nargs="?", type=Path)
    parser.add_argument("names", nargs="*", metavar="NAME")
    parser.add_argument("--list", action="store_true", help="names and what they are for")
    args = parser.parse_args()
    if args.list or not args.outdir:
        for name, (_, about, _) in ALL.items():
            print(f"{name:10} {about}")
    else:
        if unknown := set(args.names) - set(ALL):
            parser.error(f"no such fixture: {', '.join(sorted(unknown))}")
        for name in args.names or ALL:
            for path, digest in write(args.outdir, [name]).values():
                print(digest, path, flush=True)
