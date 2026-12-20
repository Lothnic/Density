# Crystal engine

Status: **Experimental**. No real film has been measured against it; real-film checks wait for scans.
Code: `core/film/crystal.{h,cpp}` (CPU reference), C API `core/crystal_c.h` (`liblumencrystal`),
tests `tests/test_crystal.cpp`, `tests/test_crystal_c.cpp`.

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
   0.2-2 um), a shape class (cubic, or tabular with thickness = diameter / aspect) and a lognormal relative
   quantum efficiency (mean 1). Nothing is stored: cell (stock, seed, frame, layer, x, y, z) is hashed
   (splitmix64) and every crystal attribute is a counter on that key, so any region regenerates the
   same crystals.
4. **Latent image.** Expected absorbed photons = `h x photons x qe x projected area x efficiency`;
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

Per layer, from a fixed 4096-crystal sample:

- `yield` makes full development equal `dmax` (colour: gold's maximum density per layer).
- The efficiency spread (`sensitivity`, lognormal sigma) is bisected so the density rise from
  `grey / sqrt(10)` to `grey x sqrt(10)` equals `gamma`; for each step `photons` is bisected so the
  expected density at grey equals `grey`. Colour targets come from `gold::latent`.

## Parameters and units

| Field | Unit | Default (colour) |
|---|---|---|
| `bottom`, `top` | um above base, whole um | 0-3, 4-7, 8-11 |
| `fraction` | silver halide volume fraction | 0.15 |
| `diameter`, `spread` | um median ECD, lognormal sigma | 0.7, 0.45 |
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

Current values (seed 11, green layer): granularity 31 / 54 / 77 for diameter x0.5 / x1 / x2.

## Assumptions, and what is not physical

- Exposure comes from the gold model's RGB spectral reconstruction, not from real spectra per pixel.
- No light scattering in the emulsion, no absorption by upper layers or filter layers, no
  interlayer (DIR) effects, no reciprocity failure, no development inhibition or developer exhaustion.
- The 4-hit threshold, lognormal efficiency spread and development probability are idealisations.
  The efficiency spread stands in for the fast/medium/slow emulsion blend of real films; one lognormal
  matches gold's mid-tone contrast but gives a longer toe (red layer most).
- Dye mass is proportional to crystal volume; dye clouds are isotropic Gaussians clipped by nothing
  (they may leave their layer); density is linear in dye mass even where it is locally very high.
- Granularity is well above real ISO 200 colour film (about 5 on datasheets): crystal counts and cloud
  sizes are plausible but not fitted to any film. Not calibrated to any measured stock.
- The mono scan through the colour scanner and luma is a rendering choice, not a silver-image scan.
