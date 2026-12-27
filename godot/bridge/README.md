# The bridge

`latent::Darkroom` as the Godot node `Darkroom`, so that the interface is GDScript and nothing else. It decides nothing:
what every call does and costs is in `latent/darkroom.h`.

```
cmake -S . -B build/density -G Ninja -DCMAKE_BUILD_TYPE=Release -DLUMEN_APP=OFF -DDENSITY_APP=ON
ninja -C build/density density_bridge          # godot/bin/libdensity.so and density-engine on Linux x86-64
godot --headless --path godot --import         # once per checkout: Godot takes note of the library
```

The first line downloads godot-cpp once (10.0.1-stable, for Godot 4.8). The library is made for the computer it is built on:
it uses the system's OpenImageIO, LibRaw and so on. See the [renderer requirements](../../engine/README.md) for Linux. `scripts/package_windows_density.sh` builds the Windows package from Linux; tried under Wine only.

Tests: `ninja -C build/density density_lanes && build/density/godot/bridge/density_lanes` is the queue by itself (its first
lines say how to run it under the sanitizers); `godot --headless --path godot --script res://tests/bridge.gd` is everything,
in 20 seconds, on the graphics card. With `-DGODOT=<Godot 4.8>` both are in
`ctest --test-dir build/density -R density_`.

## In GDScript

```gdscript
var room := Darkroom.new()
add_child(room)                      # it answers from inside the tree, and closes when it leaves it
var trouble := room.open(folder)     # "" when all is well, else a sentence for the user: so everywhere below
```

Signals come on the main thread, in the node's turn of the frame: with `process_priority = -1`, before the others' `_process`.
A `Darkroom` that isn't open answers with empty things and with "No room is open."

**Dictionaries.** Ids are ints, paths absolute. A key left out of a recipe or an adjust means its default.

| | |
|---|---|
| recipe | `film`: 0 Helium, 1 Neon, 2 Neon 640T, 3 Helium 640T, 4 Silver BW, 5 Copper 200D, 6 Xenon 100D (`latent/guest.h`: 35 mm, not pushed); `exposure`: -2 to 2 stops; `format`: 0 Super 8, 1 35 mm, 2 medium; `push`: 0 to 2 |
| adjust | `brightness`, `contrast`, `warmth`: -1 to 1; `crop`: Rect2, 0 to 1 of the picture |
| clip | `id day place photo negative print ready look width height binned` |
| photo | `id name file width height captured meter kelvin` |
| negative | `id photo recipe ready width height crystals developed made` |
| print | `id negative adjust file small width height made` |
| work | `negative developing done crystals developed seconds_left finishing` |

**At once.** What is gone is `{}`.

```gdscript
open(folder) -> String               # closes the room that is open
is_open() -> bool
close()                              # stops developing, drops what waits, and waits for what runs: a second or two
films() -> Array                     # {film, name, line, offered, guest, grey}, by their number
lines() -> Array                     # {day, clips}
line(day) -> Array                   # of clips; so are the next three
clips_of_photo(id)   clips_of_negative(id)   bin()
clip(id)   photo(id)   negative(id)   print(id) -> Dictionary
pixel(negative) -> float             # um of film
choose(negatives, recipe) -> String
hang_beside(clip, recipe) -> Dictionary                 # {clip, trouble}
develop(negative) -> String          stop(negative)
take_down(clip) -> String            put_back(clip) -> String
busy(seconds)                        # on every input event while a hand moves something
work() -> Array                      # the first is on the graphics card
emerging() -> Dictionary             # {} when nothing is new since the last call, else
    # {negative, generation, image: RGBA8, newest: Rect2i}
soak(seconds) -> Image                   # L8, small: how far the developer shows in the film that emerged last, eased over
                                         # space and time so that tiles become a stain. null when nothing moves
```

**Later, with a signal.** One after the other in this order, except that a picture still to be hung lets the others pass,
and that `check` waits for nothing but close-ups.

```gdscript
hang(files, recipe)                  # hung(file, clip, trouble), for each file
print_clip(clip, adjust)             # printed(clip_asked, clip, trouble)
save(print, path, replace)           # saved(print, path, trouble); .tif and .tiff are TIFF, all else JPEG
check()                              # checked({ok, card, reason, seconds})

signal changed()                     # work() or emerging() have news, or a film ended: at most once a frame
signal ended(negative, how, text)    # 0 ready, 1 stopped, 2 failed: `text` says why. 3: the graphics card is lost, for this
                                     # program too: only a new start helps, the film stays blank. Comes before its `changed`
```

**Pictures.** All come as `picture(channel, image, trouble)`, RGBA8, or null with the trouble. Single ones have mipmaps,
strips and close-ups have none.

```gdscript
ask_proof(channel, negative, recipe, side)              ask_proofs(channel, negative, recipes, side)
ask_preview(channel, negative, adjust, side)            ask_previews(channel, negative, adjusts, side)
ask_negative(channel, negative, side)
ask_closer(channel, negative, x, y, pitch, width, height, adjust_or_null)
ask_file(channel, path, side)        # a JPEG, upright, never enlarged
ask_original(channel, photo, side)   # the photo as it was taken, whole, never enlarged
ask_grains(channel, negative, x, y, width, height, slice)   # comes as grains(channel, crystals, trouble)
forget(channel)
```

`side` is the long side of one picture; the plural ones give one strip, from left to right. A new `side` reads the photo or the
negative again, so ask for few different ones. With 24 megapixels that is .02 s for a JPEG, .15 s and up for RAW and .1 s for
a negative.

A channel is a place that shows one picture, so only its newest question counts:

- One that still waits is replaced by a newer one.
- One that is being worked on is **finished and delivered** when the newer one is about the same thing: the same call,
  negative, side and number of pictures. A 1600 px preview takes a frame, so a slider that is asked anew every frame would
  otherwise show nothing until it rests. The newest answer always comes last.
- Any other one, and every close-up, is stopped or thrown away. So is what `forget` names.

Previews (with `ask_negative`), proofs, close-ups, crystals, files and jobs each have their own thread, so a preview waits
only for other previews.

**Crystals.** `ask_grains` lists the single crystals of `width` x `height` um around (x, y), 0 to 1 of the picture, in the top
`slice` um of every layer, the deepest first; also where nothing is developed yet. They come as the buffer of a MultiMesh in
the plane with colours and custom data, 16 numbers each:

| | |
|---|---|
| 0 to 7 | the transform: only its place, um from the top left corner of the window asked for (3 and 7) |
| 8 to 11 | COLOR: dye (0 cyan, .5 magenta, 1 yellow), plate 1 or cube 0, thickness in um, a random number 0 to 1 that stays its own |
| 12 to 15 | INSTANCE_CUSTOM: size in um, angle, depth in the film 0 to 1, and what became of it: 1 light left a speck on it, + 2 developed, + 4 development has been here |
