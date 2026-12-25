# Density Engine on Linux

`density-engine` develops photos on Linux for the three films Density offers. It is C++ and GLSL: the renderer is in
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

The smoke test runs the executable alone in a temporary folder and checks previews, all three renders and progressive row
delivery. The [comparison](compare/README.md) runs two renderers side by side: its pictures are those of v0.1.1 to the byte on
the PC it was made on (RTX 4060, driver 580.196.07).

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
