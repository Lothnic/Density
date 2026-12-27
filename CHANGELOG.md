# Density releases

## [0.3.0](https://github.com/Lothnic/Density/releases/tag/v0.3.0) · 27 December 2026

- Two films for daylight. **Copper 200D** is a warm colour negative with soft whites and visible grain. **Xenon 100D** has the colours of a slide film: deep, with clean whites and fine grain.
- Films now lie on a shelf. It shows the chosen one; click it to see your photograph on all five, sorted by the light they are for.
- See a print beside the photograph as it was taken: press **C** and drag the line.
- Neon, Helium and Silver develop about twice as fast as in 0.2.0, to the same picture. Prints are saved in the background.
- An AppImage for other Linux systems with glibc 2.35 or newer, and a first version for Windows, tried under Wine only.
- Density 0.2.0 can't open negatives on Copper or Xenon. Don't go back to it with a room that has some.

## [0.2.0](https://github.com/Lothnic/Density/releases/tag/v0.2.0) · 26 December 2026

- A new renderer, written in C++ and GLSL, develops Neon 640T, Helium 640T and Silver BW. The pictures are the same as in 0.1.1.
- Full-size RAW files develop 1.4 to 1.7 times as fast: a 24 MP photo takes 4 to 7 seconds instead of 7 to 11 on an RTX 4060 Laptop.

## [0.1.1](https://github.com/Lothnic/Density/releases/tag/v0.1.1) · 25 December 2026

- Both Linux downloads now include the renderer for Neon 640T, Helium 640T and Silver BW. The film picker offers these three by default on x86-64-v3 systems.
- Choose exposure on 35 mm film. Launch with `DENSITY_GUEST="" density` to use the original films with format selection, push development and crystal inspection.
- The desktop build compiles and exports the renderer alongside the bridge. Source archives include the renderer build input.

## [0.1.0](https://github.com/Lothnic/Density/releases/tag/v0.1.0) · 25 December 2026

First desktop release of Density for Linux x86-64.

- Hang RAW files and other photographs on a line for each day. Revisit earlier days and restore photos from the bin for 30 days.
- Preview Helium and Neon at different exposures. Choose Super 8, 35 mm or medium format and push development by up to two stops.
- Watch negatives develop and zoom in to inspect individual simulated crystals.
- Make multiple prints from one negative. Adjust brightness, contrast, warmth and crop, then export JPEG or 16-bit TIFF.
- Install the Ubuntu package or unpack the Linux archive. Both downloads include the Godot runtime and the darkroom bridge.

Density starts its own version sequence with v0.1.0. The [Lumen Desk archive](https://github.com/Lothnic/Density/tree/archive/lumen-desk) and [older releases](https://github.com/Lothnic/Density/releases/tag/v0.2.15) remain available.
