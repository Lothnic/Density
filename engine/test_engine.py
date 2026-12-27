"""Exercise the standalone renderer with no room, user photos or external engine."""
from pathlib import Path
from tempfile import TemporaryDirectory
import os
import shutil
import struct
import subprocess
import sys


def check(source, work):
    # Run only the executable from a fresh location, away from the build tree.
    engine = shutil.copy2(source, work / "density-engine")

    environment = dict(os.environ, XDG_CACHE_HOME=str(work / "cache"))
    environment.pop("DENSITY_ENGINE_GRAIN", None)

    def run(*args, **settings):
        return subprocess.check_output(
            [engine, *map(str, args)], cwd=work, text=True, timeout=120,
            env=environment | settings,
        ).splitlines()

    labels = [line.split("\t", 1) for line in run("films")]
    assert [name for name, _ in labels] == ["Neon 640T", "Helium 640T", "Silver BW", "Copper 200D", "Xenon 100D"]
    assert labels[2][1].startswith("Black and white")

    # A synthetic colour ramp in Density's linear-light interchange format.
    width, height = 320, 240
    light = work / "light"
    with light.open("wb") as output:
        output.write(f"LIGHT1 {width} {height} 5000 1\n".encode())
        for y in range(height):
            for x in range(width):
                output.write(struct.pack("<fff", x / width, y / height, 0.15))

    # The same light as the numbers a sensor would give: a sixth of the size.
    short = work / "short light"
    with short.open("wb") as output:
        output.write(f"LIGHT2 {width} {height} 5000 1\n".encode())
        for y in range(height):
            for x in range(width):
                rgb = struct.unpack("<fff", struct.pack("<fff", x / width, y / height, 0.15))
                output.write(struct.pack("<H", int(rgb[y % 2 + x % 2] * 65535 + 0.5)))

    rgb = work / "picture"
    [size] = run("proof", light, rgb, "0:0", "1:0", "2:0")
    tag, w, h = size.split()
    assert tag == "size" and rgb.stat().st_size == 9 * int(w) * int(h) > 0
    images = set()
    for stock, (name, _) in enumerate(labels):
        rgb.unlink()
        size, *rows = run("develop", stock, 0, 42, light, rgb)
        assert size == f"size {width} {height}", size
        remaining = height
        for row in rows:
            tag, start, count = row.split()
            assert tag == "rows" and int(count) > 0
            remaining -= int(count)
            assert int(start) == remaining
        assert remaining == 0
        data = rgb.read_bytes()
        assert len(data) == 3 * width * height and max(data) > min(data)
        assert data not in images
        images.add(data)

        # Without crystals: other grain, the same tones.
        run("develop", stock, 0, 42, light, rgb, DENSITY_ENGINE_GRAIN="statistics")
        other = rgb.read_bytes()
        assert len(other) == len(data) and other != data
        for channel in range(3):
            tint = (sum(other[channel::3]) - sum(data[channel::3])) / (width * height)
            assert abs(tint) < 0.5, tint
        # A card without room for the whole picture spreads the light in blocks: the same picture.
        rgb.unlink()
        run("develop", stock, 0, 42, light, rgb, DENSITY_ENGINE_LIGHT="blocks")
        assert rgb.read_bytes() == data, "light in blocks"

        rgb.unlink()
        run("develop", stock, 0, 42, short, rgb)
        assert rgb.read_bytes() == data, "short light"

        # The photo opened first, the rest said later, with a space in the file's name.
        early = work / "opened early"
        for order in (f"{stock} 0 42 {early}\n", ""):
            waited = subprocess.run([engine, "ready", str(stock), light], input=order, cwd=work, text=True, env=environment,
                                    capture_output=True, timeout=120)
            assert waited.returncode == 0, waited.stderr
            if waited.stdout: assert waited.stdout.startswith("ready\n")       # nothing at all: memory is short
        if early.exists():
            assert early.read_bytes() == data, "opened early"
            early.unlink()
        print(name, "OK")

    # A picture that doesn't say what its white was: daylight for the daylight colour films, between lamps and daylight for the others.
    rest = light.read_bytes().split(b"\n", 1)[1]
    def white(kelvin):
        file = work / f"white {kelvin}"
        file.write_bytes(f"LIGHT1 {width} {height} {kelvin} 1\n".encode() + rest)
        return file
    pictures = {}
    for stock, kelvin in ((0, 4300), (2, 4300), (3, 5500), (4, 5500)):
        for file in (white(0), white(kelvin)):
            run("develop", stock, 0, 42, file, rgb)
            pictures[stock, file.name] = rgb.read_bytes()
        assert pictures[stock, "white 0"] == pictures[stock, f"white {kelvin}"], f"unknown white, film {stock}"
    run("proof", white(0), rgb, "0:0", "3:0")
    mixed = rgb.read_bytes()
    run("proof", white(4300), rgb, "0:0")
    night = rgb.read_bytes()
    run("proof", white(5500), rgb, "3:0")
    assert mixed == night + rgb.read_bytes(), "unknown white in proofs"
    for first, then in ((0, 3), (3, 0)):       # opened for one kind of film, developed on the other
        waited = subprocess.run([engine, "ready", str(first), white(0)], input=f"{then} 0 42 {early}\n", cwd=work, text=True, env=environment,
                                capture_output=True, timeout=120)
        assert waited.returncode == 0, waited.stderr
        if early.exists():
            assert early.read_bytes() == pictures[then, "white 0"], "opened for another film"
            early.unlink()
    print("Unknown white OK")

    wrong = subprocess.run([engine, "develop", "0", "0", "42", light, rgb], env=environment | {"DENSITY_ENGINE_GRAIN": "none"},
                           stderr=subprocess.DEVNULL)
    assert wrong.returncode == 2


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
