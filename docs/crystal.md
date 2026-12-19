# Crystal engine

Status: **Experimental**. No real film has been measured against it; real-film checks wait for scans.
Code: `core/film/crystal.{h,cpp}` (CPU reference and full-frame statistical model), C API
`core/crystal_c.h` (`liblumencrystal`), fit tool `tools/crystal_fit.cpp`, tests `tests/test_crystal.cpp`,
`tests/test_crystal_consistency.cpp`, `tests/test_crystal_c.cpp`.

## Model

1. **Exposure.** The gold model (`core/film/gold.*`, port of 1.0 `gold_physics.py`) turns linear RGB
   into relative layer exposure `h` (31-band spectral basis, blackbody illuminant, layer sensitivities,
   lens transmission, normalised so an 18% grey gives `h = 10^-1.14`). `ev` and push speed scale it;
   halation adds the gold model's red-biased 80 um Gaussian re-exposure. Mono stocks see
   `h . (.3, .45, .25)` (1.0 `catalogue.PAN`). Exposure is bilinear between image-pixel centres.
2. **Emulsion volume.** Layers are slabs at heights above the base: colour stock red/cyan 0-3 um,
   green/magenta 4-7 um, blue/yellow 8-11 um; mono stock one 0-5 um layer.
3. **Crystals.** Each 1 um^3 cell holds Poisson(n) crystals, n = volume fraction / mean crystal volume.
   Each crystal has a uniform position in its cell, a lognormal equivalent circular diameter (clamped
   0.2-2 um), a shape class (cubic, or tabular with thickness = diameter / aspect) and a sensitivity class:
   one of the gold latent model's 16 classes, drawn with probability proportional to the class's dye
   mass for the layer, with relative sensitivity (class rate / middle rate)^exponent. Nothing is stored: cell (stock, seed, frame, layer, x, y, z) is hashed
   (splitmix64) and every crystal attribute is a counter on that key, so any region regenerates the
   same crystals.
4. **Latent image.** Expected absorbed photons = `h x photons x qe x projected area x relative sensitivity`;
   the count is Poisson-sampled (inversion below 30, normal above); four or more hits make a latent
   image (the gold model's threshold).
5. **Development.** `dev = gold::development(time, temp) x push density gain`. A latent crystal
   develops with probability `1 - exp(-3 dev)`, an unexposed one with `fog x dev`. Push also adds
   the gold speed gain to `ev` and the gold grain factor to the dye cloud size.
6. **Dye.** A developed crystal forms dye mass `yield x volume x dev` as a 3D Gaussian cloud with
   sigma `(cloud + growth x dev) x diameter` (um). Its integral through depth is a 2D Gaussian of the
   same mass, integrated exactly over each output pixel (erf), truncated at 3 sigma. Per-dye density is
   the sum (Beer-Lambert is linear in dye amount).
7. **Scan.** Dye densities go through the gold scanner (spectral dye absorption, orange mask, scanner
   bands, cross-talk inversion at grey, shoulder) to sRGB. Mono silver is neutral: its density is carried
   as the dye mix that the gold scanner renders grey at the grey exposure, then reduced to luma.

## Calibration (`calibrate`)

Expectations use a weighted quadrature grid over the population (64 diameter nodes over +-6 sigma x
shape class x sensitivity class), so they carry no sampling error. Per layer:

- `yield` makes full development equal `dmax` (colour: gold's maximum density per layer).
- The class exponent (`sensitivity`) is bisected so the density rise from `grey / sqrt(10)` to
  `grey x sqrt(10)` equals `gamma`; for each step `photons` is bisected so the expected density at grey
  equals `grey`. Colour targets come from `gold::latent`. With narrow sizes the exponent lands near 1,
  that is gold's own class spread.
- The grain record (below) is computed for nominal development.

## Fit to the gold stock (`tools/crystal_fit`)

`build/next/crystal_fit [target]` fits per layer the median diameter, size spread and silver halide
fraction, minimising (curve RMS / 0.01)^2 + (ln(granularity / target) / 0.05)^2 plus a weak pull towards
the starting values, by coordinate search. The curve error is the RMS difference between the expected
density and `gold::latent` at 17 log exposures from grey - 2 to grey + 2. Granularity is predicted from
the grain record (Selwyn: variance = power / aperture area) and corrected by the ratio to the simulated
`granularity()` averaged over four seeds; two rounds. It takes about ten minutes; paste the printed
values into `colourStock()`.

Granularity target: the cited data sheet (E-7022, Physical.md) gives only a Print Grain Index (44),
which it says cannot be compared with RMS granularity, and Physical.md documents no RMS value.
**The target 5 is a placeholder**: a typical diffuse RMS granularity of ISO 200 colour negative film
from the RMS era of data sheets, not a measurement of this stock. Replace it when a scan is measured.

What the targets determine: the curve fixes the size spread (wider sizes smear gold's classes and
lengthen the toe); granularity fixes roughly diameter^3 / fraction. The split between diameter and
fraction is left to the pull towards the start and the fraction bound (0.4), so the diameter is not
measured. The dye cloud size (`cloud`, `growth`) does not change the 48 um granularity or the mean
curve, so no target constrains it: it stays at 0.4 + 0.7 x development per um of diameter (sigma about
0.36 um for the fitted crystals). The tabular share stays 0.3, aspect 6.

| Layer | diameter um | spread | fraction | class exponent | curve RMS | granularity sim / predicted |
|---|---|---|---|---|---|---|
| red/cyan | 0.285 | 0.156 | 0.369 | 0.999 | 0.0051 | 5.02 / 5.10 |
| green/magenta | 0.285 | 0.165 | 0.346 | 0.996 | 0.0059 | 5.02 / 5.10 |
| blue/yellow | 0.285 | 0.145 | 0.365 | 0.992 | 0.0050 | 4.99 / 5.09 |

Simulated granularity is the mean of seeds 11-14. About 70 crystals per um^2 per layer.

## Full-frame statistical model (`renderStatistical`)

The crystal engine is too slow for full frames. Its grain is summarised per layer in a record stored in
the stock (`CrystalLayer::mean`, `power`, `sigma`, 181 log exposures from 1e-6 in steps of 0.05), computed
exactly from the population: developed crystals are a marked Poisson process, so the dye density has mean
`n E[P m]` and noise power spectrum `n E[P m^2 exp(-4 pi^2 sigma_c^2 f^2)]` (n crystals per um^2, P
development chance at that exposure, m dye mass, sigma_c the crystal's cloud). The record keeps the mean,
the power at zero frequency (48 um granularity = 1000 sqrt(power / (pi 24^2))) and one Gaussian `sigma`
with the same point variance as the mixture of cloud sizes. Other development settings recompute it.

The render uses the same exposure and scan. Each layer's density is the record's mean at the pixel's
exposure plus noise: every output pixel emits one Gaussian of the record's sigma at a hashed position
inside it, with normal amplitude of variance power / pixel area, integrated over pixels with erf like a
dye cloud. That is the crystal process with one cloud per pixel, so power at zero frequency, spectrum and
pixel variance match for any pixel size. Noise is hashed by global output pixel: regions agree exactly.

Record for the fitted stock (net density above fog / 48 um granularity / sigma um):

| log10 h | -3.5 | -3 | -2.5 | -2 | -1.5 | -1 | -0.5 | 0 | 0.5 |
|---|---|---|---|---|---|---|---|---|---|
| red | 0.00/0.4/0.36 | 0.01/0.7/0.38 | 0.10/1.8/0.38 | 0.35/3.1/0.37 | 0.65/4.1/0.36 | 0.91/4.9/0.36 | 1.18/5.5/0.36 | 1.41/6.0/0.36 | 1.66/6.5/0.36 |
| green | 0.00/0.4/0.36 | 0.01/0.7/0.39 | 0.11/1.9/0.39 | 0.38/3.3/0.37 | 0.70/4.3/0.37 | 1.01/5.1/0.36 | 1.28/5.7/0.36 | 1.54/6.3/0.36 | 1.78/6.7/0.36 |
| blue | 0.00/0.4/0.35 | 0.01/0.8/0.38 | 0.14/2.1/0.37 | 0.43/3.4/0.36 | 0.77/4.5/0.35 | 1.12/5.4/0.35 | 1.45/6.1/0.35 | 1.74/6.6/0.35 | 1.99/7.1/0.35 |

## Crystal engine vs statistical model (`tests/test_crystal_consistency.cpp`)

Uniform fields at 18% grey and +-2 stops, four 64 x 64 um regions each (seed 21), pooled. Means are of
sRGB at full-frame 8 um pixels; RMS (per-pixel dye density) and noise power spectrum (radial, Pearson
correlation over 64 bins) at 0.5 um pixels. Limits: mean 1/255, RMS 10%, correlation 0.9.

| Field | mean diff R / G / B (/255) | RMS ratio stat/crystal R / G / B | NPS correlation R / G / B |
|---|---|---|---|
| 18% grey | -0.49 / +0.00 / -0.32 | 1.005 / 1.010 / 1.008 | 0.972 / 0.987 / 0.976 |
| -2 stops | -0.25 / -0.07 / -0.26 | 1.001 / 1.015 / 1.001 | 0.960 / 0.980 / 0.985 |
| +2 stops | -0.35 / -0.01 / -0.74 | 1.006 / 1.010 / 1.001 | 0.979 / 0.987 / 0.986 |

The statistical noise is Gaussian, while crystal density at sub-micron pixels is positively skewed (a few
clouds per pixel). Through the nonlinear scan the mean then differs by up to +1.16/255 at 0.5 um pixels
(+2 stops), which is why the mean is checked at full-frame pixels. Not checked: development other than
nominal, halation, mono stock.

## Parameters and units

| Field | Unit | Default (colour) |
|---|---|---|
| `bottom`, `top` | um above base, whole um | 0-3, 4-7, 8-11 |
| `fraction` | silver halide volume fraction | fitted, 0.35-0.37 (struct default 0.15, mono) |
| `diameter`, `spread` | um median ECD, lognormal sigma | fitted, 0.285 and 0.15-0.17 (struct default 0.7, 0.45, mono) |
| `tabular`, `aspect` | share, diameter/thickness | 0.3, 6 |
| `qe` | absorbed photons per incident photon | 0.2 |
| `grey`, `gamma`, `dmax` | dye density | from gold |
| `base` | diffuse density of the clear base | gold Status M start |
| `fog` | development chance of an unexposed crystal | 0.003 |
| `cloud`, `growth` | dye cloud sigma per um of diameter | 0.4, 0.7 |
| `CrystalSettings.gate` | long side on film, mm | 36 |

Image pixel pitch is `gate x 1000 / max(full width, full height)` um; output pixels are that divided by
`scale`. Positions in inspection buffers are um from the full frame's top-left corner.

## Region API

`renderRegion(stock, settings, seed, frame, fullW, fullH, region, linear, inspect)`: the input is the
region plus `region.margin` pixels on every side. With `margin >= crystalMargin(...)` (halation reach
plus dye cloud reach), regions of any size agree exactly with each other on overlaps (cells are visited
in one global order). Inspection: crystals centred in a box (position, size, thickness, expected
photons, hits, latent, developed), per-layer dye density, and a per-pixel developed bit mask.

Cost is proportional to film area: about 0.75 crystals per um^2 per layer. A 36 mm frame has ~2e9
crystals, so the CPU path is for microscope regions and measurement patches, not full frames.

## Measurements

- `expectedDensity`: expected dye density at exposure `h` (from the calibration sample, no sampling).
- `densityCurve`: simulated mean diffuse density (base + dye) of a 192 um patch per log exposure.
- `granularity`: datasheet-style RMS granularity x 1000: exposure for net density 1.0 above base + fog,
  768 um patch at 1 um sampling, 16 x 16 non-overlapping 48 um circular apertures that average
  transmittance, standard deviation of their densities.
- `noisePower`: radially averaged noise power spectrum (density^2 um^2 vs cycles/mm).

Current values (green layer): granularity 4.8 (seeds 11, 12: about 5) for the fitted stock, 13.9 for
diameter x2 (seed 11).

## Assumptions, and what is not physical

- Exposure comes from the gold model's RGB spectral reconstruction, not from real spectra per pixel.
- No light scattering in the emulsion, no absorption by upper layers or filter layers, no
  interlayer (DIR) effects, no reciprocity failure, no development inhibition or developer exhaustion.
- The 4-hit threshold, sensitivity classes and development probability are idealisations. The
  classes are gold's fitted blend standing in for real fast/medium/slow emulsions; their share is by dye
  mass and independent of crystal size.
- Dye mass is proportional to crystal volume; dye clouds are isotropic Gaussians clipped by nothing
  (they may leave their layer); density is linear in dye mass even where it is locally very high.
- Granularity is fitted to a placeholder target (5), not to a measured stock; cloud size is unconstrained.
  Not calibrated to any measured film.
- The mono scan through the colour scanner and luma is a rendering choice, not a silver-image scan.
