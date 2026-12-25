# Comparing renderers

Runs the `density-engine` shipped in v0.1.1 (a local copy, not kept in this repository) and a candidate on the same inputs and compares the results byte by byte.
Python 3.11 or newer, standard library only. From the repository root:

```sh
ref=build/reference/v0.1.1/density-engine
python3 engine/compare/compare.py $ref CANDIDATE --quick                 # about half a minute once the reference is cached
python3 engine/compare/compare.py $ref CANDIDATE --json record.json --keep differences
python3 engine/compare/compare.py $ref CANDIDATE --only 'develop/grey/*' --only proof
python3 engine/compare/compare.py $ref CANDIDATE --only repeat --repeat 3 # never from the cache
python3 engine/compare/compare.py $ref CANDIDATE --raw ~/photo.CR3        # a private photo: small copy, proofs, three films
python3 engine/compare/test_compare.py $ref                              # does the comparison notice what it should?
python3 engine/compare/fixtures.py OUTDIR                                # only the inputs; --list says what each is for
```

`--list` names the cases, `--slow` adds whole pictures on the processor (minutes each), `--jobs N` runs cases side by side.
Exit code 0: all agree. 1: something differs or failed. 2: wrong use, or the first program is not the pinned reference.

Reference results are kept in `build/compare-cache` under a hash of the program, the input, the arguments, the graphics card, driver,
libraries and environment. Of a private photo only the hash of the result is kept. The photo is read where it is, and temporary files go to
`~/.cache/density-compare` until the run ends. The folder can be deleted at any time.

## What a result says

| Status | Meaning |
|---|---|
| pass | same exit code, size, output bytes and messages, and every row announced once, from the bottom up |
| pixels | first differing pixel and channel, number of differing values, largest error and a histogram; each proof on its own |
| dimensions, progress, output, message, exit, crash, timeout, stop, files | what the name says; `files` are working files left behind |
| device | no graphics card, also not at the second try. The driver refuses a program now and then, so one retry is made and recorded |
| unstable | a program did not give the same picture twice |
| reference, runner | the reference or this script did not do what the case expects: nothing is known about the candidate |

The reference changes to the processor without a word when the card fails, and the processor's pixels are not the card's. The runner sets
`DENSITY_ENGINE_PROFILE=1` and reads `card: N batches, ...` from stderr to notice. **A candidate should print the same line**
under that variable. Without it the runner can't tell a wrong pixel from a lost card, and says so.

How the rows are grouped in the progress lines is recorded but not compared, and neither is text on stderr after a success.

## What is covered

- All three films, exposure -4, -2, 0, 0.37 and 2, seeds 42, 7, 0, -1 and both ends of 32 bits. Not every combination: `--list` shows them.
- Light: ramp (pinned in `../reference/verify.py`), grey steps, saturated patches, single points, flat fields, edges at tile borders, noise around
  zero, odd and upright sizes, tiles from 1 to 96 pixels, and a range of header values.
- RAW: all four Bayer orders and orientations, one and two matrices, ISO, BaselineExposure up to +3, black levels, black deltas below zero, a radial vignette, both byte
  orders, matrices that need repair or are unusable, a RAW that is no DNG, and files that must be refused.
- Two whole frames, which are long enough for the reference's shader trials. Most cases are strips: the cost goes with the area of film.
- Wrong arguments, missing and full output places, and SIGTERM before the first rows, part way and on the processor.

## What agreement proves

That the two programs gave the same bytes for these inputs on this machine with this driver. It says nothing about other cards and drivers,
where the reference itself may give other pixels, nor about inputs that are not here: lossless-compressed RAWs, real lens and sensor
data and frames of 12 MP and more need `--raw`. That both agree also doesn't mean that the picture is right.
