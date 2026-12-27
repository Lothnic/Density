# Density's backend

Everything behind the darkroom: photos in, negatives developed crystal by crystal, prints out, and the room they hang
in. No interface code and no Qt. The idea it serves is `Density_idea.md` beside the repository.

The code keeps the working names: the app is `latent`, because `density` is what a negative stores, and the films
Helium and Neon are `gold` and `silver`. Names inside saved files (`LATNEG`, the library's application id) never
change, or old rooms stop opening.

| Part | Header | Does |
|---|---|---|
| Choices | `recipe.h` | The four choices, and the `Shot` that decides a negative crystal for crystal |
| Emulsion | `emulsion.h` | Light to dye density (every crystal), the proof, density back to light |
| Guests | `guest.h` | The [bundled Linux renderer](../engine/README.md) offers Neon 640T, Helium 640T, Silver BW, Copper 200D and Xenon 100D. Set `DENSITY_GUEST` to override it. |
| Photo | `photo.h` | Pictures and camera RAW to the light of the scene; automatic exposure |
| Negative | `negativefile.h` | The density of every pixel, on disk for good |
| Printing | `printing.h` | Negative and adjustments to a picture; JPEG and TIFF |
| Closer | `closer.h` | Any spot of a negative down to its crystals: the dye they leave, or each one by itself |
| Room | `room.h` | Lines, clips, negatives, prints and the bin, in SQLite |
| Darkroom | `darkroom.h` | Ties them together: the queue on the graphics card, and what a frontend talks to |

The original crystal engine is `core/film/`: `docs/crystal.md` for the crystals, `docs/gold.md` and `docs/silver.md` for the
two films, `docs/paper.md` for the print. Pictures are linear sRGB with grey at .18 until they are printed; negatives are
dye density above base.

Build and test: `cmake -S . -B build/latent -G Ninja -DCMAKE_BUILD_TYPE=Release -DLUMEN_APP=OFF`, then
`ninja -C build/latent latent_parts` and `ctest --test-dir build/latent -R latent_`.
