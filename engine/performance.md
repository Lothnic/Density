# Where the time goes, and what to do about it

Log of 2026-12-26. "Before" is version 0.2.0. Numbers marked *estimate* were not measured.

Measured on an RTX 4060 Laptop with a Ryzen 7 7840HS. Photo: 24 MP raw file (CR3). The copy of the engine with timers in it gave
the same pictures to the byte.

## After: everything below that is marked as built, together

24 MP photo, middle of 3 runs in turns, on battery, where this card is slower (0.2.0 takes 5.5 s for Neon on the mains):

| Seconds, whole program | Neon | Helium | Silver | First rows, Neon |
|---|---|---|---|---|
| 0.2.0 | 7.6 | 7.7 | 7.4 | 2.5 |
| Now, every crystal: the same bytes | 3.4 | 3.6 | 2.3 | .7 |
| Now, `fast` | 1.9 | 2.0 | 1.2 | .6 |
| Now, `statistics` | .8 | .9 | .7 | .6 |

Main memory went from 1240 to 710 MB. Of the 3.4 s with every crystal, 2.6 are waiting for the card. In the app three Neon photos in a row take 12.1 s, or 5.4 s with
statistics, saving included.

## Before

Pressing Develop takes 6.7 s for Neon. The engine runs for 5.6 to 5.9 s of that; the app adds about 1 s (saving the
negative, the look, the picture on screen).

| Step, seconds | Neon | Helium | Silver |
|---|---|---|---|
| Crystals, on the card | 2.51 | 2.56 | 1.40 |
| Card waiting between batches | .56 | .59 | .55 |
| Spreading the light, everything | .97 | .96 | .68 |
| - of it on the card | .40 | .39 | .22 |
| - halving and enlarging, on the processor | .37 | .36 | .26 |
| Scan, on the card | .29 | .30 | .27 |
| Light through the layers, clearing | .21 | .21 | .10 |
| Opening the raw file | .53 | .53 | .53 |
| Wrapping it for the engine, checking it | .21 | .21 | .21 |
| Starting the card and the shaders | .22 to .38 | | |
| Tone and writing, band by band | .43 | .38 | .31 |
| Reading that back, converting again | .41 | .42 | .39 |
| Writing the whole result again | .06 | .06 | .06 |

The steps overlap, so the columns do not add up to the total. Each photo is 1,520 batches of crystals.

For comparison: v0.1.1 took 9.1 / 10.2 / 7.5 s in the engine benchmark where 0.2.0 took 6.5 / 5.9 / 4.4 s. Density's own Helium
(`core/film`), with every crystal: 27.8 s.

## Tried in a scratch copy

Crystal step only, for a 24 MP and a 16 MP photo.

| Change | 24 MP | 16 MP | Picture |
|---|---|---|---|
| None | 2.51 s | 1.98 s | |
| Do not draw the dye clouds at all | 1.99 s | 1.76 s | useless; shows that making the crystals is the cost, not drawing them |
| Skip crystals that cannot develop | 2.31 s | 1.79 s | same bytes |
| Simpler random numbers (32-bit PCG, both halves of each Gaussian pair, one draw for the photon count) | 1.58 s | 1.12 s | same kind of grain, other crystals |
| Six batches ahead instead of two | no clear gain; later .35 s in the whole engine | | same bytes |

## What to change, best first

1. **Grain by statistics.** *Built.* Do not make each crystal; add noise with the strength and texture the crystals would give. Density's
   own films already have this (`renderStatistical`, `docs/crystal.md`): 4.7 s against 26 s, strength within a few percent.
2. **Start early.** Opening the raw file and spreading the light do not depend on the exposure. Do them while the film is
   being chosen and keep them for the next exposure. Hides about 2 s. *Built, without the light: `density-engine ready` opens the photo and starts the card.
   The first rows then come .3 s after pressing Develop. The light takes only .25 s now and would hold 384 MB on the card while nobody has asked for it.*
3. **Simpler random numbers.** 37 to 43% off the crystal step, see above. The grain is no longer the grain of v0.1.1. *Built as `fast`, which makes only the crystals that develop.*
4. **Convert the tone once**, on its own thread. Now it is converted, written, read back and converted again. *Built.*
5. **Leave the light on the card** while it is spread. Now it is copied back and forth up to ten times. *Built.*
6. **Keep the engine running** between photos. Saves starting the card and the shaders. *Built another way: while one photo develops, the next one's `ready` starts.*
7. **Skip crystals that cannot develop.** 8 to 10%, same bytes. *Built, together with a plane of memory for each dye: 28% off the card's time for Neon.*

8. **JPEGs by a shorter way, saving beside the work.** *Built*, see below.

| Together, *estimate* | Time | Against now |
|---|---|---|
| Only what keeps the same bytes | about 4.5 s | 1.5 x |
| and simpler random numbers | about 3.5 s | 2 x |
| and grain by statistics | about 2 s | 3 to 4 x |
| and starting early, engine kept running | under 1 s after pressing Develop | 7 to 10 x |

So 10 x is possible as waiting time. It is not possible while every crystal is made.

## Built: the light stays on the card

24 MP photo on the mains, middle of 3 runs, only this change:

| | Neon | Helium | Silver |
|---|---|---|---|
| Spreading the light, seconds | .99 to .23 | 1.06 to .30 | .72 to .20 |
| Main memory, MB | 1274 to 637 | 1242 to 758 | 1243 to 633 |

Same bytes: the light itself, all three films, made scenes from 1 x 1 to 52 MP and the photo, on the RTX 4060 and on the Radeon 780M of the same PC.

- The scene goes to the card once. Halving, sums, enlarging and exposure happen there, and the crystals read the light where it lies. Only the blue
  light comes back, for Helium's glow.
- Most of the gain on the card is in the weighted sum: each lane does 16 pixels side by side, so the next tap needs one new pixel and not 16.
  .25 s became .08 s for the 889 taps at full size. Eight pixels at a time without this reuse were slower than one (.42 s).
- All enlarged copies are added in one step. One step each took .08 s, together .007 s.
- It takes 960 MB on the card for 24 MP, 2.1 GB for 52 MP, and 384 or 832 MB from then on. If that is not free, the light is made in blocks as before.
- Vulkan does not promise the processor's rounding. The renderer lets the card work on a small picture first and compares (2 ms).

## Built: JPEGs, saving, early start with little memory

In the app, `fast`, 3 s after its strip of proofs came up, on the mains while other programs kept the PC busy. Seconds after pressing Develop, old and new in turns:

| | First rows | Last row | Done |
|---|---|---|---|
| JPEG, 23 MP, before | 4.8 to 5.6 | 6.5 to 7.5 | 7.6 to 8.9 |
| JPEG, 23 MP, now | .3 | 1.7 to 2.3 | 1.9 to 2.5 |
| The same, pressed at once: before / now | 5.0 / 2.6 | 7.1 / 4.2 | 8.4 / 5.0 |
| CR3, 24 MP, before | .7 | 2.4 | 3.5 |
| CR3, 24 MP, now | .7 | 1.6 | 1.9 |

One or two runs each, so take them as sizes, not as exact values. On a quieter PC with 2.8 GB free: JPEG 5.1 s before; CR3 1.9 to 2.2 s before, 1.3 now, first rows
after .3 s both times. For the table memory was shorter, and the CR3 had no use of the early start.

- A JPEG's light went to the engine as floats on the disk, 270 MB for 23 MP. The engine keeps one 16-bit number of each pixel, so the app now writes just those
  ("LIGHT2", 45 MB). Same picture to the byte. It can be done early too, while the film is being chosen.
- The negative is packed while its rows arrive, and the whole picture is no longer held in memory. Same file to the byte.
- What took longest was the disk confirming the negative: .7 s for 63 MB on a disk that is 98% full. The film now counts as done before that, and a mark beside the
  negative (`ID.fresh`) says so. If the power goes in that second, the room finds the mark when it opens, checks the whole file, and turns a damaged one back
  into film that isn't developed. It gives the same picture again.
- The early start needed 2 GB of free memory and so hardly ever happened on this PC. Now 1.3 GB are enough for 24 MP, and with 600 MB the card and the opened file still wait.

## Grain by statistics

Built: `DENSITY_ENGINE_GRAIN=statistics`, [statistics.cpp](native/statistics.cpp). Measured against every crystal on the test picture, three
films at -2, 0 and +2 stops, on patches of even light:

| Worst patch of all, | 1.5 MP | 6 MP | 24 MP |
|---|---|---|---|
| mean, of 255 | .38 | .52 | .41 |
| grain strength, where the mean is 1 or more | 6% | 7% | 5% (10% at a mean of 1.0) |
| the same, mean 0.1 to 1 | 8% | 17% | 11% |
| texture | .04 | .04 | .03 (.05 at a mean of 1.1) |

| Neon / Helium / Silver, 24 MP night photo | Every crystal | Statistics |
|---|---|---|
| Crystals and scan, tone and rows included | 3.64 / 3.46 / 2.19 s | .83 / .84 / .74 s |
| Waiting for the card in it | 2.76 / 2.80 / 1.49 s | .25 / .25 / .08 s |
| Whole, others compiling meanwhile | 6.8 / 7.4 / 5.9 s | 5.1 / 6.0 / 3.9 s |

Without a card, on eight threads, the grain step takes .9 s for 6 MP. The sizes, speeds, clouds and fog of `film_data.cpp` are all it is made from.

Two seeds of the exact grain differ by .33, 3% and .04 in the same table at 1.5 MP, so there the remainder is chance. In a photo at full size, and with its
shadows brightened four times, a person sees other grain, not another kind of grain. What is left: in the deepest shadows, where most
pixels have no crystal, specks are single pixels a little more often than they should be.

## Fewer crystals: tried, left out

The number of crystals follows the **area of the film**, not the size of the picture: 12.3 per um2, 10.6 billion in a 36 x 24 mm frame. The
idea was a quarter or a sixteenth of them, each with more dye, and each pixel pulled towards the density expected for its light:

    density = expected + (made - expected) x (strength of all crystals / strength of the few)

Both expected densities and strengths came from the statistics, which is kinder than a plain 1 / sqrt(k): bigger clouds hide each other more.
Neon, test picture of 6 MP, 0 stops:

| | Quarter | Sixteenth | Statistics |
|---|---|---|---|
| Mean, worst patch | -.46 | -.92 | +.29 |
| Grain strength, grey -2 and brighter | 97 to 109% | 90 to 112% | 98 to 101% |
| Grain strength, grey -3 (values 0.2 / 1.6 / 11) | 170 / 122 / 103% | 219 / 139 / 106% | 100 / 95 / 99% |
| Crystals and scan, 24 MP | 2.15 s | 1.57 s | .82 s, every crystal 4.34 s |

Few big crystals make seldom, strong specks, and pulling them in does not make them more frequent: the fewer, the less they look like
the film's. At 24 MP it is worse: a sixteenth moves dark greys by
up to -2.4 of 255 and gives them up to 140% of the grain. The statistics know that skew, are closer in the shadows and as good elsewhere, are faster, and need no card. So there are two levels: every crystal, or none.

## How fast is this device

`density-engine pace` makes crystals for a quarter of a second and prints an estimate for a frame of 36 x 24 mm. It takes .44 s with starting the card.
It said 3.7 s; that step took 3.6 s of waiting for the card for the test picture of 24 MP and 2.8 s for a night photo. The light matters more than one would think:
a batch in the dark takes 1.7 ms, in middle grey 3.9 ms, in bright light 9.5 ms, because crystals that develop have to be drawn.
The app does not use it yet.

Rules to keep:

- Write the level into the negative. Otherwise the same negative looks different when it is opened on another computer.
- Let people choose all crystals anyway, for the final picture.
- Grain strength belongs to the film, not to the device. If a level changes how strong it looks, the level is wrong.

## Idea: Density in the browser (WebGPU)

One film, to try before installing. Nothing to install, and the photo never leaves the computer.

**Film: Density's own Helium** (`core/film`, `gold` in the code), not one of the three films of `engine/native`. A web page sends its
numbers to every visitor, and those three films use numbers read out of another developer's app
([PROVENANCE.md](native/PROVENANCE.md)). They must not go on a public page. Own Helium's numbers come from data sheets, patents and
own estimates (`docs/gold.md`). The names: Neon is the film with the red glow, Helium 640T the one with
the blue glow. Own Helium is a third, a daylight film.

**Grain: statistics**. `crystal.comp` cannot be moved as it is: it needs 64-bit
integers, doubles and 64-bit atomics, and the shading language of WebGPU has none of them. The statistical grain needs one
random number set per pixel.

**Limits**

- One buffer binding is 128 MiB unless the page asks for more and the device agrees. The light of a 24 MP photo is 384 MB,
  so work in tiles or stop at about 8 MP (128 MB).
- 16 KiB of shared memory per workgroup by default.
- Browsers, as of May 2026: Chrome and Edge on Windows and macOS, on Android 12 with Qualcomm or ARM; Safari 26; Firefox on Windows
  and on macOS with Apple chips. Linux only in part: Chrome with newer Intel and with NVIDIA on Wayland, Firefox not yet.
  ([web.dev](https://web.dev/blog/webgpu-supported-major-browsers), [status page](https://github.com/gpuweb/gpuweb/wiki/Implementation-Status),
  [limits](https://developer.mozilla.org/en-US/docs/Web/API/GPUSupportedLimits))

**First version:** open a JPEG, own Helium, exposure, develop, save a JPEG. At most 8 MP. No raw files, no rolls, no rooms.

**Before it is public:** the page's code can be read by anyone, so it goes in its own repository without `engine/`.
