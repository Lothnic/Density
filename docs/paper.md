# The print

`latent/paper.cpp` turns the light that comes through a negative into a print: `paper(film, light)`, linear sRGB, for
light from 0 to 1000 and beyond (.18 is grey). The same paper serves every film.

## Where the numbers come from

Two manufacturer's data sheets were read from their vector graphs:

- A colour paper, process RA-4: <https://business.kodakmoments.com/sites/default/files/files/products/e4070.pdf>
- A cinema print film: <https://juneleung.github.io/filmdoc/Kodak/Print/2383_ti2397.pdf> (a copy of H-1-2383t)

| | Paper | Print film |
|---|---|---|
| Deepest density | 2.4 to 2.75 | 4.1 |
| Steepest slope, density per decade | 4.3 to 4.6 | 4.2 to 4.7 |
| Dyes | nearly the same | nearly the same |

The paper is the basis. The film's depth is for a dark cinema; on a screen in a room it only crushes shadows.

## Light to print

1. **Curve.** Density over log exposure is a soft toe and a soft shoulder. That formula fits the published mean curve to
   .008. Toe (1), range (2.43) and shoulder (.85) are the paper's; its slope is not (below).
2. **Hue.** The curve alone turns bright orange yellow and bright blue cyan. The middle colour moves back towards the hue of
   the light, by at most .1 density.
3. **Couplers.** A 3 x 3 matrix on density makes up for the dyes' stray absorption, as the orange mask and the
   couplers in real film do. Its rows add to 1.
4. **Dyes.** The published cyan, magenta and yellow absorb daylight in 31 bands; CIE 1931 and D65 give the colour.
   The dye amounts for greys are solved once, so equal light is an exact grey.
5. **Screen.** Bare paper is display white and the deepest black is display black (linear, as in black point
   compensation). Colours a screen cannot show move towards grey of the same brightness.

## Judged by eye, not published

- **Slope 2.7** per decade of light in the scene, 1.36 as contrast at grey. The paper's own 7.5 behind a negative of
  contrast .59 would be 4.4: true to a shop print in hard light, too much for most pictures on a screen. At 2.7 a print has
  the contrast of a camera's own picture between three stops under grey and one over, and holds its highlights longer.
- **Clear film** (light .005) prints at 1/255.
- **Couplers** were fitted to keep the hue of twelve colours (skin, lamps, foliage, sky and others) at three exposures, half
  of them straight and half through Gold.

| Light | 0 | .005 | .02 | .045 | .18 | .5 | 1 | 2 | 4 | 8 | 16 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Print, sRGB of 255 | 0 | 1 | 12 | 35 | 118 | 189 | 221 | 239 | 247 | 252 | 253 |

## A camera's curve, taken back

RAW is light as the sensor saw it. A JPEG has had a curve in the camera, so film and paper would be a second one. An early
paper avoided that with a flat, sharp-toed curve; it left RAW dull and pressed bright parts together. Now
`sceneLight()` (`latent/photo.cpp`) takes the camera's curve back from everything that is not RAW, a float file or
said to be linear by its profile, and one paper serves both.

The curve was measured on 14 Canon RAW files against the full-size JPEG inside each (a night street to snow in the sun),
at equal ranks of brightness; medians, in stops from grey:

| Scene | -3 | -2 | -1 | 0 | 1 | 2 | 3 | 3.5 |
|---|---|---|---|---|---|---|---|---|
| JPEG | -4.8 | -3.3 | -1.6 | -.1 | 1.1 | 1.9 | 2.3 | 2.5 |

`shown = light^1.66 / (light^1.66 + .32)`, scaled so that white is 3.75 stops over grey, gives the scene back within .2
stops. Up to grey each colour goes back by itself. Near white cameras hold the colours together, and a full channel says
little, so there up to 70% of the way back is the same for all three. Without that a clear sky in a JPEG had
twice the blue of its RAW, and printed lavender.

Checked on 16 RAW files, each printed beside its own JPEG through Gold: from the darkest hundredth to the brightest, the
two prints are 2 of 255 apart on average and 10 at most, and as colourful within 2 on average.
Other makers' curves differ, and phones brighten shadows by themselves; the average is still far nearer than none. A
finished picture comes back much as it was:

| JPEG, of 255 | 0 | 10 | 40 | 80 | 118 | 160 | 200 | 230 | 247 | 255 |
|---|---|---|---|---|---|---|---|---|---|---|
| Print | 0 | 7 | 38 | 83 | 123 | 161 | 194 | 218 | 233 | 242 |

## neutral()

Gold's three layers do not climb together: read back by `printLight()`, a grey scene has up to 14% too much red between
grey and white, and more above. `neutral(film, light)` takes that out, each colour by itself. It belongs right after
`printLight()`, before brightness and warmth. Crossed colours (red leaning to orange) are the film's and stay.

## Using it

About .3 microseconds a pixel, so pictures need a table. The colours depend on each other: three dimensions, evenly spaced
in stops, display sRGB in the cells. Over 18 stops, for colours up to 3 stops apart, the worst channel is off by:

| Points a side | Mean, of 255 | 99% below |
|---|---|---|
| 33 | .5 | 2.9 |
| 65 | .1 | 1.0 |

Known limits: for very pure lights one colour can fall slightly (.02 linear, .04 for a lamp with nothing else in it) while the
light still rises, because its hue is being kept.
