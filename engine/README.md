# Density Engine on Linux

Density develops photos on Linux using a native executable. The [translator](recompiler/)
generates C++ from ARM64 instructions. The [runtime](runtime/) handles Android calls
and Vulkan, and the [desktop interface](app/density_films.cpp) sends previews and
finished rows back to Density.

## Build input

`vendor/libfilm.so` comes from the supplied Android package in the `co.aanalog`
namespace. It contains the renderer, film data and GPU shaders. Its seven Android JNI
exports have desktop labels and its log tag is Density. The instruction bytes and
shader data are unchanged. Use it only with the PC translator. The upstream binary
has SHA-256 `acd04e1fb2096dcb080982e8cb974d97969f7c8392561e575765540b9ebb8679`.
The Makefile verifies the digest of the desktop copy.

## Build and test

The Linux desktop build includes the renderer by default. Both the Git checkout and source archives contain the required build input.

Use Linux x86-64-v3, Clang, GNU Make 4.3 or newer, Python 3, LLVM 18 tools, pkg-config,
LibRaw (libraw_r), Vulkan and zlib development packages. From the repository root, run

```sh
make -C engine -j2 check
```

On Linux x86-64, the CMake target `density-engine` invokes the same Makefile.
Building `density_bridge` copies the executable to `godot/bin`. Godot exports it beside
`libdensity.so` for both the Debian package and Linux archive.
Set `OBJDUMP` to the path of LLVM's llvm-objdump if needed.

The build checks the library digest, translates the ARM64 functions into C++ and links them
with the Android compatibility layer. The executable embeds the same library in read-only
memory for its constants and shaders. It needs the system libraries above at runtime.
It runs without an APK, a separate libfilm.so or the original development directory.

The translator reports potential register-use issues and uncertain jump table sizes during
analysis. These are diagnostics for this binary. The smoke test runs the executable alone
in a temporary folder and checks previews, all three renders and progressive row delivery.
It does not establish equivalence for every input or GPU.

## Use in Density

Density first checks `DENSITY_GUEST`. Set it to a renderer path to override the default,
or set `DENSITY_GUEST=""` to use the original crystal films for one session. When the variable
is unset, Density looks for `density-engine` beside the bridge. If the executable is missing,
it checks `$XDG_CONFIG_HOME/density/guest` (normally `~/.config/density/guest`).
If no films are available, Density offers its original Helium and Neon films.

The [film protocol](../latent/guest.h) uses the IDs below. Saved rooms add 2 to each ID because 0 and 1 belong to the original films.

| ID | Density label | Source film |
|---|---|---|
| 0 | Neon 640T | Liminal 640T |
| 1 | Helium 640T | Impossible 640T |
| 2 | Silver BW | Technoir BW |
