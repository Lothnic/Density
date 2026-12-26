# density-lab: trying renderers against each other

```sh
make -C engine/native -j4                         # builds the renderer and engine/build/native/density-lab
lab=engine/build/native/density-lab
$lab renderers                                    # the names it knows: native, v0.1.1, v0.2.0, original
$lab develop photo.CR3 -r native --film all -o out/
$lab compare photo.CR3 -r v0.1.1 -r native -o out/
$lab bench test -r v0.2.0 -r native --runs 5
$lab bench test -r native -r fast=native,DENSITY_ENGINE_GRAIN=fast     # the same program with a setting
$lab compare test -r native -r mine=/path/to/density-engine            # any program
```

`DENSITY_ENGINE_GRAIN` is an example: what settings there are is up to the renderer. Without arguments it lists all options.

- **A renderer** is any program that answers `develop FILM STOPS SEED PHOTO OUT` as [guest.h](../../latent/guest.h) describes. `original` stands for
  Density's own films of `core/film`, which have no such program: it uses the `density` command and a room of its own that is deleted afterwards.
- **A photo** is a RAW, read where it is, a JPEG or PNG (needs `ffmpeg`; taken as it is, without the app's automatic exposure), or `test`.
- **`test`** is a made picture: 18 even patches, a ramp, lines and lamps. Only there `compare` can measure grain, patch by patch. The number of
  crystals follows the area of film, so its 6 MP take nearly as long as a photo of 24 MP and need a third of the memory.
- **`bench`** develops in turns, forwards and backwards, and shows the middle of the runs. `first` is when the first rows are there. A renderer that prints
  `stage: NAME = SECONDS` when `DENSITY_ENGINE_STAGES=1` has its steps listed; names with `- ` are parts of another step or run beside it.
- **`compare`** ends with 0 if all pictures are the same to the byte, else 1; 2 is wrong use, 3 a failure. `tone, 32 px` compares squares of 32 pixels, where grain
  averages out. Two seeds of one film differ there by about .25; more than that is another tone.
- **One at a time:** a lock in `/tmp` keeps two measurements from sharing the graphics card, and nothing starts without enough free memory. Put
  `density-lab alone` in front of any other command that uses the card.

Whether a renderer still gives the bytes of v0.1.1 in all corner cases is a matter for [compare.py](../compare/README.md).
