"""Check the shipped Density v0.1.1 renderer and its fixed-seed RGB output."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import struct
import subprocess
import tempfile


ENGINE = "01dae63afbeae2e08faaa929db53487f5dca2abf170d5474b4cf77d2fcf774f1"
RAMP = "bd450f6ba158b58e003130d418c3f4666d488c35d05bc07e6d213b4246d28723"
PROOF = "597a99263353a3013011bbbd619fefa16ea77b675d4a5102644f6fa7bfe9dee8"
FILMS = (
    ("Neon 640T", "e122ca680e1a4915bc822a9e14e33d4bab4f2efa9704cc4ea46dbb9047e6ddd6"),
    ("Helium 640T", "3edda549c54e70e78c16fbda0ad376cc2eaf5dd5a30318b0c6bf5b9ad1b3b16e"),
    ("Silver BW", "0ea5058063a00faf6e3e70693e5a1b44f4ce734a79496791bb779e3f25f79902"),
)


def check(path, expected):
    actual = sha256(path.read_bytes()).hexdigest()
    if actual != expected:
        raise SystemExit(f"{path.name}: expected {expected}, got {actual}")
    print(f"{path.name}: OK", flush=True)


def verify(engine, work):
    def run(*args):
        return subprocess.check_output(
            [engine, *args], cwd=work, text=True, timeout=120,
            env=dict(os.environ, XDG_CACHE_HOME=str(work / "cache")),
        ).splitlines()

    check(engine, ENGINE)
    labels = [line.split("\t")[0] for line in run("films")]
    if labels != [name for name, _ in FILMS]:
        raise SystemExit(f"Unexpected film order: {labels}")

    # Same synthetic light as test_engine.py. Hash only after the process exits,
    # since the final pass replaces the pixels streamed during development.
    light = work / "ramp.light"
    with light.open("wb") as f:
        f.write(b"LIGHT1 320 240 5000 1\n")
        for y in range(240):
            for x in range(320):
                f.write(struct.pack("<fff", x / 320, y / 240, 0.15))
    check(light, RAMP)
    proof = work / "proof.rgb"
    if run("proof", light, proof, "0:0", "1:0", "2:0") != ["size 320 240"]:
        raise SystemExit("Unexpected proof dimensions")
    check(proof, PROOF)
    for stock, (name, digest) in enumerate(FILMS):
        rgb = work / f"{name}.rgb"
        lines = run("develop", str(stock), "0", "42", light, rgb)
        if lines[:1] != ["size 320 240"]:
            raise SystemExit(f"{name}: unexpected development dimensions")
        check(rgb, digest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path, help="path to the v0.1.1 density-engine executable")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        verify(args.engine.resolve(strict=True), Path(temp))
