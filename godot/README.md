# Density's interface

A dark room with strings. What you hang on a day hangs on that day's string, and the older days hang behind it. One
photograph in front of you is all there is to do at a time: choose its film, develop it, print it, keep it. Everything it
knows and does comes from `../latent` through the node in `bridge/`; here is only what you see and touch.

Made for Godot 4.8. Build the bridge first (`bridge/README.md`), then:

```
godot --headless --path godot --import      # once per checkout
godot --path godot                          # photographs go to Pictures/Density
godot --path godot -- --folder=/some/room   # or to another folder
```

## Where things are

| | |
|---|---|
| `main.gd` | The app: the window, the words in its corners, what comes in, keys and wheel |
| `room.gd` `day_line.gd` `piece.gd` | The room, one day's string, and a clip with its film and print. Pictures are asked for and dropped here |
| `front.gd` | The piece in front: what can be done with it now, one `Mode` for each moment |
| `closer.gd` | Going closer to it, down to single crystals |
| `loupe.gd` `grains.gd` | The magnifier beside film that develops; single crystals, there and in the close-up |
| `shelf.gd` | The films: the chosen one with the others behind it, or all side by side, in groups by the light they are for (the start of their line in `films`) |
| `strip.gd` `press.gd` `easel.gd` `years.gd` | A choice as a strip of pictures, a word to press, cropping, the way to another year |
| `film.gd` `edge.gd` `spectrum.gd` | Shapes of the formats, what is printed on a film's edge, the lines of helium and neon |
| `look.gd` `motion.gd` | Every colour, typeface and measure; springs, and when to draw |
| `files.gd` | The computer's own windows for files |
| `shaders/` | Film and the stain that creeps over it, paper, clips and strings, the light of a negative, crystals |

Rules it keeps to:

- Photographs are the only bright thing on screen. Colour marks film (orange, black-and-white film grey) and paper (white), nothing else.
- What is shown is computed. A strip shows this photograph on that film, the crystals in the loupe are the negative's own.
- Nothing is drawn while nothing changes: what starts to move calls `Motion.wake()`.
- Nothing slow on the main thread: ask the darkroom for a picture on a channel, and wear it when it comes.
- Nobody loses work: leaving a print hangs it, taking down keeps it for 30 days, film in the developer goes on at the next
  start.

## Hands

| | In the room | In front of one |
|---|---|---|
| Wheel | a day back or forward; with Shift along the string | closer, at the pointer |
| Drag | along the string | moves the picture when closer |
| Click | brings it in front; on the empty clip: hang photographs | beside it: back to the room; on a neighbour: that one |
| Double click | | closer and back; on a strip: as it was |
| Arrows | along and back | the one beside it. While cropping: moves the crop, with Shift its right and lower edge |
| Click on the film | | shows all films; a click on the chosen one, Done or Escape puts them together again. The wheel goes one film further either way |
| Tab | to the words | to the strips and words; the arrows then choose on a strip |
| Enter | brings it in front | the main word: Develop, Print, Hang it, Save. With a frame around a word: that word; around the film: all films |
| Delete, Ctrl+Z | takes down, puts back | the same |
| Space | | print or negative |
| C | | before and after: the photo as it was taken beside its print, with a line to drag |
| Escape | leaves the bin | one step back |

Also F11 for the whole screen, Ctrl+O to hang, Ctrl+S to save, Page Up and Page Down for five days, Home for today. "All
days" shows every day there is on one scale.

## Tests

`tests/play.tscn` plays a list of steps with the events hands make and takes pictures; its first lines have the steps:

```
godot --path godot res://tests/play.tscn -- --play=steps.txt --out=pictures --folder=/a/copy/of/a/room
```

Its step `monkey` does things at random and looks after every few whether the room, the piece in front, the words and the
pictures still agree with what the darkroom knows. `tests/bridge.gd` checks the bridge (`bridge/README.md`).

## An app to pass on

With Godot's export templates installed: `godot --headless --path godot --export-release Linux /some/folder/density`. It
writes `density`, `libdensity.so` and `density-engine`. Keep them together and ensure both executables have execute permission.
Use [the packaging script](../scripts/package_density.sh) to create the Debian package and archive with system dependencies listed.
