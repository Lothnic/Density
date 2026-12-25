"""Does the comparison notice what it should? Wraps the reference in small scripts that each spoil one thing.

    python3 engine/compare/test_compare.py REFERENCE
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import compare
import fixtures

REFERENCE = None                                                # set from the command line

# The start of every wrapper: runs the reference with the same arguments and has its lines and its output at hand.
WRAPPER = '''#!{python}
import os, signal, subprocess, sys
from pathlib import Path
args = sys.argv[1:]
word = args[0] if args else ""
r = subprocess.run([{reference!r}, *args], stdout=subprocess.PIPE, text=True)
lines = r.stdout.splitlines()
out = Path(args[-1] if word == "develop" else args[2]) if word in ("develop", "proof", "small") and len(args) > 2 else None
def spoil(at):
    data = bytearray(out.read_bytes())
    data[at] ^= 1
    out.write_bytes(data)
{change}
print(*(line + "\\n" for line in lines), sep="", end="", flush=True)
sys.exit(r.returncode)
'''


class Compare(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)

    def judge(self, change, *only, options=(), whole=None, env={}):
        """The results by name with a candidate that behaves like the reference but for `change`."""
        if change is None:
            path = REFERENCE
        else:
            path = self.folder / "candidate"
            path.write_text(whole or WRAPPER.format(python=sys.executable, reference=str(REFERENCE), change=change))
            path.chmod(0o755)
        record = self.folder / "record.json"
        args = [sys.executable, compare.__file__, str(REFERENCE), str(path), "--json", str(record), *options]
        for pattern in only:
            args += ["--only", pattern]
        done = subprocess.run(args, capture_output=True, text=True, timeout=600, env=os.environ | env)
        self.assertIn(done.returncode, (0, 1), done.stdout + done.stderr)
        self.record = json.loads(record.read_text())
        results = {r["name"]: r for r in self.record["cases"]}
        self.assertEqual(done.returncode, 0 if all(r["status"] == "pass" for r in results.values()) else 1)
        return results

    def one(self, *args, **more):
        results = self.judge(*args, **more)
        self.assertEqual(len(results), 1)
        return next(iter(results.values()))

    def test_reference_against_itself(self):
        results = self.judge(None, "develop/grey/*/0/42", "proof/steps", "small/rggb", "films", "behaviour/develop-junk", "stop/at-once", options=["--no-cache"])
        self.assertEqual({r["status"] for r in results.values()}, {"pass"}, results)
        self.assertEqual(len(results), 8)
        for r in results.values():
            self.assertFalse(r["reference_cached"])
        grey = results["develop/grey/neon/0/42"]["candidate_runs"][0]
        self.assertEqual((grey["size"], grey["rows"], grey["progress"], grey["backend"]), ([800, 33], 33, "complete", "card"))

    def test_wrapper_alone_changes_nothing(self):
        results = self.judge("", "develop/grey/silver/0/42", "proof/steps", "small/rggb", "behaviour/develop-stops-over")
        self.assertEqual({r["status"] for r in results.values()}, {"pass"}, results)

    def test_one_byte_of_a_picture(self):
        at = (17 * 800 + 123) * 3 + 2                           # x 123, y 17, blue
        r = self.one(f"spoil({at})", "develop/grey/silver/0/42", options=["--keep", str(self.folder / "keep")])
        self.assertEqual(r["status"], "pixels")
        d = r["pictures"][0]["difference"]
        self.assertEqual((d["x"], d["y"], d["channel"], d["mismatches"], d["largest_error"], d["histogram"]), (123, 17, "B", 1, 1, {"1": 1}))
        self.assertEqual(r["second_look"], {"same_as_first": True, "same_as_reference": False})
        kept = [(self.folder / f"keep/develop_grey_silver_0_42.{who}.ppm").read_bytes() for who in ("reference", "candidate")]
        self.assertEqual([k for k, (a, b) in enumerate(zip(*kept)) if a != b], [len(b"P6 800 33 255\n") + at])

    def test_one_byte_of_the_fifth_proof(self):
        r = self.one("spoil(4 * 640 * 27 * 3 + (9 * 640 + 600) * 3)", "proof/steps")
        self.assertEqual(r["status"], "pixels")
        self.assertEqual([p["picture"] for p in r["pictures"] if p["difference"]], [4])
        self.assertEqual(len(r["pictures"]), 9)
        d = r["pictures"][4]["difference"]
        self.assertEqual((d["x"], d["y"], d["channel"], d["mismatches"]), (600, 9, "R", 1))

    def test_one_byte_of_a_small_copy(self):
        r = self.one("spoil(5000)", "small/rggb")
        self.assertEqual(r["status"], "output")
        self.assertIn("byte 5000", r["problems"][0])

    def test_another_picture_each_time(self):
        r = self.one("spoil(7)", "develop/grey/silver/0/42", options=["--repeat", "2"])
        self.assertEqual(r["status"], "pixels")
        r = self.one(f"mark = Path({str(self.folder / 'mark')!r})\nif mark.exists(): spoil(7)\nmark.touch()", "develop/grey/silver/0/42", options=["--repeat", "3"])
        self.assertEqual(r["status"], "unstable")
        self.assertEqual((len(r["candidate_runs"]), len(r["reference_repeats"]), r["reference_cached"]), (3, 2, False))

    def test_skipped_and_repeated_rows(self):
        r = self.one("del lines[2]", "develop/grey/silver/0/42")
        self.assertEqual(r["status"], "progress")
        self.assertIn("skipped", r["problems"][0])
        r = self.one("lines.insert(2, lines[1])", "develop/grey/silver/0/42")
        self.assertEqual(r["status"], "progress")
        self.assertIn("again", r["problems"][0])
        r = self.one("lines.pop()", "develop/grey/silver/0/42")
        self.assertEqual(r["status"], "progress")
        self.assertIn("never announced", r["problems"][0])

    def test_wrong_dimensions(self):
        results = self.judge("lines[0] = 'size 33 800' if word == 'develop' else 'size 27 640'", "develop/grey/silver/0/42", "proof/steps")
        self.assertEqual({r["status"] for r in results.values()}, {"dimensions"}, results)

    def test_picture_cut_short(self):
        r = self.one("out.write_bytes(out.read_bytes()[:-3])", "develop/grey/silver/0/42")
        self.assertEqual(r["status"], "output")

    def test_crash_and_wrong_exit_code(self):
        r = self.one("os.kill(os.getpid(), signal.SIGSEGV)", "develop/grey/silver/0/42")
        self.assertEqual(r["status"], "crash")
        self.assertIn("SIGSEGV", r["problems"][0])
        r = self.one("r.returncode = 1", "behaviour/develop-junk")
        self.assertEqual(r["status"], "exit")
        r = self.one("lines[0] = lines[0].replace('Neon', 'neon')", "films")
        self.assertEqual(r["status"], "message")
        r = self.one("lines.append('hello')", "behaviour/develop-stops-over")
        self.assertEqual(r["status"], "message")

    def test_hang(self):
        r = self.one("import time; time.sleep(60)", "develop/grey/silver/0/42", options=["--timeout", "4"])
        self.assertEqual(r["status"], "timeout")

    def test_no_graphics_card(self):
        # The reference then uses the processor without a word on stdout, and its pixels are not the card's.
        blind = f"#!/bin/sh\nVK_DRIVER_FILES=/dev/null VK_ICD_FILENAMES=/dev/null exec '{REFERENCE}' \"$@\"\n"
        r = self.one("", "develop/edges/silver/0/42", whole=blind)
        self.assertEqual(r["candidate_runs"][0]["backend"], "not stated")
        self.assertEqual(r["status"], "pixels")
        self.assertIn("processor", r["problems"][-1])
        r = self.one("", "develop/grey/silver/0/42", whole="#!/bin/sh\necho 'card: none' >&2; echo 'VK_ERROR_INITIALIZATION_FAILED' >&2; exit 1\n")
        self.assertEqual(r["status"], "device")
        self.assertEqual(r["candidate_runs"][0]["retried_after"]["exit"], 1)

    def test_reference_without_a_card(self):
        r = self.one(None, "develop/portrait/silver/0/-1", env={"VK_DRIVER_FILES": "/dev/null", "VK_ICD_FILENAMES": "/dev/null"})
        self.assertEqual(r["status"], "device")
        self.assertIn("processor", r["reference"]["backend"] + r["reference"]["retried_after"]["backend"])

    def test_card_refused_once(self):
        mark = self.folder / "mark"
        r = self.one("", "develop/grey/silver/0/42", whole=f"#!/bin/sh\nif [ ! -e '{mark}' ]; then : > '{mark}'; echo VK_ERROR_DEVICE_LOST >&2; exit 1; fi\nexec '{REFERENCE}' \"$@\"\n")
        self.assertEqual(r["status"], "pass")
        self.assertEqual(r["candidate_runs"][0]["retried_after"]["stderr"].strip(), "VK_ERROR_DEVICE_LOST")

    def test_files_left_after_a_stop(self):
        # A shell in front that keeps the signal from the program's clean-up.
        whole = f"#!/bin/sh\nmkdir -p \"$XDG_CACHE_HOME/density-engine/job-left\"; : > \"$XDG_CACHE_HOME/density-engine/job-left/raw2.tmp\"\nexec '{REFERENCE}' \"$@\"\n"
        r = self.one("", "stop/at-once", whole=whole)
        self.assertEqual(r["status"], "files")

    def test_only_the_pinned_reference(self):
        other = self.folder / "other"
        other.write_bytes(REFERENCE.read_bytes() + b"\0")
        done = subprocess.run([sys.executable, compare.__file__, str(other), str(REFERENCE), "--quick"], capture_output=True, text=True)
        self.assertEqual(done.returncode, 2)
        self.assertIn("not the reference", done.stderr)


class Parts(unittest.TestCase):
    """What needs no renderer."""
    def test_difference(self):
        a = bytes(range(30)) * 4
        b = bytearray(a)
        b[100], b[101] = b[100] + 3, b[101] - 7
        d = compare.difference(a, bytes(b), 10)
        self.assertEqual((d["x"], d["y"], d["channel"], d["mismatches"], d["largest_error"], d["histogram"]), (3, 3, "G", 2, 7, {"3": 1, "7": 1}))
        self.assertIsNone(compare.difference(a, a, 10))

    def test_progress(self):
        self.assertEqual(compare.progress(["size 4 9", "rows 6 3", "rows 0 6"]), ((4, 9), 9, []))
        for lines in (["rows 0 9"], ["size 4 9", "rows 5 3"], ["size 4 9", "rows 6 3", "rows 6 3"], ["size 4 9", "rows 7 3"], ["size 4 9", "size 4 9"], ["size 4 9", "row 6 3"], []):
            self.assertTrue(compare.progress(lines)[2], lines)

    def test_fixtures_are_the_same_every_time(self):
        with tempfile.TemporaryDirectory() as folder:
            names = ["ramp", "noise", "rggb", "bggr", "junk"]
            one, two = (fixtures.write(Path(folder) / k, names) for k in "ab")
            self.assertEqual([one[n][1] for n in names], [two[n][1] for n in names])
            self.assertEqual(one["ramp"][1], compare.verify.RAMP)

    def test_case_names(self):
        names = [c.name for c in compare.cases()]
        self.assertEqual(len(names), len(set(names)))
        self.assertLessEqual({c.input for c in compare.cases()} - {""}, set(fixtures.ALL))


if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1].startswith("-"):
        sys.exit(__doc__)
    REFERENCE = Path(sys.argv.pop(1)).resolve(strict=True)
    unittest.main()
