# Density Engine on Linux

Density's private desktop build uses a third-party renderer from the supplied Android
package in the `co.aanalog` namespace. The renderer, film data and GPU shaders belong
to their original authors. The PC translator, host runtime and Density integration
are separate components. Keep the renderer out of release packages.

`vendor/libfilm.so` is the desktop translator's ARM64 input. Its seven Android JNI
exports have desktop labels and its log tag is Density. The instruction bytes and
shader data are unchanged. Use it only with the PC translator. The upstream binary
has SHA-256 `acd04e1fb2096dcb080982e8cb974d97969f7c8392561e575765540b9ebb8679`.
The Makefile verifies the digest of the desktop copy.

## Build and test

Use Linux x86-64-v3, Clang, GNU Make 4.3 or newer, Python 3, LLVM 18 tools, pkg-config,
LibRaw (libraw_r), Vulkan and zlib development packages. From the repository root, run

```sh
make -C engine -j2 check
```

An existing CMake build also exposes the explicit target `density-engine` on Linux x86-64.
It invokes the same Makefile. The default build and install targets leave this component out.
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

Set `DENSITY_GUEST="$PWD/engine/build/density-engine"` when launching Density for one session.
For a persistent selection, link `~/.config/density/guest` to the absolute path of that executable.
Set `DENSITY_GUEST=""` to use Density's built-in crystal films for one session.

The [film protocol](../latent/guest.h) uses numeric positions. Keep these stable for saved rooms.

| ID | Density label | Source film |
|---|---|---|
| 0 | Neon 640T | Liminal 640T |
| 1 | Helium 640T | Impossible 640T |
| 2 | Silver BW | Technoir BW |
