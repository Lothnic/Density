# Density

A desktop darkroom for Linux, with a first version for Windows. Hang a photograph on today's line, choose a film and watch the negative develop. Make as many prints as you like from the same negative.

[**Download Density v0.3.0**](https://github.com/Lothnic/Density/releases/tag/v0.3.0) · [First print](#your-first-print) · [Build from source](#build-from-source)

![Density showing a red maple leaf on 35 mm film, with the five films to choose from below it](docs/density/choose.png)

## Install

The bundled renderer needs an x86-64-v3 CPU. Developing photos requires a Vulkan 1.2 driver with 64-bit integer, floating-point and buffer atomic support. Density checks the graphics card when you first add a photograph.

### Ubuntu 26.04

Download the [Debian package](https://github.com/Lothnic/Density/releases/download/v0.3.0/density-darkroom_0.3.0_amd64.deb). In the folder where you saved it, run

```sh
sudo apt install ./density-darkroom_0.3.0_amd64.deb
density
```

You can also open **Density** from the desktop applications menu. To run without installing, extract the [Linux archive](https://github.com/Lothnic/Density/releases/download/v0.3.0/Density-0.3.0-linux-x86_64.tar.gz) and run `./density` inside it. Keep `density-engine` and `libdensity.so` beside the executable. The archive needs the same system libraries, listed in its `README.txt`.

### Other Linux systems

Download the [AppImage](https://github.com/Lothnic/Density/releases/download/v0.3.0/Density-0.3.0-x86_64.AppImage), allow it to run and open it. It brings its libraries and needs glibc 2.35 or newer.

```sh
chmod +x Density-0.3.0-x86_64.AppImage
./Density-0.3.0-x86_64.AppImage
```

### Windows, a first version

Unpack the [zip file](https://github.com/Lothnic/Density/releases/download/v0.3.0/Density-0.3.0-windows-x86_64.zip) and start `Density.exe`. It is for Windows 10 (1903) or newer and has been tried under Wine only, not on a Windows PC. It isn't signed, so Windows may warn you the first time.

## Your first print

1. **Hang a photo.** Drop a RAW or JPEG into the room, or press **Ctrl+O**. Density copies it into the room and leaves the original file untouched.
2. **Choose a film.** Click the film to see your photograph on all five. Start with automatic exposure and compare the previews.
3. **Develop.** Watch the image emerge. To compare two looks, use **Try another film** to put a second version beside the first.
4. **Print.** Adjust brightness, contrast, warmth and crop. Press **Hang it** to keep the print, then **Save** to export a JPEG or 16-bit TIFF.

Scroll to travel between days in the room or zoom into the photograph in front of you. Press **Space** to compare a print with its film, or **C** to compare it with the photograph as it was taken. **Ctrl+Z** puts a photo back after you take it down. [All controls](godot/README.md#hands)

Density keeps the room in **Pictures/Density** by default. Close Density and back up that entire folder, including `library.db`, originals, negatives and prints. To open a separate room, run `density -- --folder=/path/to/room`.

### The five films

| Film | For | Look |
|---|---|---|
| **Neon 640T** | Night and lamps | A red glow around lights |
| **Helium 640T** | Night and lamps | A blue glow around lights |
| **Copper 200D** | Sun and open shade | Warm and natural, soft whites, visible grain |
| **Xenon 100D** | Sun and open shade | The colours of a slide film: deep, with clean whites and fine grain |
| **Silver BW** | Any light | Hard and deep black and white |

All five use 35 mm. Every crystal in the frame is worked out, about 7 to 12 billion. A photograph takes 2 to 11 seconds on an RTX 4060 Laptop: the crystals that show in the end take the time, so it depends on the film and on the light in the picture. Copper and Xenon are made from curves that Kodak publishes for two of its films ([how](tools/films/README.md)). They have not been compared with a real roll.

### Using the original films

All downloads include the [five-film renderer](engine/README.md). Density uses it automatically. Existing negatives and prints remain available. For the original Helium and Neon films, start Density with `DENSITY_GUEST="" density` (or `DENSITY_GUEST="" ./density` in the archive). Those films support Super 8, 35 mm, medium format, push development and the crystal loupe.

## Build from source

Use Godot 4.8, a C++20 compiler, CMake 3.24 or newer and Ninja. On Ubuntu, install the native build dependencies with

```sh
sudo apt install build-essential cmake ninja-build pkg-config python3 clang glslang-tools \
  libvulkan-dev libopenimageio-dev libopencolorio-dev liblcms2-dev libraw-dev \
  libjpeg-dev libsqlite3-dev libssl-dev libzstd-dev zlib1g-dev nlohmann-json3-dev \
  libavcodec-dev libavformat-dev libavfilter-dev libavutil-dev libswscale-dev \
  libswresample-dev libwebp-dev
```

With `godot` on your PATH, run these commands from the repository root. CMake fetches the pinned Godot C++ bindings on the first build. Building the Linux x86-64 bridge also builds the renderer with GNU Make 4.3 or newer.

```sh
cmake -S . -B build/density -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DLUMEN_APP=OFF -DDENSITY_APP=ON -DGODOT="$(command -v godot)"
cmake --build build/density --target density_bridge density_lanes latent_parts -j4
godot --headless --path godot --import
DENSITY_GUEST="" ctest --test-dir build/density -R '^(density_|latent_)' --output-on-failure
godot --path godot
```

To make the Debian package and the archive, install the matching Godot export templates, `dpkg-dev` and `desktop-file-utils`, then run [`scripts/package_density.sh`](scripts/package_density.sh). It reads the version from [the Godot project](godot/project.godot) and writes both downloads and `SHA256SUMS` to `build/releases/`. [`scripts/package_appimage.sh`](scripts/package_appimage.sh) makes the AppImage, and [`scripts/package_windows_density.sh`](scripts/package_windows_density.sh) the Windows package from Linux; the first lines of each say what it needs.

### Project guides

- [Interface](godot/README.md) and [Godot bridge](godot/bridge/README.md)
- [Darkroom and storage](latent/README.md), [film simulation](docs/crystal.md) and [printing](docs/paper.md)
- [Renderer build, film IDs and overrides](engine/README.md)
- [Release history](CHANGELOG.md) · [Earlier Lumen Desk documentation](https://github.com/Lothnic/Density/blob/archive/lumen-desk/README.md)

---

Screenshot credit: *Red Acer* by mendhak, from Ubuntu's wallpaper collection. The photo is shown processed in Density. The screenshot is available under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).
