# Gold's glow

Gold is a daylight colour negative for still cameras. Unlike Silver it has an anti-halation layer, so of the light that
reaches its base only a trace comes back. This page is about that trace; the optics are Silver's (`docs/silver.md`).
Code: `makeStill()` in `core/film/gold.cpp` (the numbers), `core/film/glow.cpp` (the light).

**In short:** 0.37% of the red layer's light returns, 0.06% of the green, nothing of the blue. Silver has 11% and 2.3%. On
a print this is a faint red rim around the brightest lamps, hard to see at normal size. No real roll has been measured.

## Two Golds

- `goldStock()` is the old app's, with its GPU path and its tests: unchanged, an 80 um Gaussian times `halo`.
- `stillStock()` is a copy of it with a `Glow`: same crystals, curves and colours. Latent develops this one. `halo` 1 is
  all that optics sends back, another number scales it, and 0 is the old film to the bit.

Latent used the Gaussian at .15 before. That **added** 2.2% of red light to everything: a grey printed as .468 .462 .461
instead of .461. Now light is **moved**: what comes back is taken away where it fell, so large even areas keep theirs.

## What happens to the light

The anti-halation layer lies between the red layer and the base. Light crosses it on the way down and again on the way
up, the longer the more it slants: a tenth is left of steep light, a twentieth where the ring begins (238 um from the
lamp), less than a hundredth at 600 um. So the skirt is short, and there is no second round, which would cross it twice more.

Coming from behind, light meets the red layer first and the green one only through the red layer and its orange mask.
Slanting light crosses more of both, so the glow turns redder outward: green against red falls to .95 of its value at the
centre at 100 um, .68 at 300 and .46 at 500.

A photo's lamps end at its white, a JPEG's at 2.42. As for Silver, a lamp that was cut off there counts as light of up to
16, with two differences. Only the glow is made of that light, the lamp's own place on the film stays as the photo has it.
And all lamps together may bring at most `lampLight` = .18 over the picture's mean, as much again as a grey picture has: a
camera would have closed down for more. A small lamp gets its 16, 6.6 x a JPEG's white; a white sky over half the picture
gets 1.15 x.

## Where the numbers come from

| What | Value | |
|---|---|---|
| Place of the layer | under the red layer, on the base | **Published**: [US 5902721](https://patents.google.com/patent/US5902721A/en) on "a conventional color negative film intended for in-camera exposure"; Kodak on [VISION3's undercoat](https://www.freestylephoto.com/static/pdf/product_pdf/kodak/Kodak_AHU_FilmMaker_Talking_points.pdf): beneath the emulsion layers, with silver, its density removed in processing |
| Base | 130 um acetate | **Published**: Kodak Gold 200, E-7022, [March 2022](https://www.macodirect.de/media/pdf/84/ea/4e/KG2001P_Datenblatt_d.pdf), size 135. Fujifilm C200: triacetate, [122 um](https://asset.fujifilm.com/www/dk/files/2019-09/cce1e1943550fc3e76c22411066f0100/films_c200_datasheet_01.pdf) |
| Index of base, gelatin | 1.48, 1.54 | **Published**: [US 2481770](https://patents.google.com/patent/US2481770A/en) |
| Density of the layer, one pass | .5, blue .6 | **Estimated**, see below. Grey silver is denser to blue: .39 against .33, [US 5318885](https://patents.google.com/patent/US5318885A/en) |
| Density of the base, one pass | .03 | **Estimated**, clear base |
| Pressure plate | 5% | **Estimated**, black and matt, as for Silver |
| Light through the emulsion | 60%, 20% of it in a narrow cone | **Estimated**, as for Silver. That most of it is scattered is published: grains of .2 to .6 um scatter most, [US 4439520](https://patents.google.com/patent/US4439520A/en) |
| Absorbed by a layer at its best wavelength; yellow filter | 40%; density 1 | **Estimated**, as for Silver |
| A lamp that the photo cut off | light 16, 6.5 stops over grey | **Estimated**, as for Silver |
| `lampLight` | .18 | **Estimated**, the reason is above |

Kodak's sheets for Gold do not mention the layer. Its density is the number that matters most, and the sources disagree:

- Example films carry .15 g/m2 of grey silver and three dyes (US 5902721) or .22 and two
  ([US 5466560](https://patents.google.com/patent/US5466560A/en)). .27 g/m2 of ordinary grey silver measures .33
  (US 5318885), so without the dyes these would be about .2 to .3.
- Agfa asks for at least .9 from 450 to 700 nm ([US 3333960](https://patents.google.com/patent/US3333960A/en)).
- For a copying film with carbon black, .3 to .9 is preferred and .5 to .6 "yields very favourable results"
  ([US 4357407](https://patents.google.com/patent/US4357407A/en)).

| Density | none | .25 | .35 | **.5** | .7 | .9 |
|---|---|---|---|---|---|---|
| Red light that returns | 12.6% | 2.0% | 1.0% | **.37%** | .11% | .03% |
| Green | 1.6% | .30% | .16% | **.061%** | .018% | .006% |

So the true value may be five times ours or a tenth of it; either way it is far below Silver's. One check that was
not used to choose it: for the VISION3 films with such a layer, Kodak advises testing scenes with a light source "at 8 stops
or above normal exposure". In our model, dark beside a large source 8 stops over grey gets red light 1 stop below grey,
easily seen; beside one of 6 stops, 3 below, lost in the shadows.

## What it looks like

Print values of 255 beside a white disc of 2.4 mm on 35 mm film, in a night that prints as 17 17 17:

| Distance from its edge, um | 50 | 100 | 200 | 300 | 400 |
|---|---|---|---|---|---|
| Print | 38 20 15 | 34 19 16 | 27 18 16 | 21 17 17 | 18 17 17 |

Nearer than that the spread inside the emulsion is stronger. Beside a disc of a tenth of a millimetre it is 18 17 17.
Three night photos on 35 mm and Super 8, before, now and without any glow, cannot be told apart at normal size. Eight
times the difference shows the old rule as red over everything and the new one as red around lamps only.

## Accuracy and cost

One bright pixel against the exact kernel, red; green is a little better. Errors are in percent of the kernel's peak, the
second one averaged around the lamp. No light is lost (1.000000):

| Long side | Super 8 2000 px | 4000 | 6000 | 35 mm 2000 | 4000 | 6000 | 8600 | Medium 4000 | 6000 |
|---|---|---|---|---|---|---|---|---|---|
| Grid cell, um | 2.9 | 4.4 | 3.9 | 18 | 18 | 12 | 12.6 | 14 | 18.7 |
| Worst pixel | 1.6 | 12.8 | 8.9 | .7 | 14.1 | 13.0 | 17.3 | .7 | 14.4 |
| Worst ring | .7 | 1.2 | .8 | .7 | 5.2 | 5.5 | 6.1 | .7 | 5.1 |

The large errors all lie at the ring's sharp inner edge, which is softened over about one cell. Two cells away from it
the mean around the lamp is off by 2.5% at most. There are no ripples: the profile turns up or down nowhere the exact
one does not. Greys with and without the glow agree to five digits up to +2 stops, and to .05% where the whole
picture is cut off at white.

4000 x 3000, RTX 4060 Laptop, seconds before and now. The exposure is worked out on the processor, before the crystals;
the spread inside the emulsion, not counted here, adds .1 to .3 s to it:

| | Super 8 | 35 mm | Medium |
|---|---|---|---|
| Exposure | 1.22, 1.18 | .73, .70 | .74, 1.58 |
| Whole develop | 5.1 to 5.5, the same | 24.8 to 27.0, 24.8 | 55.9, 56.6 |

Memory is as before, but for medium format below about 13 MP: 508 MB instead of 290 at 12 MP, as Silver needs there.

## Known limits

- How bright a lamp really was is unknown. Every stop doubles the glow around it, and bare lamps go beyond our 16.
- The June 2023 edition of [Kodak's sheet](https://www.kodakprofessional.com/sites/default/files/wysiwyg/pro/resources/E7022%20Gold%20tech%20sheet.pdf)
  puts size 135 on .10 mm ESTAR, and size 120 was on it before. With such a polyester's index of 1.6 to 1.7
  ([US 5474883](https://patents.google.com/patent/US5474883A/en)) about as much light would return, the ring at 152 um
  instead of 238. We use the acetate base for every format.
- No measured halation of a colour negative film for still cameras was found. A small lamp 8 to 12 stops over grey on a real
  roll would settle the layer's density, and the radius of the ring the base.
- 1% of the light goes farther than 714 um (red) or 598 um (green) and is given to the rest.
- Light that spreads inside the emulsion itself is not part of this page. Film flatness, reflections in the lens and the
  perforations are not modelled.
