# Films out of data sheets

`fit.py` turns the curves a maker publishes for a film into a film the engine can develop: a file like
[copper_data.cpp](../../engine/native/copper_data.cpp). Nothing is taken from another program, a preset or a scan.

```
python -m venv venv && venv/bin/pip install numpy scipy pymupdf
venv/bin/python fit.py copper
venv/bin/python fit.py xenon
```

The sheets belong to Kodak and are not kept here. Put them in `sheets/`:

| Film | Sheet | File |
|---|---|---|
| Copper 200D | GOLD 200, E-7022, June 2023 | `sheets/E7022.pdf`, and Argon's |
| Xenon 100D, a slide film | EKTACHROME E100, E-4000, August 2018 | `sheets/E-4000.pdf` |
| Argon 250D, a trial that is not in the app | VISION3 250D, H-1-5207t, April 2009 | `sheets/H-1-5207t.pdf` |
| Krypton 160D, a trial that is not in the app | PORTRA 160, E-4051, January 2025 | `sheets/E-4051.pdf`, and Argon's |

Argon and Krypton look too much like Copper to stand beside it. Their recipes stay because Copper needs what the first one reads.
To try one, give `fit.py` a folder of its own as the last argument.

| Taken from the sheet | Worked out | Chosen (`<film>.json`) |
|---|---|---|
| Density over exposure, sensitivity to colours, sharpness, colour of the mask; for Argon and Xenon also dyes and grain | The halo: light that comes back from a clear base of that thickness | The print's contrast, brightness and tint, how strong the halo is, sizes of crystals and dye clouds, how much the layers hold each other back |

- `most` limits the crystals per square micrometre in a coating, because each one takes time to make. Copper's 1.6 makes 12 billion a frame, which
  a good laptop card develops in 4 to 11 seconds. Krypton's 14 comes close to the grain that was meant, but is 83 billion crystals a frame: such a film
  is for `DENSITY_ENGINE_GRAIN=statistics`, which works out what they give without making them.
- Copper's sheet has no single dyes, no sharpness and no grain that can be used: they follow Argon's. Its print was tuned by eye beside
  photographs that people have published from such film.
- Xenon is a slide. Its dyes come from the crystals light leaves alone (`reversal`), so light areas have fine grain and shadows coarse grain
  that is too dark to see. `most` is the average of its coatings: the fast ones, which only the shadows keep, get few and large crystals.
  Its grain is up to twice the sheet's in the lights and more in the darks.
- Krypton's sheet has no single dyes and gives its grain on a scale that can't be converted. Its dyes are Argon's, moved along the
  spectrum until they add up to the neutral on the sheet; its grain is Argon's, less by the root of the two speeds.
- None has been compared with a real roll. Don't say that one matches, and don't use the maker's names for them.
