"""Run the pinned reference renderer and a candidate on the same inputs and compare what they give, byte by byte.

    python3 engine/compare/compare.py REFERENCE CANDIDATE [--quick] [--only 'develop/grey/*'] [--json record.json]

Exit code: 0 all agree, 1 something differs or failed, 2 wrong use or not the pinned reference. README.md says what is covered.
"""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from fnmatch import fnmatch
from hashlib import file_digest, sha256
import importlib.util
import json
from operator import sub
import os
from pathlib import Path
import platform
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time

import fixtures

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("verify", HERE.parent / "reference/verify.py")
verify = importlib.util.module_from_spec(spec)
spec.loader.exec_module(verify)

FORMAT = 1                                                      # of the record and of the cache; a new number empties the cache
CACHE = HERE.parents[1] / "build/compare-cache"
FILMS = ("neon", "helium", "silver")
PATIENCE = 3                                                    # seconds Density waits after SIGTERM before it kills (latent/guest.cpp)
DEVICE = re.compile(r"VK_ERROR|vulkan|device (was )?lost|no (graphics|vulkan|suitable) (card|device)|graphics (card|device)", re.I)


# ---- what is compared

@dataclass
class Case:
    name: str
    args: list                                                  # {in}, {out}, {work} and {none} are filled in for each run
    input: str = ""                                             # name of a fixture or of a private RAW
    groups: tuple = ()
    expect: int = 0                                             # exit code the reference must have, or the case itself is wrong
    images: int = 0                                             # pictures of one size in the output, one below the other
    bytes: bool = False                                         # the output is a file to compare as it is
    stop: int = 0                                               # SIGTERM after so many lines
    copy: bool = False                                          # the input is the reference's `small` copy of the fixture
    env: dict = field(default_factory=dict)
    pinned: str = ""                                            # SHA-256 of the output that reference/verify.py expects
    private: bool = False

    @property
    def progress(self):
        return self.args[:1] == ["develop"]


def develop(fixture, film, stops="0", seed="42", groups=(), **more):
    return Case(f"develop/{fixture}/{FILMS[film]}/{stops}/{seed}", ["develop", str(film), stops, seed, "{in}", "{out}"], fixture, ("develop", *groups), images=1, **more)


def proof(fixture, settings, groups=(), label="", **more):
    return Case(f"proof/{fixture}{label}", ["proof", "{in}", "{out}", *settings.split()], fixture, ("proof", *groups), images=len(settings.split()), **more)


def small(fixture, groups=(), **more):
    return Case(f"small/{fixture}", ["small", "{in}", "{out}"], fixture, ("small", *groups), bytes=True, **more)


def cases():
    every = "0:-2 0:0 0:2 1:-2 1:0 1:2 2:-2 2:0 2:2"
    raws = "night rggb grbg gbrg bggr bright plain vignette sunken tilted balanced strange foreign".split()
    out = [Case("films", ["films"], groups=("behaviour", "quick"))]

    # previews and small copies: everything, since they take a moment
    out.append(proof("ramp", "0:0 1:0 2:0", ("quick",), pinned=verify.PROOF))
    for name in ("steps patches points black grey white amber edges odd portrait limit tiny wide band noise".split()
                 + [f"header{k}" for k in range(10)] + raws):
        out.append(proof(name, every, ("quick",)))
    out.append(proof("odd", "2:-0.5 0:-4 1:0.37 0:2 1:1.5 2:-0.5 0:-4", ("quick",), "-order"))
    out += [small(name, ("quick",)) for name in raws + ["large"]]
    out += [proof(name, every, ("quick",), "-small", copy=True) for name in ("large", "foreign", "vignette", "bggr")]

    # whole frames
    out += [develop("ramp", k, groups=("full", "repeat") + (("quick",) if k == 2 else ()), pinned=verify.FILMS[k][1]) for k in range(3)]
    out += [develop("night", 0, "0", "7", ("full", "raw-made")), develop("night", 1, "-2", "42", ("full", "raw-made")), develop("night", 2, "2", "-1", ("full", "raw-made"))]

    # strips: film, stops, seed
    quick = {("grey", 0), ("grey", 1), ("grey", 2), ("edges", 0), ("points", 1), ("odd", 2), ("portrait", 0), ("rggb", 0), ("gbrg", 1), ("bggr", 2), ("vignette", 0), ("sunken", 2), ("header2", 2)}
    repeat = {"grey", "points", "edges", "rggb"}
    strips = {
        "steps": "0,0,42 1,0,42 2,0,42 0,-2,42 1,2,42 2,-2,7 2,2,42", "patches": "0,0,42 1,0,42 2,0,42 0,2,42 1,-2,7",
        "points": "0,0,42 1,0,42 2,0,42 0,2,7 1,2,42", "black": "0,0,42 1,0,42 2,0,42",
        "grey": "0,0,42 1,0,42 2,0,42 0,0,7 0,0,-1 1,0.37,-1 2,0,-1 0,-4,42 1,-4,42 2,-4,42 0,0,2147483647 1,0,-2147483648 2,0,0",
        "white": "0,2,42 1,2,42 2,2,42", "amber": "0,0,42 1,0,42", "edges": "0,0,42 1,0,42 2,0,42", "odd": "0,0.37,42 1,0,-1 2,2,7",
        "portrait": "0,0,42 1,-2,7 2,0,-1", "limit": "2,0,42", "wide": "0,0,42 1,2,42 2,-2,7", "band": "0,0,42 1,0,42 2,0,42", "noise": "0,2,42 1,0,42 2,2,42",
        "rggb": "0,0,42 1,-2,7 2,0,42", "grbg": "0,2,-1 1,0,42 2,-2,42", "gbrg": "0,0,7 1,0,42 2,2,42", "bggr": "0,-2,42 1,2,42 2,0,42",
        "bright": "0,0,42 1,0,42 2,2,42", "plain": "0,0,42 2,0,42", "vignette": "0,0,42 1,0,42 2,0,42", "sunken": "0,0,42 2,0,42", "tilted": "1,0,42", "balanced": "0,0,42 2,0,42", "strange": "0,0,42 2,0,42",
        "large": "0,0,42 1,0,42", "foreign": "1,0,42 2,0,42"}
    strips |= {f"header{k}": f"{k % 3},0,42" for k in range(10)}
    for name, settings in strips.items():
        for n, (film, stops, seed) in enumerate(s.split(",") for s in settings.split()):
            first = (name, int(film)) in quick and all(int(film) != int(s.split(",")[0]) for s in settings.split()[:n])
            groups = (("quick",) if first else ()) + (("repeat",) if name in repeat and stops == "0" and seed == "42" else ()) + (("raw-made",) if fixtures.ALL[name][0][-4:] != "ight" else ())
            out.append(develop(name, int(film), stops, seed, groups))

    # the processor, over the pitch the graphics card takes: minutes each, so by default only the first rows, in stop/processor
    out += [develop("tiny", k, groups=("processor", "slow")) for k in range(3)]

    # how it behaves
    def wrong(name, args, expect, input="", **more):
        out.append(Case(f"behaviour/{name}", args.split(), input, ("behaviour", "quick"), expect, **more))
    wrong("no-arguments", "", 2)
    wrong("unknown-word", "print {in} {out}", 2, "grey")
    wrong("proof-without-film", "proof {in} {out}", 2, "grey")
    wrong("proof-film-9", "proof {in} {out} 9:0", 2, "grey")
    wrong("proof-bad-setting", "proof {in} {out} 0:0 neon", 2, "grey")
    wrong("small-too-many", "small {in} {out} 1", 2, "rggb")
    wrong("develop-too-few", "develop 0 0 42 {in}", 2, "grey")
    wrong("develop-film-9", "develop 9 0 42 {in} {out}", 2, "grey")
    wrong("develop-film-minus-1", "develop -1 0 42 {in} {out}", 2, "grey")
    wrong("develop-stops-over", "develop 0 2.01 42 {in} {out}", 2, "grey")
    wrong("develop-stops-under", "develop 0 -4.01 42 {in} {out}", 2, "grey")
    wrong("develop-stops-nan", "develop 0 nan 42 {in} {out}", 2, "grey")
    for name in ("junk", "empty", "cut", "narrow"):
        wrong(f"develop-{name}", "develop 0 0 42 {in} {out}", 3, name)
    for name in ("junk", "empty", "cut", "grey"):
        wrong(f"small-{name}", "small {in} {out}", 3, name)
    for name in ("junk", "cut", "short", "headless"):
        wrong(f"proof-{name}", "proof {in} {out} 0:0", 1, name)
    for name in ("short", "headless"):
        wrong(f"develop-{name}", "develop 0 0 42 {in} {out}", 1, name)
    wrong("develop-no-input", "develop 0 0 42 {none} {out}", 3)
    wrong("proof-no-input", "proof {none} {out} 0:0", 1)
    wrong("small-no-input", "small {none} {out}", 3)
    wrong("develop-no-folder", "develop 2 0 42 {in} {none}/out", 1, "grey")
    wrong("proof-no-folder", "proof {in} {none}/out 0:0", 1, "grey")
    wrong("small-no-folder", "small {in} {none}/out", 3, "rggb")
    wrong("proof-disk-full", "proof {in} /dev/full 0:0", 1, "grey")
    wrong("develop-disk-full", "develop 2 0 42 {in} /dev/full", 1, "grey")
    wrong("no-room-to-work", "proof {in} {out} 0:0", 1, "grey", env={"XDG_CACHE_HOME": "/dev/null"})
    out.append(develop("grey", 0, "0", "0x2a", ("behaviour",)))         # the seed may be hexadecimal, and is cut to 32 bits
    out.append(develop("grey", 0, "0", "4294967338", ("behaviour",)))

    def stop(name, lines, fixture, film, *groups):
        out.append(Case(f"stop/{name}", ["develop", str(film), "0", "42", "{in}", "{out}"], fixture, ("stop", *groups), 1, 1, stop=lines))
    stop("at-once", 1, "ramp", 0, "quick")
    stop("part-way", 9, "ramp", 1, "quick")
    stop("processor", 5, "tiny", 2, "processor")
    return out


def private(name):
    """The cases for a photo that stays where it is: its pixels are never kept in the cache."""
    more = dict(private=True)
    return [small(name, ("raw",), **more), proof(name, "0:-2 0:0 0:2 1:-2 1:0 1:2 2:-2 2:0 2:2", ("raw",), "-small", copy=True, **more),
            *(develop(name, k, groups=("raw",), **more) for k in range(3))]


# ---- one run

def signals(code):
    """The signal that ended a program, also when a shell stood in between."""
    number = -code if code < 0 else code - 128 if code > 128 else 0
    try:
        return signal.Signals(number).name if number else ""
    except ValueError:
        return ""


def batches(width, height):
    """The least number of batches of four tiles the card needs for a picture."""
    t = fixtures.tile(width, height)
    return -(-(-(-width // t)) // 4) * -(-height // t)


def progress(lines):
    """Size, rows done and what is wrong with the order in which they were announced."""
    size, done, wrong = None, 0, []
    for n, line in enumerate(lines):
        if m := re.fullmatch(r"size ([1-9]\d*) ([1-9]\d*)", line):
            if n:
                wrong.append(f"line {n + 1}: a second size, or one after the first rows")
            else:
                size = int(m[1]), int(m[2])
        elif (m := re.fullmatch(r"rows (\d+) ([1-9]\d*)", line)) and size:
            first, count = int(m[1]), int(m[2])
            due = size[1] - done                                # the next strip ends above this row
            if first + count < due:
                wrong.append(f"line {n + 1}: rows {first + count}..{due - 1} were skipped")
            elif first + count > due:
                wrong.append(f"line {n + 1}: rows {due}..{first + count - 1} were announced again")
            done = size[1] - first
        else:
            wrong.append(f"line {n + 1}: unexpected: {line[:80]!r}")
    if not size:
        wrong.insert(0, "no size was announced")
    return size, done, wrong


@dataclass
class Program:
    role: str
    path: Path
    sha: str

    @property
    def known(self):                                            # says on stderr what the card does, with DENSITY_ENGINE_PROFILE=1
        return self.sha == verify.ENGINE


def run(program, case, source, folder, limit, true_size=None):
    """Runs a program once in a folder of its own. Returns the record and the bytes it wrote (None: no file).
    `true_size` is the picture's size if the reference has already told it: a wrong one says nothing about the card."""
    folder.mkdir()
    cache = folder / "cache"
    cache.mkdir()
    out = folder / "out"
    fill = {"{in}": str(source), "{out}": str(out), "{work}": str(folder), "{none}": str(folder / "none")}

    def filled(a):
        for k, v in fill.items():
            a = a.replace(k, v)
        return a
    env = {k: v for k, v in os.environ.items() if not k.startswith("DENSITY_")} | {"XDG_CACHE_HOME": str(cache), "DENSITY_ENGINE_PROFILE": "1"} | case.env
    errors, lines, sent, late = folder / "stderr", [], 0.0, []
    begun = time.monotonic()
    with errors.open("wb") as err:
        child = subprocess.Popen([program.path, *map(filled, case.args)], cwd=folder, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=err, start_new_session=True)

    def end(why):
        late.append(why)
        for how in (signal.SIGTERM, signal.SIGKILL):
            try:
                os.killpg(child.pid, how)
            except ProcessLookupError:
                return
            time.sleep(1)
    watch = threading.Timer(limit, end, ["timeout"])
    watch.start()
    try:
        first = True
        for raw in child.stdout:
            lines.append(raw.decode(errors="replace").rstrip("\n"))
            if case.stop and len(lines) == case.stop:
                sent = time.monotonic()
                os.killpg(child.pid, signal.SIGTERM)
            if first and lines[-1].startswith("rows ") and program.known and not case.stop:
                first = False                                   # the reference gave up on the card without a word: that would take minutes
                size = progress(lines)[0]
                if size and fixtures.pitch(*size) <= 384 and b"card: " not in errors.read_bytes():
                    end("processor")
        _, status, use = os.wait4(child.pid, 0)
        child.returncode = os.waitstatus_to_exitcode(status)
    finally:
        watch.cancel()
        if child.returncode is None:
            os.killpg(child.pid, signal.SIGKILL)
            child.wait()
        child.stdout.close()
    seconds = time.monotonic() - begun
    text = errors.read_text(errors="replace")
    card = [line for line in text.splitlines() if line.startswith("card:")]
    said = "\n".join(line for line in text.splitlines() if not line.startswith("card:"))
    for k, v in sorted(fill.items(), key=lambda i: -len(i[1])):
        said = said.replace(v, k)
    data = out.read_bytes() if out.is_file() else None
    left = [str(p.relative_to(cache)) for p in cache.rglob("*") if (p.is_file() or len(p.relative_to(cache).parts) > 1) and not p.relative_to(cache).parts[0].lower().startswith(("nvidia", "mesa", "radv"))]
    r = {"exit": child.returncode, "seconds": round(seconds, 3), "processor_seconds": round(use.ru_utime + use.ru_stime, 3), "peak_memory_mb": round(use.ru_maxrss / 1024, 1),
         "stdout": lines, "stderr": said, "card": card[-1:], "output_bytes": None if data is None else len(data), "output_sha256": None if data is None else sha256(data).hexdigest(), "left_behind": sorted(left)}
    if sent:
        r["seconds_to_stop"] = round(begun + seconds - sent, 3)
    if case.progress:
        size, done, wrong = progress(lines)
        if size and not wrong and done < size[1] and not case.stop and case.expect == 0:
            wrong.append(f"rows 0..{size[1] - done - 1} were never announced")
        r |= {"size": size, "rows": done, "strips": max(0, len(lines) - 1), "progress": wrong or "complete" if size and done == size[1] else wrong or "partial"}
        if size:
            true_size = true_size or size
            need, m = batches(*true_size), re.match(r"card: (\d+) batches", card[-1]) if card else None
            r["backend"] = ("processor" if fixtures.pitch(*true_size) > 384 else "card" if m and int(m[1]) >= need or card and case.stop
                            else "processor instead of the card" if program.known or card else "not stated")
    elif lines and (m := re.fullmatch(r"size (\d+) (\d+)", lines[0])):
        r["size"] = int(m[1]), int(m[2])
    r["trouble"] = ("timeout" if "timeout" in late else "device" if "processor" in late or child.returncode and DEVICE.search(said) or r.get("backend") == "processor instead of the card" and child.returncode == 0
                    else "crash" if signals(child.returncode) else "")
    shutil.rmtree(folder)
    return r, data


# ---- comparing two runs

def difference(a, b, width):
    """Where and how much two pictures of the same size differ, or None."""
    if a == b:
        return None
    step = 1 << 16
    at = next(k for k in range(0, len(a), step) if a[k:k + step] != b[k:k + step])
    first = next(k for k in range(at, len(a)) if a[k] != b[k])
    sizes = Counter(map(abs, map(sub, a, b)))
    del sizes[0]
    return {"x": first // 3 % width, "y": first // 3 // width, "channel": "RGB"[first % 3], "reference": a[first], "candidate": b[first],
            "mismatches": sizes.total(), "share": sizes.total() / len(a), "largest_error": max(sizes), "histogram": {str(k): sizes[k] for k in sorted(sizes)}}


def judge(case, a, b, pa, pb):
    """What is wrong with run b, measured by run a: a list of (kind, sentence), and a record for each picture."""
    wrong, images = [], []

    def say(kind, text):
        wrong.append((kind, text))
    if b["trouble"] == "device":
        say("device", "it did not get the graphics card: " + (b["stderr"].splitlines() or [b.get("backend", "")])[-1])
        return wrong, images
    if b["trouble"] == "timeout":
        say("timeout", f"no end after {b['seconds']:.0f} s")
        return wrong, images
    if b["trouble"] == "crash" and b["exit"] != a["exit"]:
        say("crash", f"{signals(b['exit'])}; {(b['stderr'].splitlines() or ['nothing on stderr'])[-1]}")
    elif b["exit"] != a["exit"]:
        say("exit", f"exit code {b['exit']}, not {a['exit']}; {(b['stderr'].splitlines() or ['nothing on stderr'])[-1]}")
    if a.get("size") != b.get("size"):
        say("dimensions", f"{b.get('size')}, not {a.get('size')}")
    if case.progress and isinstance(b["progress"], list) and case.expect in (0, 1) and a["progress"] != b["progress"]:
        say("progress", "; ".join(b["progress"][:3]) + (f" and {len(b['progress']) - 3} more" if len(b["progress"]) > 3 else ""))
    if wrong and wrong[0][0] in ("crash", "exit", "dimensions"):
        return wrong, images
    if case.stop:
        if b["seconds_to_stop"] > PATIENCE >= a["seconds_to_stop"]:
            say("stop", f"it took {b['seconds_to_stop']:.1f} s to stop; Density kills it after {PATIENCE} s")
        if a["size"] and pa is not None and pb is not None:     # both keep the rows they had announced
            width, both = a["size"][0], min(a["rows"], b["rows"])
            start = 3 * width * (a["size"][1] - both)
            pa, pb = pa[start:3 * width * a["size"][1]], pb[start:3 * width * a["size"][1]]
            images.append({"rows_compared": both, "difference": difference(pa, pb, width) if len(pa) == len(pb) else {"bytes": [len(pa), len(pb)]}})
            if images[0]["difference"]:
                say("pixels", f"in the rows announced before the stop: {images[0]['difference']}")
    elif not (case.progress and a["stdout"]) and a["stdout"] != (b["stdout"][:len(a["stdout"])] if case.name == "films" else b["stdout"]):    # newer films come after its own
        say("message", f"stdout {b['stdout'][:4]}, not {a['stdout'][:4]}")
    if case.expect and a["stderr"] != b["stderr"]:
        say("message", f"stderr {b['stderr'][-200:]!r}, not {a['stderr'][-200:]!r}")
    if not case.stop and (a["output_bytes"] is None) != (b["output_bytes"] is None):
        say("output", "it wrote no output" if pb is None else "it wrote an output where the reference writes none")
    elif not case.stop and pa is not None and a["output_sha256"] != b["output_sha256"]:
        one = 3 * a["size"][0] * a["size"][1] if case.images and a.get("size") else 0
        if case.expect:                                         # what is in the file after a failure is of no use to anybody
            pass
        elif not one or len(pa) != len(pb):
            at = next((k for k, (p, q) in enumerate(zip(pa, pb)) if p != q), min(len(pa), len(pb)))
            say("output", f"{len(pb)} bytes, not {len(pa)}; the first difference is at byte {at}")
        else:
            for n in range(case.images):
                p, q = pa[n * one:(n + 1) * one], pb[n * one:(n + 1) * one]
                d = difference(p, q, a["size"][0])
                images.append({"picture": n, "setting": case.args[3 + n] if case.args[0] == "proof" else None, "reference_sha256": sha256(p).hexdigest(), "candidate_sha256": sha256(q).hexdigest(), "difference": d})
                if d:
                    sizes = ", ".join(f"{k}: {v}" for k, v in list(d["histogram"].items())[:8])
                    say("pixels", (f"picture {n} ({case.args[3 + n]}): " if case.args[0] == "proof" else "") + f"first at x {d['x']}, y {d['y']}, {d['channel']} ({d['candidate']}, not {d['reference']}); "
                        f"{d['mismatches']} of {len(p)} values ({d['share']:.3%}), largest error {d['largest_error']}; by size {{{sizes}{', ...' if len(d['histogram']) > 8 else ''}}}")
    if b["left_behind"] and not a["left_behind"]:
        say("files", f"working files were left: {', '.join(b['left_behind'][:3])}")
    return wrong, images


# ---- the machine

def ask(*command):
    try:
        return subprocess.run(command, capture_output=True, text=True, timeout=20).stdout.strip()
    except (OSError, subprocess.TimeoutExpired):
        return ""


def machine(reference):
    gpu = ask("nvidia-smi", "--query-gpu=name,driver_version", "--format=csv,noheader")
    if not gpu:
        ids = {(p / "vendor").read_text().strip() + ":" + (p / "device").read_text().strip() for p in Path("/sys/class/drm").glob("card?/device") if (p / "vendor").exists()}
        gpu = ", ".join(sorted(ids)) or "none"
    model = next((line.split(":", 1)[1].strip() for line in Path("/proc/cpuinfo").read_text().splitlines() if line.startswith("model name")), platform.machine())
    libraries = sorted(str(Path(m[1]).resolve()) for m in re.finditer(r"=> (/\S+)", ask("ldd", str(reference))))
    names = ("VK_", "__NV", "__GL", "MESA_", "LD_", "LC_", "OMP_", "GOMP_", "GLIBC_", "MALLOC_")
    return {"gpu_and_driver": gpu, "processor": model, "kernel": platform.release(), "libraries": {p: file_sha(p)[:16] for p in libraries},
            "environment": {k: v for k, v in sorted(os.environ.items()) if k.startswith(names) or k == "LANG"}}


def file_sha(path):
    with open(path, "rb") as f:
        return file_digest(f, "sha256").hexdigest()


# ---- the suite

class Suite:
    def __init__(self, options, reference, candidate, inputs, folder):
        self.options, self.reference, self.candidate, self.inputs, self.folder = options, reference, candidate, inputs, folder
        self.machine = machine(reference.path)
        self.count, self.lock, self.copies = 0, threading.Lock(), {}

    def once(self, program, case, size=None):
        """One run, and a second one if the first did not get the card; that is recorded."""
        source = self.source(case)
        limit = self.options.timeout or (1800 if case.private or "processor" in case.groups else 300)
        first = None
        for _ in range(2):
            with self.lock:
                self.count += 1
                folder = self.folder / f"run{self.count}"
            r, data = run(program, case, source, folder, limit, size)
            if r["trouble"] != "device":
                break
            first = first or r
        if first:
            r["retried_after"] = {k: first.get(k) for k in ("exit", "stderr", "backend", "seconds")}
        return r, data

    def source(self, case):
        if not case.input:
            return self.folder / "none"
        if not case.copy:
            return self.inputs[case.input][0]
        with self.lock:
            made = self.copies.setdefault(case.input, threading.Lock())
        with made:                                              # both programs get the copy the reference makes
            path = self.folder / f"small-{case.input}.dng"
            if not path.exists():
                folder = self.folder / f"copy-{case.input}"
                r, data = run(self.reference, small(case.input), self.inputs[case.input][0], folder, 600)
                if r["exit"]:
                    raise RuntimeError(f"the reference cannot make a small copy of {case.input}: {r['stderr']}")
                path.write_bytes(data)
                path.chmod(0o444)
        return path

    def expected(self, case, fresh):
        """The reference's run, from the cache if it may be. Returns record, bytes or None if only the hash is known, and whether it was cached."""
        keep = not fresh and not self.options.no_cache and not case.expect and case.input
        if keep:
            what = [FORMAT, self.reference.sha, self.inputs[case.input][1], case.args, case.copy, self.machine]
            key = CACHE / sha256(json.dumps(what, sort_keys=True).encode()).hexdigest()
            try:
                r = json.loads(key.with_suffix(".json").read_text())
                r["size"] = tuple(r["size"]) if r.get("size") else None
                data = None if case.private else key.with_suffix(".out").read_bytes()
                if data is None or sha256(data).hexdigest() == r["output_sha256"]:
                    return r, data, True
            except (OSError, ValueError):
                pass
        r, data = self.once(self.reference, case)
        if keep and not r["trouble"] and r["exit"] == 0 and data is not None and not r.get("retried_after"):
            CACHE.mkdir(parents=True, exist_ok=True)
            for suffix, content in ((".out", data), (".json", json.dumps(r).encode())):
                if suffix == ".out" and case.private:
                    continue
                part = key.with_name(f"{key.name}{suffix}.{os.getpid()}")
                part.write_bytes(content)
                part.replace(key.with_suffix(suffix))
        return r, data, False

    def examine(self, case):
        try:
            return self.compare(case)
        except Exception as e:                                  # a case that cannot run is reported; the others go on
            return {"name": case.name, "groups": case.groups, "status": "reference" if isinstance(e, RuntimeError) else "runner", "problems": [f"{type(e).__name__}: {e}"], "pictures": []}

    def compare(self, case):
        times = self.options.repeat
        a, pa, cached = self.expected(case, times > 1)
        record = {"name": case.name, "groups": case.groups, "args": case.args, "input": None, "reference": a, "reference_cached": cached}
        if case.input:
            path, digest = self.inputs[case.input][:2]
            record["input"] = {"name": path.name, "sha256": digest, "small_copy_sha256": file_sha(self.source(case)) if case.copy else None}

        def result(status, wrong, images=()):
            return record | {"status": status, "problems": [f"{kind}: {text}" for kind, text in wrong], "pictures": images}
        if case.pinned:
            record["pinned"] = a["output_sha256"] == case.pinned
        sane = a["trouble"] or a["exit"] != case.expect or not case.expect and isinstance(a.get("progress"), list) and a["progress"]
        if sane or case.images and not case.expect and a["output_bytes"] != 3 * a["size"][0] * a["size"][1] * case.images:
            return result("device" if a["trouble"] == "device" else "reference", [("reference", f"exit code {a['exit']} where {case.expect} is due; {a['trouble'] or a.get('progress') or ''} {a['stderr'][-200:]}")])

        runs = record["candidate_runs"] = []
        verdicts = []
        for n in range(times):
            if n:                                               # the reference must agree with itself, too
                again, data = self.once(self.reference, case)
                record.setdefault("reference_repeats", []).append(again)
                wrong, images = judge(case, a, again, pa, data)
                if wrong:
                    return result("unstable", [("unstable", f"the reference does not agree with itself, run {n + 1}: {wrong[0][0]}: {wrong[0][1]}")], images)
            b, pb = self.once(self.candidate, case, a.get("size"))
            if pa is None and a["output_bytes"] is not None and a["output_sha256"] != b["output_sha256"]:
                a, pa, cached = self.expected(case, True)       # only the hash of a private photo was kept
                record |= {"reference": a, "reference_cached": cached}
            runs.append(b)
            verdicts.append(judge(case, a, b, pa, pb))
            if verdicts[-1][0]:
                self.keep(case, pa, pb, a)
        wrong, images = next((v for v in verdicts if v[0]), ([], []))
        if wrong and wrong[0][0] == "pixels" and times == 1 and not case.private and not case.stop and self.doubt():
            b, pb = self.once(self.candidate, case, a.get("size"))             # the same again, or another picture each time?
            record["second_look"] = {"same_as_first": b["output_sha256"] == runs[0]["output_sha256"], "same_as_reference": b["output_sha256"] == a["output_sha256"]}
            if b["output_sha256"] != runs[0]["output_sha256"]:
                return result("unstable", [("unstable", "a second run of the candidate gave another picture" + (", equal to the reference" if record["second_look"]["same_as_reference"] else "")), *wrong], images)
        elif wrong and len({b["output_sha256"] for b in runs}) > 1:
            return result("unstable", [("unstable", f"{sum(bool(v[0]) for v in verdicts)} of {times} runs differ from the reference, and not all in the same way"), *wrong], images)
        if wrong and wrong[0][0] == "pixels" and runs[0].get("backend") == "not stated":
            wrong.append(("note", "the candidate prints no line starting with `card:`, so this may be its processor path instead of a wrong pixel"))
        return result(wrong[0][0] if wrong else "pass", wrong, images)

    def doubt(self):
        with self.lock:                                         # a second look is worth it for the first few only
            self.doubts = getattr(self, "doubts", 0) + 1
            return self.doubts <= 5

    def keep(self, case, pa, pb, a):
        if not self.options.keep:
            return
        self.options.keep.mkdir(parents=True, exist_ok=True)
        head = f"P6 {a['size'][0]} {a['size'][1] * case.images} 255\n".encode() if case.images and a.get("size") else b""
        for who, data in (("reference", pa), ("candidate", pb)):
            if data is not None:                                # a PPM is a line of text and then the pixels as they are
                (self.options.keep / f"{case.name.replace('/', '_')}.{who}{'.ppm' if head else '.bin'}").write_bytes(head + data)


def choose(options, raws):
    every = cases()
    if options.only:
        every += [c for name in raws for c in private(name)]
        chosen = [c for c in every if any(p in c.groups or fnmatch(c.name, p) for p in options.only)]
    elif options.quick:
        chosen = [c for c in every if "quick" in c.groups]
    elif raws:
        chosen = []
    else:
        chosen = [c for c in every if options.slow or "slow" not in c.groups]
    return chosen if options.only else chosen + [c for name in raws for c in private(name)]


def options(argv):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("reference", nargs="?", type=Path, help="the shipped density-engine of v0.1.1")
    p.add_argument("candidate", nargs="?", type=Path)
    p.add_argument("--only", action="append", metavar="PATTERN", help="cases by name ('develop/grey/*') or group (quick, develop, proof, small, behaviour, stop, full, raw-made, processor, slow, repeat, raw); repeatable")
    p.add_argument("--quick", action="store_true", help="a sample in about half a minute")
    p.add_argument("--slow", action="store_true", help="also whole pictures on the processor, minutes each")
    p.add_argument("--raw", action="append", type=Path, default=[], metavar="FILE", help="a private RAW, read where it is: small copy, proofs and three films. Alone it replaces the synthetic cases")
    p.add_argument("--repeat", type=int, default=1, metavar="N", help="run both programs N times on each case, never from the cache")
    p.add_argument("--jobs", type=int, default=1, metavar="N", help="cases at the same time")
    p.add_argument("--json", type=Path, metavar="OUT", help="the whole record")
    p.add_argument("--keep", type=Path, metavar="DIR", help="pixels of both programs where they differ, as PPM")
    p.add_argument("--no-cache", action="store_true", help="run the reference even if its result is known")
    p.add_argument("--timeout", type=float, metavar="S", help="for one run; 300, and 1800 for private RAWs and the processor")
    p.add_argument("--work", type=Path, metavar="DIR", help="for temporary files, on a disk rather than in memory; default ~/.cache/density-compare")
    p.add_argument("--list", action="store_true", help="the cases that would run")
    o = p.parse_args(argv)
    if not o.list and not (o.reference and o.candidate):
        p.error("name the reference and the candidate")
    if o.repeat < 1 or o.jobs < 1:
        p.error("--repeat and --jobs take 1 or more")
    return p, o


def main(argv=None):
    parser, o = options(argv)
    raws = {}
    for path in o.raw:
        if not path.is_file():
            parser.error(f"no such file: {path}")
        name = path.stem if path.stem not in fixtures.ALL and path.stem not in raws else f"{path.stem}-{len(raws)}"
        raws[name] = path.resolve()
    chosen = choose(o, raws)
    if not chosen:
        parser.error("no such cases; --list names them")
    if o.list:
        for c in chosen:
            print(f"{c.name:45} {' '.join(c.groups)}")
        return 0
    try:
        programs = [Program(role, path.resolve(strict=True), file_sha(path)) for role, path in (("reference", o.reference), ("candidate", o.candidate))]
    except OSError as e:
        parser.error(str(e))
    if programs[0].sha != verify.ENGINE:
        parser.error(f"{o.reference} is not the reference of v0.1.1: its SHA-256 is {programs[0].sha}, not {verify.ENGINE}")

    base = o.work or Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "density-compare"
    base.mkdir(parents=True, exist_ok=True)
    begun, started = time.monotonic(), time.strftime("%Y-%m-%dT%H:%M:%S%z")
    with tempfile.TemporaryDirectory(dir=base) as folder:
        folder = Path(folder).resolve()
        inputs = fixtures.write(folder / "inputs", sorted({c.input for c in chosen if c.input and c.input not in raws}))
        inputs |= {name: (path, file_sha(path)) for name, path in raws.items()}
        suite = Suite(o, *programs, inputs, folder)
        print(f"{len(chosen)} cases on {suite.machine['gpu_and_driver']}", flush=True)
        results = []
        with ThreadPoolExecutor(o.jobs) as pool:
            for r in pool.map(suite.examine, chosen):
                results.append(r)
                last = (r.get("candidate_runs") or [{}])[-1]
                took = f"{r['reference']['seconds']:7.2f} s{' (kept)' if r['reference_cached'] else '       '} {last.get('seconds', 0):7.2f} s  {last.get('backend', '')}" if "reference" in r else ""
                print(f"{'ok' if r['status'] == 'pass' else r['status'].upper():11} {r['name']:42} {took}".rstrip(), flush=True)
                for text in r["problems"]:
                    print(f"            {text}", flush=True)
                for who, x in [("reference", r.get("reference") or {})] + [("candidate", x) for x in r.get("candidate_runs", [])]:
                    if x.get("retried_after"):
                        print(f"            note: the {who} did not get the graphics card at first and was run again", flush=True)
        changed = [name for name, (path, digest) in inputs.items() if file_sha(path) != digest]
    tally = Counter(r["status"] for r in results)
    record = {"format": FORMAT, "started": started, "seconds": round(time.monotonic() - begun, 1), "machine": suite.machine,
              "reference": {"path": str(programs[0].path), "sha256": programs[0].sha}, "candidate": {"path": str(programs[1].path), "sha256": programs[1].sha},
              "options": {"repeat": o.repeat, "jobs": o.jobs, "cache": not o.no_cache and o.repeat == 1}, "inputs_changed": changed, "summary": tally, "cases": results}
    if o.json:
        o.json.parent.mkdir(parents=True, exist_ok=True)
        o.json.write_text(json.dumps(record, indent=1) + "\n")
    if any(r.get("pinned") is False for r in results):
        print("WARNING: the reference's own pictures are not those in reference/verify.py: another card, driver or library than on 25 December 2026.")
    if changed:
        print(f"FAILED: inputs were changed during the run: {', '.join(changed)}")
    print(f"{', '.join(f'{n} {k}' for k, n in tally.most_common())}; {record['seconds']:.0f} s")
    return 0 if set(tally) == {"pass"} and not changed else 1


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))
    sys.exit(main())
