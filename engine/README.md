# Density Engine on Linux

`density-engine` develops photos on Linux for the five films Density offers. It is C++ and GLSL: the renderer is in
[native](native/), and the [desktop interface](app/density_films.cpp) sends previews and finished rows back to Density.

Where its film data and design come from, and what has to be settled before it is given to anyone outside, is in
[PROVENANCE.md](native/PROVENANCE.md).

## Build and test

Use Linux x86-64-v3, Clang, GNU Make 4.3 or newer, Python 3, pkg-config, glslangValidator, and the development packages of
LibRaw (libraw_r), Vulkan and zlib. From the repository root, run

```sh
make -C engine/native -j4 check     # engine/build/native/density-engine
```

On Linux x86-64, the CMake target `density-engine` invokes the same Makefile. Building `density_bridge` copies the
executable to `godot/bin`. Godot exports it beside `libdensity.so` for both the Debian package and Linux archive.

`check` first compares the table that turns film density into 8-bit values with the functions it stands for ([test_tone.cpp](test_tone.cpp)).

The smoke test runs the executable alone in a temporary folder and checks previews, all three renders and progressive row
delivery. The [comparison](compare/README.md) runs two renderers side by side: its pictures are those of v0.1.1 to the byte on
the PC it was made on (RTX 4060, driver 580.196.07).

[density-lab](lab/README.md) develops one photo with any renderers and shows how long they take and how the pictures differ.
Where the time goes, and what could make it faster: [performance.md](performance.md).

## Grain

`DENSITY_ENGINE_GRAIN` chooses how `develop` makes the grain. An unknown value ends with code 2.

| Value | |
|---|---|
| `exact`, or not set | Every crystal. The bytes of v0.1.1 |
| `fast` | Only the crystals that develop, from the same distributions ([developed.h](native/developed.h)): the same film, other grains. A cell's crystals also depend on its light, so two exposures of one photo have similar crystals, not the same |
| `statistics` | No crystals: what they give on average, and noise as strong, as coarse and as uneven as theirs, worked out from the film's coatings ([statistics.cpp](native/statistics.cpp)). For quick results, weak cards, and computers without one |

`density-engine pace` prints `pace SECONDS`, an estimate of how long this card needs for the crystals of a 36 x 24 mm frame. It takes
half a second. How long a photo really takes depends on its light too: crystals that develop take longer. Without a card it ends with code 1.

`make -C engine/native light-test` builds `engine/build/native/light-test`. It compares, bit by bit, the light that the card spreads with the whole
picture in its memory ([light_card.cpp](native/light_card.cpp)) with the light in blocks, which a card without room for that uses.
`DENSITY_ENGINE_LIGHT=blocks` forces the blocks; the smoke test develops every film both ways.

## Opened before it is asked for

`density-engine ready FILM PHOTO` opens the photo, starts the card, prints `ready` and waits for a line on stdin: `FILM STOPS SEED OUT`. Then it goes on
like `develop`, with the same bytes. The film may be another one than it was started with. It leaves after a minute, when stdin ends, or at once if the computer has less
than 600 MB free. The light of the scene waits in memory too if there is room for it: 900 MB and 16 bytes a pixel, 1.3 GB for 24 MP. While it waits, the
kernel ends it before other programs when memory runs out. Density starts one when a photo's strips are shown for choosing, and for the next photo in the queue
([guest.cpp](../latent/guest.cpp)). Of a JPEG, which the engine can't open, Density then writes the light first.

## Use in Density

Density first checks `DENSITY_GUEST`. Set it to a renderer path to override the default,
or set `DENSITY_GUEST=""` to use the original crystal films for one session. When the variable
is unset, Density looks for `density-engine` beside the bridge. If the executable is missing,
it checks `$XDG_CONFIG_HOME/density/guest` (normally `~/.config/density/guest`).
If no films are available, Density offers its original Helium and Neon films.

The [film protocol](../latent/guest.h) uses the IDs below. Saved rooms add 2 to each ID because 0 and 1 belong to the original films.

| ID | Density label |
|---|---|
| 0 | Neon 640T |
| 1 | Helium 640T |
| 2 | Silver BW |
| 3 | Copper 200D |
| 4 | Xenon 100D |

Xenon has the colours of a slide film: its dyes come from the crystals that light did *not* reach (`reversal` in [film.h](native/film.h)). A real
slide shows the picture itself; Density shows Xenon as a negative until it is printed, like its other films. `fast` grain knows only crystals that light has reached, so for Xenon it means `exact`.
