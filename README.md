# Density

Density is a desktop darkroom. Hang a photo on today's line, choose a film and exposure,
then develop the negative, print it and save the result.

Start with the [Godot build instructions](godot/bridge/README.md) and
[desktop interface guide](godot/README.md). The [darkroom backend](latent/README.md)
handles photos, negatives and prints. The [optional Linux renderer](engine/README.md)
is a separate build target for private use.

## Earlier releases of Lumen Desk

The instructions below cover Lumen Desk 0.2.15. Its last development branch is
[`archive/lumen-desk`](https://github.com/Lothnic/Density/tree/archive/lumen-desk).

Lumen Desk is a desktop photo and single-clip video editor with a C++20 rendering engine and a Qt 6 interface. This integration build combines the redesigned controls, Vulkan rendering, camera simulation and two zoomable workspaces. It was ported from a Python app, Lumen Desk 1.0, whose saved results still check the engine ([details](docs/2.0.md)). The Python source is at tag `v1.0.0`. The [crystal model](docs/crystal.md) remains experimental. Its granularity follows the published curves of another ISO 200 colour negative, pending measurements of the film itself.

## Run

Download LumenDesk-0.2.15-x86_64.AppImage, make it executable and run it. `LumenDesk-0.2.15-x86_64.AppImage cli --help` runs the batch tool. The host needs a Vulkan loader (`libvulkan.so.1`) to use the GPU; without one, rendering runs on the CPU.

Workspaces: Library (Ctrl+L), Develop, Film Lab, Motion, Microscope and Deliver (Ctrl+E). Projects are 1.0's v5 `.lumen` files, and recipes and user stocks use the 1.0 formats.

### Startup and recovery

On Linux, Open uses the bundled Qt file picker. Opening a photo or video from the picker, a drop or the Library decodes the first preview in the background. The status bar shows the filename while it loads.

The welcome chart and the Films and Looks thumbnails run on CPU workers. When a photo or video opens, a worker selects the preview backend. The status bar displays the preview selection and can change from CPU to GPU after opening media.

If the window stops responding, launch with `--safe-mode` to use software drawing and CPU processing for that session. The 3D crystal views require hardware-accelerated Qt Quick and may be blank in this mode. Use the 2D microscope views instead. Run without this flag to restore automatic selection.

    APPIMAGE_EXTRACT_AND_RUN=1 ./LumenDesk-0.2.15-x86_64.AppImage --safe-mode

For diagnostics, `--check-startup` loads the welcome screen without opening a project, checks that the preview and film thumbnails finish, measures event-loop pauses and exits. On Linux, `--check-open` also clicks Open and loads the bundled test chart through the file picker. Both checks support `--safe-mode`.

## Inspect a photo

- In Develop or Film Lab, scroll over the point to enlarge, pinch, or use the − and + buttons. Drag to pan. Double-click toggles between fit and actual size (or a closer view for a small image). Ctrl+0 fits, Ctrl+1 selects 100%, and Ctrl+− / Ctrl++ zoom about the centre. The split view stays aligned. Stills up to 24 MP switch to the source when zoom exceeds preview detail. Larger files and video keep a labelled proxy.
- In Microscope, the frame locator and the sample have independent display zoom from 1× to 32×. Scroll or pinch, use the zoom buttons, drag to move and select Fit to reset. Click a point on the frame to change the sample. In the 3D Orbit view, drag to rotate and Ctrl-drag to pan. Display zoom preserves the sampled region and the scale bar tracks the view. Change the sample scale to compute finer details.

## Explore Gold 200

Select Harvest 200 and Physical film · Gold 200. Open Stock → More → Negative and scan and choose **Grain · crystal statistics**. Set Grain above zero under Texture. The CPU computes layer noise from the crystal population at each exposure, before the spectral scan. Development and film gauge determine the scale, so the manual grain scale control is disabled. The same option applies to previews and exports. Existing grades retain their original grain mode.

    build/rel/cli/lumen-cli render Test_chart.png result.png Stock=GOLD_200 Renderer=1 "Discrete sites=2" Grain=70 Seed=47

**Develop film**, the button at the bottom right of every open photo, goes further: it develops each crystal of the negative, over 70 billion for 35 mm, while you watch. The negative fills in as its tiles finish, a loupe shows the dye clouds of the tile at hand, and the card counts the crystals and the time left. Then the negative turns into the photo, and exporting it writes that picture at once. This takes about half a minute on a laptop RTX 4060 and far longer without a capable graphics card. The button selects Physical film · Gold 200 with **Grain · every crystal**, the only film with a crystal model, and Undo brings the earlier film back; with that option an export develops the negative too, and shows it under Deliver. Previews and video use the crystal statistics. See [the crystal engine](docs/crystal.md#every-crystal).

Use 2.1 or later to reopen grades with this new mode. The two older menu values remain 0 and 1. The [Gold 200 measurement guide](docs/gold-lab.md) covers controlled capture, independent roll evaluation, grain and edge measurements. The included test fixtures establish software behaviour only.

The [native Android camera](https://github.com/Lothnic/LumenCamera) supports photo and video capture. The phone app in `mobile/` (Expo) develops photos with this same C++ engine. An APK is on the releases page.

## Build from source

Needs CMake, Ninja, a C++20 compiler (built with GCC 15), Qt 6.12 with Quick, QuickControls2, Quick3D, ShaderTools and Multimedia, plus OpenImageIO, OpenColorIO, LibRaw, LittleCMS, FFmpeg and Vulkan headers with glslangValidator. If nlohmann-json and SQLite are not installed, CMake fetches them.

    cmake -S . -B build/rel -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.1/gcc_64
    cmake --build build/rel
    (cd build/rel && QT_QPA_PLATFORM=offscreen ctest -j6)
    build/rel/app/lumendesk
    sh scripts/package_linux.sh     # AppImage + smoke test

Tests_2.0.0.txt records the earlier 2.0 release run.

## GPU

Vulkan compute accelerates input conversion, tone, optics, ageing, the Gold renderer, film, damage, prints, texture, the crystal engine and Tube. Tube retains target charge across video frames and can resume on the CPU if a device operation fails. Frame borders run on the CPU. The CPU is also the fallback for unavailable hardware or unsupported buffers. Set `LUMEN_BACKEND=auto|cpu|vulkan` for export. See [GPU design](docs/gpu.md) and [benchmarks](docs/performance.md).

Earlier RTX 4060 Laptop GPU measurements used a Ryzen 7 7840HS. These medians predate the new Tube path and crystal statistics mode.

| Measurement | Target | 2.0.0 | GPU port |
|---|---|---|---|
| 1080p preview, Film Lab default | 30–60 fps | 27 ms, 37 fps | 13 ms, 78 fps |
| 1080p preview, grain + halation | 30–60 fps | 61 ms, 16 fps (misses the target) | 26 ms, 39 fps |
| 4K clip, 1280 px proxy playback | 24–30 fps | 28 fps | 63 fps |
| Slider change to updated preview | < 100 ms | about 40 ms | about 14 ms |
| 24 MP still export, JPEG | — | 2.6 s | 2.0 s |

Only this GPU has been tested. The Windows build files (CMakePresets.json, vcpkg.json, scripts/package_windows.ps1) have never been run, and macOS has notes only (docs/2.0.md, Packaging).

## Known gaps

- Gold 200 does not yet refuse a non-Harvest stock, as 1.0 does.
- The scheduler's cached preview path (`Renderer::submit`) is slower than a direct render for early settings, so the viewer does not use it yet.
- H.264 export from a rotated source is not byte-identical to 1.0, though the YUV input, encoder options and headers match. The cause is unknown.
- Review stopped after the planned three rounds (29, 19 and 17 findings). Every round-3 finding is fixed except the H.264 item above, but no round came back clean.

## Camera processes

Open a photo or clip and pick a process in the first menu of Film stock.

- **Stock profile** uses the built-in films and the profiles you import.
- **Physical film · Gold 200** develops a three-layer negative and scans the result. Choose Grain · count developed sites for slower stochastic development, and Direct in Print and scan to see the scan without another print effect. Light (K) simulates an illuminant, so warmer light comes from lower values. Return to 6500 K, 100% and 38 °C for the reference settings.
- **Tube** is colour video that keeps charge across frames. Open a clip and press Play to see the trails. Tube EV drives exposure, Traps controls charge retention, Beam controls the available read current and Fatigue affects temporary colour damage. A still has a single read. A fresh export starts from empty targets at the in point.

The Harvest 200 stock profile is the faster proof of the physical film: a table baked from its default settings. It cannot encode grain, reflections or frame history. See [Physical.md](Physical.md) for modelling decisions and measurements.

## Make an edit

1. Open a photo, camera RAW or video with Ctrl+O, or drop it onto the canvas. Save edits before changing sources.
2. Pick a film from Films on the left, where each one is shown on your photo (search, filter, star). Texture → Grain adds grain. Intensity blends the colour table and leaves grain and optical effects alone. To use your own .cube or Hald image, choose Add film profile; Delta100_study.cube is an example to try as Black and white, ISO 100.
3. Explore Expired film, Diffusion and Print and scan. [Film controls](docs/film-controls.md) explains each range. Light has exposure, tone and RGB curves; Colour has eight bands.
4. Texture also holds dust, motion and frames (gate, 35 mm, Super 8, instant paper). Optics has halation, bloom, acutance, lens effects, light leaks and burns.
5. For a clip, use Motion to scrub and set In and Out. Space plays a 12 fps proxy, Left and Right step a frame. The ◇ beside a slider sets a keyframe at the playhead; right-click it to cycle linear, ease-in-out and hold.
6. Ctrl+Z and Ctrl+Shift+Z undo and redo. Ctrl+S writes a `.lumen` project that points at the media by relative path, absolute path and fingerprint; if the file has moved you can relink it. An unsaved edit is kept every 60 s (`LUMEN_AUTOSAVE` seconds, 0 disables), the last five are kept, and the next launch offers to restore it.
7. Ctrl+E exports photos as JPEG, PNG, WebP, 16-bit TIFF or OpenEXR, and clips as H.264, H.265, ProRes, DNxHR, AV1 or an image sequence. Only formats that work on your machine are listed. Existing files are never replaced.

B shows the original, Tab hides the side panels, and F1 or ? lists every shortcut.

## Recipes

A recipe stores a full look or selected modules as `.lrecipe` JSON. The Looks list previews each one on your photo, flags missing films and applies through undo. Tick Keep my exposure and white balance to keep those. Starters live in `recipes/`, saved ones in `~/.local/share/LumenDesk/recipes` (`LUMEN_RECIPE_DIR` overrides).

## Batch processing

    ./LumenDesk-0.2.15-x86_64.AppImage cli --list-presets
    ./LumenDesk-0.2.15-x86_64.AppImage cli -o renders --preset "Harvest 200" --physical --seed 42 photo.jpg
    ./LumenDesk-0.2.15-x86_64.AppImage cli -o graded --project edit.lumen photo.jpg clip.mp4
    ./LumenDesk-0.2.15-x86_64.AppImage cli -o out --recipe "Golden Summer" --keep-exposure-wb photo.jpg

From a source build, use `build/rel/cli/lumen-cli` with the same options. Batch takes only the grade from a project; give clip ranges with `--start` and `--end` in seconds. Video uses x264 unless `LUMEN_ENCODER=auto` or `nvenc` is set, and `--codec` picks another format. `--help` lists everything.

## Scope

The editor handles one source and one continuous trim, in 8-bit SDR RGB. It does not preserve HDR, alpha or EXIF. Colour → Colour management sets the input space (sRGB, Rec.709, Display P3, Adobe RGB, linear, ACEScg) and the export space (sRGB, Rec.709, Display P3, Adobe RGB); the preview is sRGB. Variable frame rate clips are resampled. Preview grain keeps the export's film scale and strength, but individual samples differ. See [the renderer notes](docs/renderer.md) for the model and its limits.

## Built-in films (Experimental)

Everything in this package is original or derived from public datasheets (see Physical.md). The physical film is listed as Harvest 200; the old name "Kodak Gold 200" still works in projects and batch. The other 23 are original parameter sets for the same negative and scanner model, baked to 33³ tables:

- Colour negative: Sitter 160, 400 and 800 (portrait), Atelier 160 (soft studio portrait), Cornershop 400 (consumer daylight), Attic 400 (warm, expired), Skylight 250D (daylight cine), Lamplight 500T (tungsten night, strong red halation), Neon 800T (tungsten without a halation backing, the strongest glow) and Crossbath 250 (cross-processed cine).
- Colour reversal: Clearwater 100 (daylight), Softwater 100 (soft), Daytrip 100 (consumer), Rainforest 100 (vivid), Glacier 100 (cool), Postcard 64 (mid-century) and Homereel 50 (Super 8).
- Instant: Parlour 640.
- B&W: Silverpoint 100 (fine grain), Monolith 250 (high-contrast cine), Pewter 125, Graphite 400 and Newsprint 400.

Slide grain is scaled from published RMS granularity figures (7 to 10). Everything else is a design choice. They are virtual looks, not measurements of any commercial film.

## Calibration tools

`tools/calibration/` holds small Python tools that compare the model with real film scans and bake the film tables. The app and its build do not use them.

    python3 -m venv .venv && .venv/bin/pip install -r tools/calibration/requirements.txt
    .venv/bin/python tools/calibration/catalogue.py      # bake missing film tables
    .venv/bin/python tools/calibration/gold_lab.py --help # see docs/gold-lab.md
