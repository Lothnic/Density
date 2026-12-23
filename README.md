# Lumen Desk 0.2.14

Lumen Desk is a desktop photo and single-clip video editor with a C++20 rendering engine and a Qt 6 interface. This integration build combines the redesigned controls, Vulkan rendering, camera simulation and two zoomable workspaces. The [2.0 reference results](docs/2.0.md) describe compatibility with the Python renderer. The [crystal model](docs/crystal.md) remains experimental. Its granularity target is an estimate pending independent film measurements.

## Run

Download LumenDesk-0.2.14-x86_64.AppImage, make it executable and run it. `LumenDesk-0.2.14-x86_64.AppImage cli --help` runs the batch tool. The host needs a Vulkan loader (`libvulkan.so.1`) to use the GPU; without one, rendering runs on the CPU.

Workspaces: Library (Ctrl+L), Develop, Film Lab, Motion, Microscope and Deliver (Ctrl+E). Projects are 1.0's v5 `.lumen` files, and recipes and user stocks use the 1.0 formats.

### Startup and recovery

On Linux, Open uses the bundled Qt file picker. Opening a photo or video from the picker, a drop or the Library decodes the first preview in the background. The status bar shows the filename while it loads.

The welcome chart and the Films and Looks thumbnails run on CPU workers. When a photo or video opens, a worker selects the preview backend. The status bar displays the preview selection and can change from CPU to GPU after opening media.

If the window stops responding, launch with `--safe-mode` to use software drawing and CPU processing for that session. The 3D crystal views require hardware-accelerated Qt Quick and may be blank in this mode. Use the 2D microscope views instead. Run without this flag to restore automatic selection.

    APPIMAGE_EXTRACT_AND_RUN=1 ./LumenDesk-0.2.14-x86_64.AppImage --safe-mode

For diagnostics, `--check-startup` loads the welcome screen without opening a project, checks that the preview and film thumbnails finish, measures event-loop pauses and exits. On Linux, `--check-open` also clicks Open and loads the bundled test chart through the file picker. Both checks support `--safe-mode`.

## Inspect a photo

- In Develop or Film Lab, scroll over the point to enlarge, pinch, or use the − and + buttons. Drag to pan. Double-click toggles between fit and actual size (or a closer view for a small image). Ctrl+0 fits, Ctrl+1 selects 100%, and Ctrl+− / Ctrl++ zoom about the centre. The split view stays aligned. Stills up to 24 MP switch to the source when zoom exceeds preview detail. Larger files and video keep a labelled proxy.
- In Microscope, the frame locator and the sample have independent display zoom from 1× to 32×. Scroll or pinch, use the zoom buttons, drag to move and select Fit to reset. Click a point on the frame to change the sample. In the 3D Orbit view, drag to rotate and Ctrl-drag to pan. Display zoom preserves the sampled region and the scale bar tracks the view. Change the sample scale to compute finer details.

## Explore Gold 200

Select Harvest 200 and Physical film · Gold 200. Open Stock → More → Negative and scan and choose **Grain · crystal statistics**. Set Grain above zero under Texture. The CPU computes layer noise from the crystal population at each exposure, before the spectral scan. Development and film gauge determine the scale, so the manual grain scale control is disabled. The same option applies to previews and exports. Existing grades retain their original grain mode.

    build/rel/cli/lumen-cli render Test_chart.png result.png Stock=GOLD_200 Renderer=1 "Discrete sites=2" Grain=70 Seed=47

Use 2.1 or later to reopen grades with this new mode. The two older menu values remain 0 and 1. The [Gold 200 measurement guide](docs/gold-lab.md) covers controlled capture, independent roll evaluation, grain and edge measurements. The included test fixtures establish software behaviour only.

The [native Android camera](https://github.com/Lothnic/LumenCamera) supports photo and video capture. The separate Expo camera in `mobile/` is a preview-snapshot prototype.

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

The Python files in this tree are 1.0, kept as the reference renderer for the parity tests (tools/ref_*.py).

# Lumen Desk 1.0 (Python reference)

Desktop photo and single-clip video editor. The archive includes a Linux x86-64 native renderer, its C++20 and Vulkan sources, a physically modelled Gold 200 profile (shown as Harvest 200) and a numerical SDR test chart. Import your own .cube or Hald tables as additional film profiles.

## New camera processes

Open a photo or clip. Choose Film → Stock and use the first menu. Instant uses the Gold 200 table and your imported profiles. Physical selects Gold 200 automatically. Tube is a separate video process. The two new desktop processes use the CPU. The Vulkan benchmark below only applies to the earlier stock renderer.

- Physical · Gold 200 develops a three-layer negative and scans the result. Choose Grain · count developed sites for slower stochastic development. Choose Direct in Prints to see the scan without another print effect. The light temperature slider simulates an illuminant, so warmer light comes from lower kelvin values. Development time and temperature are virtual controls. Return to 6500 K, 100% and 38 °C for the reference settings.
- Tube · colour video keeps charge across frames. Open a clip and press Play to see the trails. Tube EV drives exposure, Traps controls charge retention, Beam controls the available read current and Fatigue affects temporary colour damage. A still has a single read. A fresh export starts from empty targets at the in point. Preview is sampled at 12 fps and may differ from full frame rate output.
- Harvest 200 in Instant is the faster proof: it samples Gold200_Physical_Preview.cube, baked from the default Physical settings. It cannot encode grain, reflections or frame history.

Batch examples

    sh batch.sh --physical-gold -o developed input.jpg
    sh batch.sh --tube -o tube_output clip.mp4

See Physical.md for modeling decisions and measurements. Projects for these modes should be opened in 0.4.0 or newer. 1.0 writes v5 projects; readers accept v1–5. Camera RAW files (DNG, CR2, CR3, NEF, ARW, RAF, ORF, RW2) open through rawpy with RAW exposure, temperature and tint controls. Android can create DNG originals on supported cameras.

## Launch on Linux

Extract the whole archive. Open a terminal in the CoreDesk folder and run

    sh run.sh --demo

The demo opens the built-in chart with Harvest 200 (Gold 200) and physical grain. Press B for the original. Open Texture → Inspect physical grain, choose 400%, and drag either pane. Toggle the amplified difference view to see the changed pixels. The inspection leaves your edit unchanged.

The scripts try python3 and then /usr/bin/python3 if imports are missing. To specify an interpreter use PYTHON=/path/to/python sh run.sh. Dependencies are Python 3.10+, PyQt5, NumPy, Pillow, SciPy, rawpy (camera RAW) and OpenColorIO (colour management). Install missing libraries in a virtual environment with python3 -m venv .venv, then .venv/bin/python -m pip install -r requirements.txt. Use PYTHON=.venv/bin/python sh run.sh. Install FFmpeg and ffprobe on PATH for video. FFmpeg needs H.264 and AAC support.

## Check your GPU

The lower right corner identifies the film renderer. Auto prefers a discrete Vulkan GPU, then an integrated one. If Vulkan only offers software rendering, Auto uses C++ on the CPU. It falls back to the Python reference if no compatible native library loads.

For an explicit CPU comparison against the hardware GPU run

    sh benchmark.sh --require-gpu --width 1920 --height 1080 --runs 5

The command stops if Vulkan does not select a hardware GPU. The initial run warms the shader. Timings include native film processing, host transfers and tiling. Other filters, media decode, UI and encoding are outside this measurement. Run sh check.sh for the current suite; Tests_1.0.0.txt records the release run. On the RTX 4060 Laptop GPU used to package 1.0.0, the 1920 × 1080 Gold 200 stage measured a 49.4 ms median (19.5 frames/s) against 424.3 ms on the CPU (C++20), with frame 0 repeated exactly and a maximum CPU/Vulkan difference of 0.05 of an 8-bit level. Only this GPU has been tested; other Vulkan GPUs, Windows and macOS are untested.

The render and encoding devices are independent. Select Auto H.264, NVIDIA NVENC or CPU x264 in the video controls. Auto probes a real NVENC encode and can restart with x264 if the hardware encoder fails. Explicit NVENC reports failure if unavailable. The footer shows the completed video's encoder. The GUI defaults to Auto. Batch defaults to x264 and honors LUMEN_ENCODER=auto, nvenc or x264. Video export also offers H.265 (NVENC or x265), ProRes 422 HQ and 4444 (.mov), DNxHR HQ and HQX (.mov) and AV1 (NVENC or SVT-AV1). Only codecs that pass a real one-frame encode at the clip size are listed. Before a video export a dialog shows the pixel format, bit depth, range, frame rate and audio choice. Batch takes --codec auto, nvenc, x264, h265, prores_hq, prores_4444, dnxhr_hq, dnxhr_hqx or av1. Frames are rendered as 8-bit RGB; 10-bit codecs do not add source precision.

## Desk layout

The header tabs switch workspaces: Library (imported folders, search, thumbnails and relink; Ctrl+L), Develop, Film Lab, Motion and Deliver. Tab collapses the sidebars, except while typing in a value field or once F6 has moved the keyboard into a panel; Escape returns to the photo. F1 or ? lists every shortcut. Each Film Lab module has Bypass (render it at its defaults, settings kept) and Reset; a control off its default shows a salmon square and its own reset button. Type a value into the field beside a slider to set it exactly.

For a clip, the ◇ button beside a slider sets a keyframe at the playhead; right-click it to cycle linear, ease-in-out and hold. Once a setting has keyframes, any change to it (slider, typed value, reset, preset or recipe) keys it at the playhead. Undo covers keyframe edits. Export and batch --project follow the keyframes; a bypassed module ignores them.

## Add new stocks

Start from Clean and choose Film → Stock → Add film profile. Try Delta100_study.cube as Black and white, ISO 100. This is a curve-based example. A measured scan match requires paired reference material.

## Make an edit

1. Open a photo or video with Ctrl+O or drop it onto the canvas. The Test chart button loads a new source. Save edits before changing sources.
2. Pick a film from Films on the left, where each one is shown on your photo (search, filter, star), or select a profile in Film → Stock. A new stock recipe starts with classic grain. Use Texture → Physical grain to activate the crystal simulation. Stock intensity blends the colour table. It leaves grain and optical effects independent. Isolate colour table resets the rest of the edit.
3. Explore Expired, Diffuse and Prints. See Film_Controls.md for ranges. Use Light for exposure and master or RGB curves. Drag the three interior points or adjust a selected point with the arrow keys. Color has eight selectable HSL bands. Expand the histogram to inspect the rendered preview.
4. Texture contains Grain ISO, grain scale, color grain, seed, dust, motion and framing. Auto ISO uses the stored model value, which can differ from the film name. Gate, 35 mm, Super 8 and Instant paper fit a center crop into the frame. Optics has halation, bloom, acutance, lens effects, light leaks and burns.
5. For a clip, scrub and set In and Out in seconds. Left and Right (or , and .) step one source frame, Shift+I and Shift+O go to In and Out, and the strip under the scrubber shows the audio waveform. Space plays a silent proxy targeting 12 fps. Export uses the source average frame rate and first audio stream when present. The preview may run slower while rendering.
6. Ctrl+Z and Ctrl+Shift+Z undo and redo grade settings. Trims are separate. Ctrl+S writes a v5 .lumen project that references the media by a path relative to the project, its absolute path and a fingerprint (size and SHA-256 of the first and last MiB). Readers accept v1–5. Older projects can render differently with the new engine. Opening tries the relative path, then the absolute one, and otherwise offers to relink the file, checking its fingerprint. A changed edit is snapshotted every 60 s (LUMEN_AUTOSAVE seconds, 0 disables) into LumenDesk/recovery in the user data folder, keeping the last five. Launching without arguments offers to restore an unsaved snapshot.
7. Ctrl+E exports PNG, JPEG, WebP, 16-bit TIFF, OpenEXR (half float, linear) or MP4 to a new path using a snapshot of the current grade. The dialog suggests a free name in the folder used last, and starts with JPEG or MP4 until you choose another format. TIFF and EXR take the unquantized float render unless dust, motion or a frame style is active. Clips can also export a PNG, TIFF or EXR sequence: frames named <name>_000123.ext appear in a new <name> folder once complete. Formats whose library is missing are not offered. Existing media outputs are protected. Outputs are published only when complete. Drives without hard links (FAT/exFAT, some network mounts) use an exclusive-create fallback.

## Batch processing

    sh batch.sh --list-presets
    sh batch.sh -o renders --preset "Kodak Gold 200" --physical --seed 42 Test_chart.png
    LUMEN_ENCODER=auto sh batch.sh -o graded --project edit.lumen photo.jpg clip.mp4

Batch uses only the grade from the project. Clip ranges can be supplied separately via --start and --end in seconds. Each input starts with the same seed. Use sh batch.sh --help for options.

## Recipes

Recipes stores a full look or selected modules (Stock, Light, Colour, Texture, Optics, Frames, Expired, Diffuse, Prints, Tube) as .lrecipe JSON. The browser previews the current image with each recipe, flags missing stocks, and applies through undo. Tick Preserve exposure and white balance to keep Exposure, Temperature and Tint. A module a recipe lists replaces that whole module; other modules stay. Starters live in recipes/, saved recipes in ~/.local/share/LumenDesk/recipes (LUMEN_RECIPE_DIR overrides).

    sh batch.sh -o out --recipe "Golden Summer" photo.jpg
    sh batch.sh -o out --project edit.lumen --recipe my.lrecipe --keep-exposure-wb photo.jpg

## Build and verify

A matching Linux system can use bin/liblumencore.so directly. To rebuild, install a C++20 compiler, CMake 3.18+, the Vulkan development files, Vulkan loader and glslangValidator. OpenMP is optional. The local build takes precedence over bin.

    sh build.sh
    sh check.sh
    sh python.sh test_core.py --require-vulkan

For a CPU-only build use LUMEN_VULKAN=OFF sh build.sh. Override the runtime path with LUMEN_BACKEND=auto, cpu, vulkan or python. Explicit Vulkan permits a software driver for verification. The Python path approximates halation with a glow and physical grain with variance-shaped procedural grain. Windows and macOS have no packaged binaries and have not been tested.

## Windows and macOS

Windows: install Python 3.10+ and the requirements, then double-click run.bat or run it from a terminal (set PYTHON to choose an interpreter). Put ffmpeg.exe and ffprobe.exe on PATH or in bin/. User profiles live under %LOCALAPPDATA%\LumenDesk (macOS: ~/Library/Application Support/LumenDesk). To cross-compile the CPU kernel from Linux, install MinGW-w64 once with sudo apt install mingw-w64, then run sh build_windows.sh; it writes bin/lumencore.dll. The loader tries liblumencore.so, liblumencore.dylib and lumencore.dll in build/ and bin/, and uses the Python path when none loads.

## Packaging

VERSION holds the release number. sh package.sh writes LumenDesk_<version>.zip next to this folder; OUT=dir changes the destination. It ships *.py, *.sh, *.md, *.cube, *.qss, recipes/, styles/, native sources and bin/liblumencore.so by pattern and refuses anything under _private_assets or resolving outside this folder. sh package_appimage.sh builds LumenDesk-<version>-x86_64.AppImage with a bundled CPython, requirements.txt and the native library; it downloads appimagetool and Python into SCRATCH (default /tmp/lumendesk-appimage) on first use. Host FFmpeg and Vulkan loader are used. sh package_windows.sh writes LumenDesk_<version>_windows.zip with run.bat and WINDOWS.txt, which explains the embeddable Python setup. lumen-desk.desktop and lumen-desk.svg are the desktop entry and icon.

## Scope

The editor handles one source and one continuous trim. Its interchange is 8-bit SDR RGB. 16-bit and float greyscale stills are scaled to 8 bits on load. It does not preserve HDR or retain alpha and EXIF. Camera RAW (DNG, CR2, CR3, NEF, ARW, RAF, ORF, RW2) is developed through rawpy. Color → Colour management sets the input space (sRGB, Rec.709, Display P3, Adobe RGB, linear, ACEScg) and the export space (sRGB, Rec.709, Display P3, Adobe RGB) through a built-in OpenColorIO config. Stills embed the matching ICC profile and MP4s carry primaries, transfer, matrix and range tags. The footer shows the active pair. The preview is sRGB. Variable frame rate clips are resampled. There is no multitrack timeline. Opening media and fetching playback frames still use the UI thread. The preview renders at proxy dimensions. Grain keeps the export's film scale and strength, but individual samples differ. The inspector uses photos up to 24 MP in native mode and 3 MP in Python mode at full resolution. Larger photos and videos use the labeled preview.

See Renderer.md for the model and accuracy limits.

## Built-in data

Everything in this package is original or derived from public datasheets (see Physical.md). Earlier internal builds carried third-party stock tables, parameters and shader-derived code whose distribution rights were never cleared. Those were moved out of the source tree and are not shipped. For local research only, set LUMEN_PRIVATE_ASSETS to a folder containing private_stocks.py and its tables to add them as extra stocks. Never package that folder. package.sh copies a pattern allowlist and refuses that folder.

## Built-in catalogue (Experimental)

The physical built-in is now listed as Harvest 200. Its stock_id stays GOLD_200, and the old preset name "Kodak Gold 200" still works in batch and scripts. The other 23 stocks are original parameter sets for the same negative and scanner model (catalogue.py), baked to 33³ cubes: Sitter 160 (portrait negative), Lamplight 500T (tungsten night, strong red halation), Clearwater 100 (daylight slide), Silverpoint 100 (fine-grain B&W), Monolith 250 (high-contrast monochrome cine), Attic 400 (warm expired negative) and Homereel 50 (Super 8 reversal). 0.2.14 adds sixteen:

- Colour negative: Sitter 400 and 800 (portrait), Atelier 160 (soft studio portrait), Cornershop 400 (consumer daylight), Skylight 250D (daylight cine), Neon 800T (tungsten without a halation backing, the strongest glow) and Crossbath 250 (cross-processed cine).
- Colour reversal: Softwater 100 (soft), Daytrip 100 (consumer), Rainforest 100 (vivid), Glacier 100 (cool) and Postcard 64 (mid-century).
- Instant: Parlour 640. B&W: Pewter 125, Graphite 400 and Newsprint 400.

Slide grain is scaled from published RMS granularity figures (7 to 10). Everything else is a design choice. They are virtual looks, not measurements of any commercial film. Run `python catalogue.py` to bake missing cubes. They work in Instant; Physical remains Harvest 200 only.
