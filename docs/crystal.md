# Crystal engine

Status: **Experimental**. No real film has been measured against it; real-film checks wait for scans.
Code: `core/film/crystal.{h,cpp}` (region render, measurements, full-frame statistical model),
`core/film/crystal.inc` (per-cell simulation shared by the CPU and the GPU), `core/film/crystal.comp`
(Vulkan compute), C API `core/crystal_c.h` (`liblumencrystal`), fit tool `tools/crystal_fit.cpp`, tests
`tests/test_crystal.cpp`, `tests/test_crystal_vk.cpp`, `tests/test_crystal_consistency.cpp`,
`tests/test_crystal_c.cpp`.

## Gold 200 previews and exports in 2.1

The third grain option in the physical Gold renderer (stored as `Discrete sites=2`) takes its fluctuations from the same `emitClouds` implementation as the statistical microscope. It preserves Gold's mean density curve. The input to each noise lookup is the projected layer exposure after push speed and backing reflection. The record integrates development gain and cloud size once. Grain at 100% uses the predicted noise amplitude, while 0% preserves the original grain-free render. A 64-row strip includes neighbouring emitters and uses absolute film coordinates, so the random field continues across strip boundaries. Each layer needs one frame-sized float plane plus strip scratch space. Production renders use `gold.comp` mode 6 on Vulkan and this CPU path otherwise.

The micrograph and the exported photo can differ in mean density and sampling pitch. Neither this option nor the statistical microscope simulates every individual crystal. See [the capture protocol](gold-lab.md) for the missing reference measurements.

## Every crystal

The fourth grain option (`Discrete sites=3`) develops each crystal of the whole negative when a photo is exported, about 72 billion for 35 mm (`addEveryCrystal`). It is the region engine run over the frame in tiles, with three differences:

- Light falls evenly over each pixel (`C_STEP`) instead of being interpolated between pixel centres, which would soften the picture.
- The density expected at the pixel's exposure (the grain record's mean) is taken off and the rest, scaled by Grain, is added to Gold's curve. The two curves differ by 0.004-0.007 in density (RMS) at nominal development. This keeps the export's tones equal to the preview's and lets the Grain control work.
- Tiles grow from the middle of the frame and reach all four edges at about the same time, with an uneven edge. They start as a fixed grid, and one that would take too long at the last one's pace is halved, so the desktop stays usable: over 0.14 s on NVIDIA, which interrupts a tile to draw the screen, over 0.04 s on other cards, where the screen waits for its end (`longestDispatch`). Any tiling gives the same pixels to the bit on one device, and the CPU agrees within 1e-4.

The time depends on the film area, not on the number of pixels: a 4032 x 3024 photo took 26 s in all on an RTX 4060 Laptop against 4.7 s with the statistics, with 1.4 GB of memory at peak. Smaller gauges take proportionally less. Without a capable device the CPU does it, about 60 times slower, so expect about 25 minutes for 35 mm. Previews, video and image sequences use the statistics of option 2, whose strength agrees within a few percent (`tests/test_crystal.cpp`). The two are hard to tell apart at photo scale: the statistics were derived from the same crystals. `lumen-cli render` runs it too:

    lumen-cli render photo.dng out.png Stock=GOLD_200 Renderer=1 "Discrete sites=3" Grain=100

### Watching it develop

`addEveryCrystal` takes a `CrystalWatch` and calls it after each tile with a `CrystalProgress`: the share done, the crystals counted and developed so far, the tile's own dye densities and, at most twice a second, a loupe of 200 x 150 points at 0.2 um on the same crystals. The watch only reads, so the picture is the same to the bit with or without it. An exception thrown from it stops the work.

`FilmDeveloper` (`app/developing.{h,cpp}`) turns this into the **Develop film** view and the negative shown during an export:

- The negative is the net dye plus the orange base, seen on a light table (`negativeColour`). It has the grain and halation of the finished photo; nothing is drawn for show.
- The loupe is lit like a microscope: balanced for the base, with the clearest spots white (`microscopeView`). Its brightness therefore does not compare between tiles, its colours and shapes do.
- The total is an estimate, crystals so far over the share done, and settles as the tiles finish.
- The finished picture stays on the canvas until an edit. An 8-bit export of the same photo and grade writes it; 16-bit and float formats develop again for their extra precision.

`tests/test_developing.cpp` checks that the picture equals an export's to the byte, that Stop and edits end the work, and that the counts only grow.

### Crystal by crystal

`listCrystals` names the crystals in a small box: where each lies, its size and shape, whether light left a latent image in it and whether it develops. They come from the same keys as the ones `addEveryCrystal` counts, so they are the very crystals of that negative; the processor needs a few milliseconds. `gold::crystals` works out the light that falls on them, and `Darkroom::grains` (`latent/darkroom.h`) asks for a negative on the line, developed or not.

Of each layer it takes the uppermost part, as a thin cut under a microscope shows it. In 15 x 15 um of mid grey, 1 um of every layer holds about 320 crystals on Gold and 500 on Silver. That is the fast coating with the largest ones. A cut of 1.3 um reaches the medium coating and shows 800 and 1500, most of them small.

## Model

1. **Exposure.** The gold model (`core/film/gold.*`, port of 1.0 `gold_physics.py`) turns linear RGB
   into relative layer exposure `h` (31-band spectral basis, blackbody illuminant, layer sensitivities,
   lens transmission, normalised so an 18% grey gives `h = 10^-1.14`). `ev` and push speed scale it;
   halation adds the gold model's red-biased 80 um Gaussian re-exposure. Mono stocks see
   `h . (.3, .45, .25)` (1.0 `catalogue.PAN`). Exposure is bilinear between image-pixel centres.
2. **Emulsion volume.** Layers are slabs at heights above the base: colour stock red/cyan 0-3 um,
   green/magenta 4-7 um, blue/yellow 8-11 um; mono stock one 0-5 um layer. A colour layer is three coatings
   of 1 um (`CrystalPart`), as in real colour negatives: a fast one with the largest crystals on top, then
   a medium and a slow one. Each has its own size, silver, sensitivity classes and coupler limit.
3. **Crystals.** Each 1 um^3 cell holds Poisson(n) crystals, n = volume fraction / mean crystal volume.
   Each crystal has a uniform position in its cell, a lognormal equivalent circular diameter (clamped
   0.2-2 um), a shape class (cubic, or tabular with thickness = diameter / aspect) and a sensitivity class:
   one of the gold latent model's 16 classes, drawn with probability proportional to the class's dye
   mass for the layer (coatings: by the fitted shares), with relative sensitivity (class rate / middle
   rate)^exponent. Nothing is stored: cell (stock, seed, frame, layer, x, y, z) is hashed
   (splitmix64; for colour, the coating takes the layer's place) and every crystal attribute is a counter on that key, so any region regenerates the
   same crystals. The cell population is drawn by crystal.inc's own Poisson sampler (no cap; the
   fitted colour stock averages about 8 crystals per cell).
4. **Latent image.** Expected absorbed photons = `h x photons x qe x projected area x relative sensitivity`;
   the count is Poisson-sampled (inversion below 30, normal above, clamped in double precision before
   the integer conversion so extreme or infinite exposure stays latent); four or more hits make a latent
   image (the gold model's threshold).
5. **Development.** `dev = gold::development(time, temp) x push density gain`. A latent crystal
   develops with probability `1 - exp(-3 dev)`, an unexposed one with `fog x dev`. Push also adds
   the gold speed gain to `ev` and the gold grain factor to the dye cloud size.
6. **Dye.** A developed crystal forms dye mass `yield x volume x dev` as a 3D Gaussian cloud with
   sigma `(cloud + growth x dev) x diameter` (um). Its integral through depth is a 2D Gaussian of the
   same mass, integrated exactly over each output pixel (erf), truncated to the pixels within 3 sigma
   and renormalised over them so the whole mass lands. See "Couplers and light" for what a
   pixel of a colour layer reads from them.
7. **Scan.** Dye densities go through the gold scanner (spectral dye absorption, orange mask, scanner
   bands, cross-talk inversion at grey, shoulder) to sRGB. Mono silver is neutral: its density is carried
   as the dye mix that the gold scanner renders grey at the grey exposure, then reduced to luma.

## Couplers and light

A coating holds only so many couplers. Where the clouds add up to a density X, the dye formed is
`C (1 - exp(-X / C))`, C the coating's `limit`. In the highlights the fast coating uses its couplers up almost
everywhere, so its large crystals leave an even density instead of grain. This is why colour negative grain is
strongest in the lower half of the curve and falls towards the highlights.

A scanner or densitometer pixel reads the light that gets through, `-log10(mean 10^-D)`, which is less density
than the mean dye wherever the dye lies unevenly. Both effects happen at the scale of single clouds, far below a
photo's pixel. The engine includes them without drawing that scale:

- For clouds that land independently, the average of `exp(-k x density)` over an area is exact: each cloud counts
  for `Ein(q) / q` of its dye, q being the exponent at its centre (`counted()`). Each developed crystal's dye is
  reduced this way for the coupler limit when it is added to a pixel.
- `coating()` then applies the limit to the pixel's sum and the light average with the slope that is left there.
- `resolved()` hands both over to the pixels as they get smaller than a cloud, so the microscope draws the real
  clouds and nothing is counted twice.

`tests/test_crystal.cpp` checks this against brute force: the same crystals drawn at 1/8 um with the light averaged
over 6 um pixels, from linear 0.005 to 6. Mean density agrees within 0.003 (plain mean dye is up to 0.018 off) and
the grain's strength within 2%.
The mono stock has no coatings and keeps the plain mean of its density.

## Calibration (`calibrate`)

A colour layer's coatings are fitted together to `gold::latent`: the shares of the sensitivity classes and the
yields, by non-negative least squares over 66 exposures. Sizes, silver and coupler limits stay as given; they
set the grain. The rest of this section is about layers without coatings (mono).

Expectations use a weighted quadrature grid over the population (64 diameter nodes over +-6 sigma x
shape class x sensitivity class), so they carry no sampling error. Per layer:

- `yield` makes full development equal `dmax`.
- The class exponent (`sensitivity`) is bisected so the density rise from `grey / sqrt(10)` to
  `grey x sqrt(10)` equals `gamma`; for each step `photons` is bisected so the expected density at grey
  equals `grey`.
- The grain record (below) is computed for nominal development.

## Fit to the gold stock (`tools/crystal_fit`)

`build/next/crystal_fit [generations]` fits per layer the crystal sizes, size spreads, silver fractions, coupler
limits and class ranges of the three coatings by differential evolution, minimising
(curve RMS / 0.008)^2 + mean((ln(granularity / sheet) / 0.1)^2). The curve error is the RMS difference between the
expected density and `gold::latent` within 2 log exposures of grey. Granularity is predicted from the grain record
(Selwyn: variance = power / aperture area, less the few percent that clouds on the aperture's edge cost) at ten net
densities. It takes about two minutes on 16 threads; paste the printed table into `goldStock()`
(`core/film/gold.cpp`). `crystal_fit 0` only measures the stock as it is. The large crystals are the fast ones, as in
any film: shadows are drawn by few large crystals, highlights by many small ones. (Before December 2026 Gold's fit had
it the other way round.)
`crystal_fit 400 silver` does the same for Latent's other film; see [Silver](silver.md).

**The granularity is not Gold 200's.** Its data sheet (E-7022, Physical.md) gives only a Print Grain Index (44),
which it says cannot be compared with RMS granularity. The targets are read off the diffuse RMS granularity curves
(48 um aperture) in Kodak's [technical information sheet for VERITA 200D 5206/7206](https://www.kodak.com/content/pdfs/motion/KODAK-VERITA-200D-5206-7206-technical-information.pdf),
a daylight colour negative of the same speed. That is a stand-in; replace it when a scan of the stock is measured.

Sheet / predicted / simulated (mean of seeds 11-14) granularity over net density:

| Red | 0.07 | 0.17 | 0.32 | 0.49 | 0.66 | 0.80 | 1.07 | 1.32 | 1.61 | 1.86 |
|---|---|---|---|---|---|---|---|---|---|---|
| sheet | 11.5 | 13.0 | 14.0 | 11.4 | 8.3 | 7.0 | 7.4 | 7.7 | 7.6 | 6.8 |
| predicted | 11.0 | 13.9 | 13.7 | 11.2 | 8.5 | 7.2 | 7.1 | 7.4 | 7.5 | 7.5 |
| simulated | 10.2 | 13.7 | 13.3 | 11.0 | 8.6 | 7.3 | 7.3 | 7.4 | 7.5 | 7.5 |

| Green | 0.05 | 0.14 | 0.28 | 0.41 | 0.56 | 0.70 | 0.94 | 1.17 | 1.42 | 1.64 |
|---|---|---|---|---|---|---|---|---|---|---|
| sheet | 8.5 | 9.9 | 9.2 | 8.3 | 7.6 | 6.9 | 6.6 | 6.5 | 6.6 | 5.8 |
| predicted | 8.5 | 10.1 | 9.2 | 8.2 | 7.4 | 7.1 | 6.6 | 6.5 | 6.4 | 6.0 |
| simulated | 8.2 | 9.8 | 9.0 | 8.0 | 7.2 | 6.9 | 6.6 | 6.4 | 6.4 | 6.2 |

| Blue | 0.06 | 0.15 | 0.28 | 0.42 | 0.57 | 0.73 | 1.05 | 1.34 | 1.64 | 1.98 |
|---|---|---|---|---|---|---|---|---|---|---|
| sheet | 15.3 | 17.1 | 19.4 | 20.1 | 19.3 | 18.3 | 17.8 | 16.2 | 15.2 | 13.3 |
| predicted | 14.7 | 18.1 | 19.2 | 19.8 | 19.3 | 18.8 | 17.5 | 16.0 | 14.7 | 14.0 |
| simulated | 14.5 | 18.2 | 18.7 | 18.8 | 18.6 | 18.7 | 18.0 | 16.8 | 15.0 | 14.3 |

Photos follow the predicted row; the simulated one draws the clouds at 1 um and is lower in the shadows for the
reason under "Couplers and light".

| Layer | coating | diameter um | spread | silver fraction | coupler limit | classes | curve RMS |
|---|---|---|---|---|---|---|---|
| red/cyan | fast / medium / slow | 0.725 / 0.443 / 0.289 | 0.25 / 0.18 / 0.18 | 0.071 / 0.157 / 0.393 | 0.24 / 0.68 / 2.06 | 0-6 / 3-11 / 8-15 | 0.0046 |
| green/magenta | fast / medium / slow | 0.944 / 0.460 / 0.270 | 0.28 / 0.18 / 0.18 | 0.350 / 0.293 / 0.322 | 0.24 / 0.68 / 1.49 | 0-6 / 4-9 / 5-15 | 0.0036 |
| blue/yellow | fast / medium / slow | 1.182 / 0.772 / 0.328 | 0.50 / 0.18 / 0.18 | 0.231 / 0.139 / 0.246 | 0.23 / 0.73 / 2.08 | 0-5 / 4-10 / 6-15 | 0.0032 |

Curve and grain together do not determine these values uniquely: other mixes of size, silver and couplers fit about
as well, so they are plausible, not measured. The tabular share stays 0.3, aspect 6. The stock holds about 74 crystals
per um^2.

## Dye cloud size

A 48 um hole says how strong grain is, not what it looks like. That is in the noise power over spatial frequency:
the wider the dye clouds, the less fine noise. Stephenson and Saunders matched real film with the mean of two
Gaussian spectra, one for dye clouds of 6.5 um and one for clusters of 15 um
([Simulating Film Grain using the Noise-Power Spectrum](https://eprints.bournemouth.ac.uk/10547/1/grain.pdf), 2007;
as Gaussians, sigma 2.1 and 4.8 um). `cloud` and `growth` are set so that ours falls as theirs where grain is
strongest:

| cycles/mm | 10 | 20 | 40 | 60 | 80 |
|---|---|---|---|---|---|
| published | 0.95 | 0.81 | 0.49 | 0.29 | 0.17 |
| Gold, green layer, net density 0.1 | 0.95 | 0.81 | 0.45 | 0.21 | 0.11 |
| Gold, blue layer, 0.3 | 0.96 | 0.86 | 0.58 | 0.35 | 0.19 |
| Silver, green layer, 0.3 | 0.96 | 0.85 | 0.56 | 0.32 | 0.18 |
| Gold, green layer, 0.1, `cloud` 0.4 and `growth` 0.7 | 0.99 | 0.95 | 0.82 | 0.65 | 0.48 |

At nominal development a cloud's sigma is 2.3 times its crystal's diameter. A photomicrograph in Kodak's H-1 (fig. 19,
shown by [Vitale](https://cool.culturalheritage.org/videopreservation/library/film_grain_resolution_and_perception_v24.pdf),
p. 8) shows the same, clouds several times as wide as the silver they formed around. With the clouds half as wide, as
they were until December 2026, Super 8 showed coloured noise of single pixels instead of grain. The mono stock keeps the old size:
silver stays where its crystal was.

## Sharpness

Fine detail is softened twice: light spreads in the emulsion before the crystals catch it, and dye spreads around
them. `cloudResponse()` is the second part. `crystal_fit` prints what the first has to be for the film to follow the
modulation transfer curves of its data sheet: a Gaussian and a long tail, `1 / (1 + (2 pi tail f)^2)`
(`gold::Glow::scatter`, `tail`). The tail is no refinement: the blue layer of both films follows it alone, within three
points from 20 to 80 cycles/mm, and no Gaussian does.

Lines photographed onto our films, every crystal developed: contrast left in each layer's dye, %, beside the sheet's.
Gold's sheet is VERITA 200D's again, Silver's its own.

| cycles/mm | 20 | 30 | 40 | 50 | 60 | 70 | 80 |
|---|---|---|---|---|---|---|---|
| Gold, red: sheet / ours | 72 / 71 | 51 / 50 | 36 / 34 | 25 / 24 | 16 / 17 | 11 / 12 | 8 / 7 |
| Gold, green: sheet / ours | 89 / 86 | 75 / 72 | 57 / 56 | 43 / 43 | 32 / 31 | 24 / 22 | 19 / 15 |
| Gold, blue: sheet / ours | 77 / 79 | 61 / 61 | 47 / 45 | 37 / 35 | 28 / 25 | 22 / 21 | 18 / 16 |
| Silver, red: sheet / ours | 104 / 92 | 87 / 83 | 71 / 74 | 59 / 61 | 50 / 50 | 43 / 42 | 38 / 34 |
| Silver, green: sheet / ours | 99 / 91 | 80 / 79 | 64 / 67 | 53 / 53 | 43 / 42 | 35 / 33 | 29 / 26 |
| Silver, blue: sheet / ours | 78 / 77 | 57 / 58 | 43 / 42 | 33 / 31 | 25 / 23 | 20 / 16 | 16 / 12 |

`latent/tests/test_emulsion.cpp` repeats this at 30 and 60 cycles/mm.

Developers also leave a slight edge around dense areas (over 100% at 10-20 cycles/mm on Silver's sheet). That is
not modelled.

## Full-frame statistical model (`renderStatistical`)

The crystal engine is too slow for previews and video. Its grain is summarised per layer in a record stored in
the stock (`CrystalLayer::mean`, `power`, `sigma`, 181 log exposures from 1e-6 in steps of 0.05), computed
exactly from the population: developed crystals are a marked Poisson process, so the dye density has mean
`n E[P m]` and noise power spectrum `n E[P m^2 exp(-4 pi^2 sigma_c^2 f^2)]` (n crystals per um^2, P
development chance at that exposure, m dye mass, sigma_c the crystal's cloud). With coatings the sum runs over
them, m is the dye that finds couplers, `coating()` bends the mean and its slope scales the noise. The light average
depends on the pixel size, so photos use a record made for theirs; the stored one is for a wide aperture. The record keeps the mean,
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
| red | 0.00/2.5/1.40 | 0.00/4.2/1.83 | 0.08/12.0/2.08 | 0.35/13.9/1.71 | 0.64/9.1/1.40 | 0.90/7.2/1.17 | 1.17/7.4/1.02 | 1.41/7.6/0.97 | 1.65/7.7/0.96 |
| green | 0.00/2.1/1.37 | 0.00/4.0/2.27 | 0.09/10.4/2.83 | 0.37/8.8/1.68 | 0.69/7.2/1.18 | 1.00/6.7/0.97 | 1.28/6.6/0.89 | 1.53/6.4/0.88 | 1.78/5.7/0.92 |
| blue | 0.00/4.2/1.95 | 0.01/7.3/2.81 | 0.13/19.2/3.24 | 0.43/20.9/2.25 | 0.76/19.6/1.82 | 1.12/17.8/1.51 | 1.44/16.0/1.33 | 1.73/15.0/1.27 | 1.98/14.5/1.31 |

## Crystal engine vs statistical model (`tests/test_crystal_consistency.cpp`)

Uniform fields at 18% grey and +-2 stops, four regions each (seed 21), pooled. Means are of sRGB over
64 x 64 full-frame pixels of 8 um; RMS (per-pixel dye density) and noise power spectrum (radial, Pearson
correlation over 64 bins) at 0.5 um pixels. Limits: mean 1/255, RMS 10%, correlation 0.9.

| Field | mean diff R / G / B (/255) | RMS ratio stat/crystal R / G / B | NPS correlation R / G / B |
|---|---|---|---|
| 18% grey | +0.08 / -0.14 / +0.36 | 0.993 / 0.993 / 0.993 | 0.987 / 0.972 / 0.992 |
| -2 stops | +0.01 / -0.01 / +0.25 | 1.024 / 1.002 / 0.999 | 0.986 / 0.983 / 0.998 |
| +2 stops | -0.22 / -0.28 / +0.15 | 0.995 / 1.008 / 0.984 | 0.981 / 0.980 / 0.980 |

The statistical noise is Gaussian, while crystal density at sub-micron pixels is positively skewed (a few
clouds per pixel). Through the nonlinear scan the mean then differs by up to 1.3/255 at 0.5 um pixels
(+2 stops), which is why the mean is checked at full-frame pixels. Not checked: development other than
nominal, halation, mono stock.

## Parameters and units

| Field | Unit | Default (colour) |
|---|---|---|
| `bottom`, `top` | um above base, whole um | 0-3, 4-7, 8-11 |
| `fraction` | silver halide volume fraction | fitted per coating, 0.07-0.40 (struct default 0.15, mono) |
| `diameter`, `spread` | um median ECD, lognormal sigma | fitted per coating, 0.27-1.18 and 0.18-0.50 (struct default 0.7, 0.45, mono) |
| `limit` | dye density with every coupler used | fitted per coating, 0.23-2.08 |
| `tabular`, `aspect` | share, diameter/thickness | 0.3, 6 |
| `qe` | absorbed photons per incident photon | 0.2 |
| `grey`, `gamma`, `dmax` | dye density | from gold |
| `base` | diffuse density of the clear base | gold Status M start |
| `fog` | development chance of an unexposed crystal | 0.003 |
| `cloud`, `growth` | dye cloud sigma per um of diameter | 0.85, 1.45 (mono 0.4, 0.7) |
| `CrystalSettings.gate` | long side on film, mm | 36 |

Image pixel pitch is `gate x 1000 / max(full width, full height)` um; output pixels are that divided by
`scale`. Positions in inspection buffers are um from the full frame's top-left corner.

## Region API

`renderRegion(stock, settings, seed, frame, fullW, fullH, region, linear, inspect)`: the input is the
region plus `region.margin` pixels on every side. With `margin >= crystalMargin(...)` (halation reach
plus dye cloud reach), regions of any size agree exactly with each other on overlaps (cells are visited
in one global order). Inspection: crystals centred in a box (position, size, thickness, expected
photons, hits, latent, developed), per-layer dye density, and a per-pixel developed bit mask.

Cost is proportional to film area: about 74 crystals per um^2 for the colour stock. A 36 x 24 mm frame has
~6e10 crystals, so the CPU path is for microscope regions and measurement patches, not full frames; the GPU
path develops about 2.9 billion crystals per second on an RTX 4060 Laptop, under half a minute for one full frame.

## GPU (Vulkan compute)

`renderRegion(..., device)` with `CrystalDevice::Auto` (default) runs `crystal.comp` when the Vulkan
device has 64-bit integers, doubles and int64 buffer atomics (Vulkan 1.2), and the CPU otherwise
(no driver, no device, a build without `LUMEN_VULKAN`). `Cpu` and `Vulkan` force one; `Vulkan` throws
when it cannot run.

- `crystal.inc` is the per-cell code (hash, crystal geometry, exposure lookup, latent image,
  development, dye splat), included verbatim by `crystal.cpp` (inside `struct Kernel`) and by the shader.
  Geometry and sensitivity are stored in binary32. The shader rounds them explicitly to nearest,
  ties to even. Without that step, llvmpipe can optimise away a double-to-float-to-double conversion,
  changing which pixel contains a crystal and whether a photon count reaches the latent threshold.
  Probability calculations use double precision with shared exp, log and cos functions. Dye weights
  use a float erf.
- Pass 0: one invocation per 1 um cell. `fast()` takes each crystal's decisions in float and accepts them
  only when they clear a bound on the float error; otherwise nothing is written and the crystal is listed
  for pass 1 (about one in 3000), so counts and masks equal the CPU's. Positions are taken relative to the cell, so the float
  dye weights do not depend on the region and tiles still agree exactly. Dye density is added in 2^-32 units with int64
  atomics: exact and independent of order, so GPU tiles agree with each other exactly too. A cell adds up
  its dye for the 2 x 2 pixels it mostly falls in before it writes.
  Pass 1: crystal.inc's double path for the listed crystals. Run inside pass 0, they cost 45% of the time:
  each one held up its whole subgroup. If the list overflows, the region runs again with a longer one.
  Pass 2: the gold scanner per output pixel, in float.
- The GPU stops counting hits at four (it only needs latent or not). Crystals in the inspection box
  are listed on the CPU in both modes, revisiting only the cells inside the box, so listings carry the
  sampled hit counts (capped at 65535, the `uint16` field).
- `CrystalInspect::counts`: per layer, crystals / latent / developed centred in the output. 64-bit on
  both paths (int64 atomics on the GPU), so regions past 2^32 crystals per layer count correctly.

Parity (`test_crystal_vk`, four regions: halation, microscope scale 8, push 2, mono at the frame
corner): crystal counts, developed masks and box listings identical; dye density within 1e-6,
sRGB within 1e-6.

Benchmark (`test_crystal_vk bench`): a 256 x 256 region at 35 mm on a 6000 px frame (5.83 um pixels,
166 million crystals centred in the region with the fitted stock), colour stock, scale 1, mean of 10 runs including upload
and readback.

| Device | Time |
|---|---|
| NVIDIA GeForce RTX 4060 Laptop GPU (driver 580.196.07), Vulkan | 0.058 s |
| AMD Ryzen 7 7840HS, CPU path (16 threads) | 3.1 s |

About 54x. The CPU path gives each thread a strip of output rows; a crystal whose cloud crosses strips is
visited by each, in the same global cell order, so any thread count gives the same bits.

## Measurements

- `expectedDensity`: expected dye density at exposure `h` as a wide aperture reads it (no sampling).
- `densityCurve`: simulated mean density (base + mean of 4 um pixels) of a 192 um
  patch per log exposure.
- `granularity`: datasheet-style RMS granularity x 1000: exposure for a net density (default 1.0) above base + fog,
  768 um patch at 1 um sampling, 16 x 16 non-overlapping 48 um circular apertures that average
  transmittance, standard deviation of their densities.
- `noisePower`: radially averaged noise power spectrum (density^2 um^2 vs cycles/mm).

Current values (green layer, net density 1.0, seed 11): 17.3 for diameter x2 and 30.6 for x3; the fitted stock is
tabled under "Fit to the gold stock".

## Assumptions, and what is not physical

- Exposure comes from the gold model's RGB spectral reconstruction, not from real spectra per pixel.
- No absorption by upper layers or filter layers, no interlayer (DIR) effects, no reciprocity failure, no
  development inhibition or developer exhaustion. Light spreads in the emulsion of films with a `gold::Glow` only.
- The 4-hit threshold, sensitivity classes and development probability are idealisations. The
  classes are gold's fitted blend; a coating's share of them is fitted, and independent of size within it.
- The light average is a shortcut below the pixel ("Couplers and light"), good to 0.003 in density. It treats each
  coating by itself and assumes even exposure inside a pixel. The mono stock still reads mean dye.
- The coupler limit is a local supply without diffusion between clouds; no DIR couplers or masking couplers.
- Dye mass is proportional to crystal volume; dye clouds are isotropic Gaussians clipped by nothing
  (they may leave their layer); density is linear in dye mass even where it is locally very high.
- Granularity is fitted to the data sheet of another film of the same speed, not to this stock, and cloud size to a
  published spectrum of film in general. Not calibrated to any measured film.
- The mono scan through the colour scanner and luma is a rendering choice, not a silver-image scan.

## Microscope workspace (`api/microscope.*`, `app/microscopemodel.*`, `app/qml/Microscope.qml`)

`inspect()` maps the grade to `CrystalSettings` (Exposure/10 without flicker, Illuminant x 100 K, Dev
time/temp, Push pull, Halation x (1 - AH backing), gate from Gauge), uses the mono stock when
`profile.is_bw`, adds the grade's Seed to 3481 and, given a full frame, crops region + `crystalMargin`
(edge pixels repeated outside the frame). The result equals `renderRegion` on the same crop exactly
(`test_microscope`). Compare/Difference are 1.0 `inspector.py`: `Graph` on the sRGB region with
Physical on, Grain 0 vs the grade's Grain, nearest zoom, difference 128 + 8 x delta in 8-bit levels.

The workspace: click the frame to pick a region (256 output pixels across; magnification 4/16/64/256
output pixels per image pixel), modes Photo, Statistical, Crystals, Dye clouds, Negative (Positive
switch), Cross-section, Density, Developed, Compare, Difference. Dye clouds and Negative are the
engine's dye densities as transmittance (each dye removes its channel; Negative adds the base).
Crystals (8 um square, every layer) and Cross-section (24 x 1 um slab) instance the listed crystals in
Quick 3D, at most 20000, coloured by layer and dimmed unless latent (before development) or developed
(after); shapes are idealised cubes and plates, which the view labels as illustrative geometry.
