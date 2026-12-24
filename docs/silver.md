# Silver

Latent's second film: a fast colour negative balanced for lamplight (3200 K), without an anti-halation layer, so
lamps grow a red glow. Code: `core/film/silver.{h,cpp}` (the film), `core/film/glow.cpp` (the glow). A film is a
`gold::Stock`; every function of `core/film` that takes one defaults to Gold. No real roll has been measured: the
numbers are a data sheet's, and the glow is optics with a few estimates.

## Measured by the maker

KODAK VISION3 500T 5219/7219, [technical data H-1-5219t](https://www.kodak.com/content/products-brochures/Film/VISION3-500T-Color-Negative-Film-7219-TECHNICAL-DATA.pdf),
July 2015. Its graphs are vectors; `tools/silver_sheet.py` reads each curve from its path and prints our tables.
The film is a stand-in for any 500-speed tungsten negative; the app only says "Silver".

| From the sheet | Used for | Agreement |
|---|---|---|
| Characteristic curves, Status M, 3200 K | dye per sensitivity class (`mass`), black to +8 stops | 0.003 above clear film |
| Spectral sensitivity | layer weights | as read |
| Spectral dye density, minimum density | dyes, orange mask, scanner bands | clear film 0.01-0.035 below the curves' foot (the two graphs differ) |
| RMS granularity, 48 um | crystal sizes of the nine coatings (`crystal_fit 400 silver`) | red 3%, green 5%, blue 5% but 11% low at density 0.06 |
| Modulation transfer | light's spread inside the emulsion, what the dye clouds leave of it ([Sharpness](crystal.md#sharpness)) | 4 points from 30 cycles/mm on; 20 is 6-12 low for want of an edge effect |

Curves become dye through the Status M spectral products of ANSI/NAPM IT2.18-1996 table 4. The sheet's grain chart
draws curves about 14% steeper than its characteristic curves; tone follows the latter, grain is taken over density.
Speed follows size: the largest crystals (0.8-1.7 um) carry the shadows, the smallest (0.3-0.6 um) the highlights. No
coating may hold 30 crystals per cell or more: the shader then falls back to doubles and takes nine times as long.

## Light

Film does not adapt. Silver is neutral at 3200 K: greys print within 0.2 stop of neutral from -5 to +6 stops. By day
(6500 K) it is blue by 2 stops between red and blue, as an 85 filter would be needed for. `Shot.kelvin = 0` says the
light is not known, as with most JPEGs. Gold then assumes 6500 K. Silver assumes **4300 K** (`Stock::unknown`): a
camera has already made such a photo neutral, 3200 K would keep it so and lose the film, 6500 K paints every night
blue. Chosen by eye.

`printLight()` takes off four fifths of the light clear film would print as (`Stock::black`), or blacks would be grey.

## The glow

Light that no layer absorbs enters the clear base at every angle. The back surface reflects 4% of the steep light and
everything beyond the critical angle, 42.5 degrees. It lands 2 x thickness x tan(angle) away: a core under the lamp,
a ring from 229 um on, a skirt fading over a millimetre. What the emulsion scatters down again makes the next
rounds (three are computed). The light is moved, not added, and moved before the crystals see it, so the glow has grain.

Its colour follows from the layers. Coming from behind, light meets the red layer first. Green has crossed the orange
mask twice, blue the yellow filter as well: 13% of the red layer's light comes back this way, 2.5% of the green, nothing of the blue. Near the lamp both
red and green are exposed (orange), farther out red alone. It scales with the film: the same ring is 0.6% of a
35 mm frame's long side, 4% of Super 8's, 0.4% of medium format's.

| Estimated | Value | Why |
|---|---|---|
| Base thickness, index | 125 um, 1.48 | usual triacetate; the sheet says only "acetate" |
| Base density per pass | 0.03 | clear base |
| Pressure plate | 5% | black, matt |
| Light through the emulsion | 60%, 20% of it in a narrow cone | scattering silver halide; no published number found |
| Absorbed by a layer at its best wavelength | 40% | same |
| Yellow filter | density 1 | same |
| Sent down again by the emulsion | 35% | same |
| A lamp that the photo cut off | light 16, 6.5 stops over grey | bare lamps are 5-15 stops over what they light |

`lamp()` raises pixels to that whose three colours all lie near the end of the photo's light, and `Photo::white` says
where that is: a JPEG ends at 2.42 ([paper.md](paper.md), "A camera's curve, taken back"), a raw where every colour of
the sensor is full, mostly at 2.4 to 3.8. The file's own number for a full sensor can be wrong. Canon's EOS M50 is full
at 79% of it at ISO 2500: lamps came out pink and lost most of their glow. `fullAt()` (`latent/photo.cpp`) looks for the
one number on which full pixels pile up. In 22 raw files of two cameras every blown lamp then reads `white`, and
nothing else was taken for one.

The kernel is a sum of about ten separable ones on a 20 um grid (`veil()`), read back smoothly by `exposeGlowing()`,
which also works on a window of the picture. At 24 MP on the CPU: 0.9 s for 35 mm, 0.3 s for Super 8, 2.5 s for medium
format, with at most 115 MB on top of the picture.

## Developing time

A 4000 x 3000 synthetic ramp, every crystal, RTX 4060 Laptop, seconds in all:

| | Super 8 | 35 mm | Medium |
|---|---|---|---|
| Gold | 6.0 | 24.0 | 52.2 |
| Silver | 4.4 | 20.1 | 46.1 |

## Known limits

- A large white surface that was cut off (sky, a window) is taken for a lamp. It glows at its edges, as a window
  does on such film, but we do not know how bright it was.
- 1% of the light goes farther than 1.5 mm and is given to the rest.
- Film flatness, reflections in the lens and the perforations are not modelled.
- `crystal.comp`'s own scanner is Gold's: `renderRegion` scans other films on the CPU. The Vulkan preview of the old app
  knows Gold only.
