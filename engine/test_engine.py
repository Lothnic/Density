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

    def run(*args):
        return subprocess.check_output(
            [engine, *map(str, args)], cwd=work, text=True, timeout=120,
            env=dict(os.environ, XDG_CACHE_HOME=str(work / "cache")),
        ).splitlines()

    labels = [line.split("\t", 1) for line in run("films")]
    assert [name for name, _ in labels] == ["Neon 640T", "Helium 640T", "Silver BW"]
    assert labels[2][1].startswith("Black and white")

    # A synthetic colour ramp in Density's linear-light interchange format.
    width, height = 320, 240
    light = work / "light"
    with light.open("wb") as output:
        output.write(f"LIGHT1 {width} {height} 5000 1\n".encode())
        for y in range(height):
            for x in range(width):
                output.write(struct.pack("<fff", x / width, y / height, 0.15))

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
        print(name, "OK")


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
