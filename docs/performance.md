# Performance

Measured with `tools/bench.cpp` (target `bench`, Release, `-O3`) on the development laptop: AMD Ryzen 7
7840HS (8 cores, 16 threads), 14 GB RAM, NVIDIA GeForce RTX 4060 Laptop GPU (driver 580), Vulkan.
The desktop and a browser were running (load average 2-4), so single runs vary by about 10-20 %.

    build/next/bench [--work DIR] [preview|stages|playback|slider|export|crystal ...]

Inputs are generated once with the `ffmpeg` CLI into `DIR` (default `/tmp/lumen-bench`): `testsrc2`
frames at 1920x1080 and 6000x4000 (PNG) and a 4 s 3840x2160 24 fps H.264 clip. Run one section per
process to read its own peak RSS. Looks: "Film Lab default" is a stock picked in Film Lab and nothing
else (main.Desk: defaults + Stock, Camera 0) on Gold 200; "grain + halation" is the Gold 200 stock look
(stock_recipe: Grain 32, Size 4, Halation and Bloom from the stock) with physical grain and Chroma 40.

What each section times:

- `preview`: the viewer's path (`app/viewer.cpp`): `Graph::run` + 8-bit encode of a 1920x1080 frame, a
  new film exposure per frame, on the Vulkan device and on the CPU.
- `playback`: `VideoDecoder` on the 4K clip at the proxy width (720 = the app's playback width, and 1280),
  24 fps, `Graph::run` per frame with span 3840 (grain + halation), unthrottled.
- `slider`: a 24 MP still's 1300x950 preview proxy (main.Desk), one setting changed per step: `Graph::run`
  (what the viewer runs today) and `Renderer::submit` with the stage cache, submit to ready.
- `export`: `exportMedia` of the 24 MP still to JPEG and 16-bit TIFF.
- `crystal`: Microscope `inspect` (Render mode) of a 256 px view at 1x and 4x zoom on the 24 MP frame.
- `stages`: each graph stage on its own (profiling aid; no perf counters on this machine).

## After 0.2.14: whole-app pass

`bench movie|export|open` and `tools/appbench.cpp` (the real interface, offscreen; no argument = launch), old and
new builds on the same machine, p50.

| Path | 0.2.14 | Now | |
|---|---|---|---|
| 4K video export, per frame (NVENC) | 258-262 ms | 77 ms | 3.4x |
| 1080p video export, per frame | 47-49 ms | 18 ms | 2.6x |
| 4K x264 export, peak memory | over 3.5 GB (killed) | 3.50 GB | |
| Slider, 24 MP photo fitted | 21-23 ms | 10 ms | 2.2x |
| Slider, 24 MP at 100 %, sharp picture | 1118-1374 ms | 475 ms, 120 of it a pause | 2.4-2.9x |
| Interface work per slider step | 14 ms | 1.5 ms | 9x |
| Launch: models, interface, first frame | 1430 ms | 450 ms | 3.2x |
| 24 MP JPEG / 16-bit TIFF export | 2032 / 1832 ms | 520 / 899 ms | 3.9x / 2.0x |
| Opening a 24 MP JPEG / PNG / RAW | 391 / 588 / 1384 ms | 262 / 351 / 792 ms | 1.5-1.7x |
| Films panel after an edit (wait + thumbnails) | 300 + 148-194 ms | 100 + 102 ms | 2.2-2.4x |
| 1080p grain + halation, no GPU | 388-445 ms | 175 ms | 2.2-2.5x |
| 1080p grain + halation, Vulkan | 24.4 ms | 20.9 ms | 1.2x |

- Frames stay 8-bit (`Rgb8`) from the decoder to the encoder and the viewer; `graph::run8` packs and unpacks
  on the device, so a transfer is a quarter of the size.
- The film blurs run in shared memory (`blur.comp`). Video export decodes, renders and encodes on three threads.
- Zoomed in, the viewer shows the proxy at once and the sharp picture after a 120 ms pause.
- Pages and film modules are built on first visit. The first visit of a page costs 20-200 ms, once.
- The CPU film stage streams rows through ring buffers instead of whole tiles; resizing no longer transposes.
- `.cube` files: plain numeric rows take an exact short path, anything else the full parser.
- CPU output is bit-identical to 0.2.14; GPU parity stays within `docs/gpu.md`.

Tried and dropped: an OpenMP thread count per calling thread (no gain), a pipeline cache file (drivers keep one).

### Phone (Redmi Note 11S 5G, `tools/phonebench.cpp`, 2560x1920)

Old and new run in turn; the phone was asleep, at about half its clock, so times are high and vary.

| Path | 0.2.14 | Now | |
|---|---|---|---|
| Engine: film, grain, halo | 1710-1769 ms | 508-729 ms | 2.4-3.4x |
| Engine: with exposure and bloom | 2410-2720 ms | 944-1003 ms | 2.6-2.7x |
| Turning the photo upright | about 145 ms | 8-16 ms | 9-18x |
| Reading the 24 film tables | 1078-1385 ms | 138-197 ms | 7-8x |
| In the app: launch until its code runs | 4.5-5.5 s (development build) | 0.42-0.58 s (release build) | about 10x |
| In the app: a 5 MP photo, load to saved | 2.24-2.32 s | 1.39 s (one shot, the first after launch) | 1.6x |

In the app the camera is on about 1 s after the tap (0.91-1.36 s), and 4 MP photos take 0.80-0.82 s. The live
viewfinder shares the processor with the engine, so photos take longer than in `phonebench`. The app logs each
one: `adb logcat -s Lumen`.

The phone build (`LUMEN_LITE`) computes wide halos at reduced size and uses `core/fastpow.h` curves. It may
differ from the desktop by one 8-bit level (`tests/test_develop.cpp` allows no more; 0.08 % of values do).
Its own GPU was not used: a two-core Mali-G57 is not clearly faster than the eight CPU cores for these blurs.

## 2.1.3: CPU-bound paths

RTX 4060 Laptop, 1080p frames and a 24 MP source, ms (median). Output: CPU paths and frame borders are
bit-identical to 2.1.2; GPU parity is in `docs/gpu.md` and `docs/crystal.md`.

| Path | 2.1.2 | 2.1.3 | |
|---|---|---|---|
| Library scan, 12 JPEGs of 24 MP | 9518 | 246 | 39x |
| Gold, crystal statistics, 1080p | 1367 | 21 | 66x |
| Gold, discrete sites, 1080p | 7725 | 142 | 54x |
| Microscope 1x (Vulkan) | 4291 | 347 | 12x |
| Microscope 4x (Vulkan) | 507 | 44 | 12x |
| Microscope 16x (Vulkan) | 264 | 15 | 17x |
| Microscope 64x (Vulkan) | 778 | 17 | 45x |
| Microscope 4x (CPU) | 7000 | 1535 | 4.6x |
| Gold on the CPU, 1080p | 1417 | 349 | 4.1x |
| Frame borders, 1080p | 139-296 | 44-79 | 3-4x |

Ordinary previews and exports (no frame border, no Gold grain option) are unchanged.

- Crystal engine: float-first decisions with a double fallback, one GPU invocation per cell, and a shared
  frame instead of a copy per request. The CPU path uses one strip of rows per thread.
- Gold's discrete sites and crystal statistics run in `gold.comp`; Gold's CPU loops are parallel.
- `FrameStage` keeps its masks between frames of the same size and settings.
- Library scans index on up to 8 threads; JPEG thumbnails decode at reduced size (`decodeReduced`). Other
  stills and videos decode one at a time, because a full decode takes hundreds of MB.

## GPU port: v2.0.0 against branch `gpu`

Before: tag `v2.0.0`, built from `git archive` in its own build tree. Middle: `50438fa` (the GPU lanes
merged, before this pass). After: this commit. Same machine and inputs, `bench --work build/bench`, one
section per process, load average 1-6 (other work on the desktop), p50 (fps). Output is unchanged: the
full ctest (48 entries, every 1.0 parity test and every GPU-vs-CPU parity test) passes on the RTX 4060 and
with no Vulkan device (CPU fallback).

| Measurement | Target | v2.0.0 | 50438fa | This commit |
|---|---|---|---|---|
| 1080p preview, Film Lab default, Vulkan | 30-60 fps | 26.8 (37) | 26.7 (37) | **12.8 (78)** |
| 1080p preview, grain + halation, Vulkan | 30-60 fps | 61.2 (16) | 38.8 (26) | **25.9 (39)** |
| 1080p preview, Film Lab default, CPU | | 26.2 | 27.2 | 24.6 |
| 1080p preview, grain + halation, CPU | | 319 | 326 | 319 |
| 4K clip, 720 px proxy, render / decode + render | 24-30 fps | 7.0 / 9.7 (104) | 4.3 / 7.5 (133) | **3.8 / 6.7 (150)** |
| 4K clip, 1280 px proxy, render / decode + render | 24-30 fps | 31.3 / 35.9 (28) | 13.8 / 18.7 (54) | **11.1 / 16.0 (63)** |
| Slider, Exposure / Saturation / Halation (Graph) | < 100 ms | 35 / 39 / 43 | 17 / 18 / 17 | **14 / 14 / 14** |
| Slider, same keys (Renderer, cached) | < 100 ms | 84 / 19 / 82 | 29 / 28 / 23 | 26 / 27 / 19 |
| 24 MP still export, JPEG / TIFF 16-bit (ms) | | 2619 / 2343 | 2111 / 1991 | **2008 / 1858** |
| Peak RSS: preview / playback / slider / export (MB) | | 394 / 819 / 923 / 1765 | 412 / 770 / 1392 / 1881 | 412 / 761 / 1379 / 1881 |

`bench stages`, 1080p, ms. On Vulkan each stage runs alone on its own resident frame, so its time
includes one upload and one download (about 7 ms at 1080p); in a graph the frame stays on the device.

| Stage | v2.0.0 Vulkan | CPU | This commit, Vulkan (alone, with transfers) |
|---|---|---|---|
| tone (grain + halation look) | 2.5 (CPU) | 2.5 | 9.3 |
| optics (bloom) | 19.0 (CPU) | 17.4 | 11.8 |
| film, Film Lab default | 22.6 | 17.5 | 15.1 |
| film, grain + halation | 36.6 | 296 | 21.5 |

### What this pass changed

Measured inside `GpuFrame::finish` with host timers and Vulkan timestamps, the 1080p grain + halation
frame at 50438fa was 39 ms: 12 ms of kernels, 5 ms of PCIe copies, 2 + 2.5 ms of host copies into and
out of the staging buffer, a 5-10 ms copy of the input frame in `Graph::run`, a 25 MB copy inside
`encode`, and a zero fill of the output before the download.

- `GpuFrame(host, source)`: the first `finish()` uploads `source` and writes the result into `host`, so
  `Graph::run` and `Renderer::stages` no longer copy the input frame before a resident run (5-10 ms at
  1080p). When every stage is idle, `finish()` copies `source` once, as before.
- The download builds the new frame with `assign` (no zero fill, then copy). A frame past the 128 MB
  mmap threshold (24 MP: 288 MB) gets fresh pages on every render, and its 4 KB page faults cost about
  200 ms, more than the copy; it is advised to transparent huge pages first (about -150 ms per 24 MP render).
- `encode` takes its frame by value and works in place; callers that pass a temporary (bench,
  `Renderer::render`) save a 25 MB copy. The CPU arithmetic is unchanged.

Tried and dropped: OpenMP chunked `memcpy` to and from the staging buffer (2.1 -> 2.0 ms, within noise);
2048 px film tiles above 4 MP (export -6 %, not worth a second tiling rule).

### What runs on the GPU, and what stays on the CPU

On Vulkan, one `Graph::run` is one upload, one command buffer and one download unless a stage declines.
On the device: input space (colour/OCIO chain), tone (exposure .. flash, analogize, contrast, fade,
curves, HSL, saturation), optics (vintage lens, mist, straylight, bloom, vignette, acutance), age, gold
(Renderer 1), Tube (Renderer 2), the film stage (halation, physical grain, stock cube), damage, prints and viewing modes,
classic grain, dust, scratches, weave. Their parity tests and bounds are in `docs/gpu.md`.

Still on the CPU (the graph downloads, runs `apply`, and uploads again for the next GPU stage):
- Frames (`FrameStage`): a chain of Pillow operations (rounded rectangles, box blurs, Lanczos and bicubic
  resizes, line drawing) that each need an exact port of libImaging; it is the last stage, so it costs
  one download plus its CPU time.
- Grades the device path cannot hold in its two RGB buffers: Renderer 1's Python halation in optics,
  mist blurred at full size, the projector with Sharpen, `lab.blur` copies that do not fit, gold's
  discrete sites with grain, and White point equal to Black point (NaN). See `docs/gpu.md` per lane.
- The crystal engine keeps its own Vulkan path (unchanged).

### Remaining misses

- Every bench target is met now. What is left of the 1080p grain + halation frame (26 ms): film stage
  kernels about 11.5 ms (22 passes; the halation and grain-cloud blurs in `pixel.inc` read every tap from
  global memory, 2.8 ms for the widest), PCIe copies about 5 ms, host staging copies about 4 ms, 8-bit
  `encode` on the CPU about 2 ms. Next steps by gain: a shared-memory version of the film blurs in
  `film.comp` (same sum order, so the same output); overlap the download copy with the host copy in
  chunks (events), about -2 ms each way.
- 24 MP export is about 2 s: the graph is about 0.55 s of it (film kernels about 0.38 s: blur radius grows
  with the frame), the rest is PNG decode and JPEG/TIFF encode on the CPU.
- `Renderer::submit` on Vulkan caches only the last stage of each resident run, so a change to any key
  reruns the whole run (26 ms against 14 ms for `Graph::run`; the source hash and the output compare are
  the difference). The viewer still calls `Graph::run`. Cache per stage boundary that the next change can
  hit (e.g. split runs at the first key that changed) before wiring it in.
- Peak RSS for the slider rose from 923 to 1379 MB at 50438fa (not investigated); this pass does not
  change it.
- On llvmpipe, `crystal_vk` and `microscope` fail (crystal counts differ); they fail the same way at
  50438fa, and the crystal path is untouched here. The stage parity tests pass on llvmpipe.

## 2.0.0 performance pass: before and after

Before: `2486466` (branch `next` before this pass). After: this commit. p50 (p95) in ms.

| Measurement | Target | Before | After |
|---|---|---|---|
| 1080p preview, Film Lab default, Vulkan | 30-60 fps | 109 (112), 9.2 fps | 25 (28), **40 fps** |
| 1080p preview, grain + halation, Vulkan | 30-60 fps | 293 (317), 3.4 fps | 63 (70), **16 fps** (miss) |
| 1080p preview, Film Lab default, CPU | | 108 (109) | 27 (31) |
| 1080p preview, grain + halation, CPU | | 541 (562) | 352 (375) |
| 4K source, 720 px proxy playback, decode + render | 24-30 fps | 45 (50), 22 fps | 10.5 (13), **95 fps** |
| 4K source, 1280 px proxy playback, decode + render | 24-30 fps | 192 (196), 5.2 fps | 34 (37), **30 fps** |
| Slider to preview, Exposure (Graph) | < 100 ms | 183 (204) | **40 (43)** |
| Slider to preview, Saturation (Graph) | < 100 ms | 217 (219) | **39 (41)** |
| Slider to preview, Halation (Graph) | < 100 ms | 217 (222) | **41 (47)** |
| Slider, Exposure / Saturation / Halation (Renderer, cached) | < 100 ms | 250 / 20 / 196 | 78 / 17 / 83 |
| 24 MP still export, JPEG | | 5880 | **2534** |
| 24 MP still export, TIFF 16-bit | | 5961 | **2277** |
| Crystal region 256 px, 1x zoom, Vulkan | | 4304 | 4297 (unchanged) |
| Crystal region 64 px at 4x zoom, Vulkan | | 502 | 514 (unchanged) |
| Crystal region 64 px at 4x zoom, CPU | | 6933 | 6986 (unchanged) |
| Peak RSS: preview / playback / slider / export / crystal (MB) | | 434 / 788 / 884 / 1913 / 1086 | 391 / 816 / 919 / 1762 / 1209 |

Output is unchanged: ctest (39 entries, every parity test against 1.0) passes before and after, and
`lumen-cli benchmark` still repeats frame 0 exactly after other frames on both devices.

### What was slow and what changed

Profiled per stage (`bench stages`) and by timing inside the film stage, the 1080p grain + halation frame
spent its time in: allocation page faults and full-frame copies (every disabled stage copied its input;
glibc returned each freed 25 MB buffer to the OS and faulted it back in), single-threaded Pillow-exact
resampling and blurs in the bloom, the stock `.cube` parsed on every frame, the film plan's normal
quantile table (245 000 `erfc` calls) rebuilt per frame, and OpenMP spinning on all 16 logical CPUs
against FFmpeg's decode threads (720 px playback render: 32 ms with 16 threads, 8 ms with 8).

- Stages take the frame by value (`Stage::apply(Image in, ...)`); `Graph::run` moves it through, so a
  disabled stage costs nothing, and stages that edit in place (tone, optics, saturation, classic grain)
  take over the buffer. `docs/2.0.md` "Stage contract" updated.
- `setupRendering()` (`core/image.h`), first in the app, CLI and bench: buffers up to 128 MB stay in the
  heap (and up to 256 MB of free heap stays resident), and OpenMP runs one thread per physical core.
  The heap setting alone took 1080p Film Lab default from 42 to 24 ms; the thread count took 720 px playback render from 32 to 8 ms.
- OpenMP row loops in the tone stage, curves/HSL, Pillow resize passes, box blur, SciPy Gaussian,
  transposes, `toBytes`, the optics blends and `encode`. Rows are independent, so results are bit-identical.
- Bloom builds its 8-bit source and adds the glow straight from bytes, without the float copies.
- `stockTable` caches parsed tables by path, write time and size (a table rewritten in place is read
  again; `test_luts` checks it). The film plan computes the normal quantiles once.
- The film stage keeps its tile buffer per thread between frames (released past 64 MB) and moves the
  luma plane instead of copying it.
- `Renderer::stages` skips the output compare (`same`) when it is not caching.

Tried and dropped: parallel row copies around the Vulkan tiles and parallel staging `memcpy` (OpenMP
regions per tile made the film stage several times slower under load); Vulkan tiles of 1024 (no gain:
the GPU is busy about half of the film stage's time, the rest is host copies).

### Remaining misses (at 2.0.0)

- **1080p preview with grain and halation: 63 ms (16 fps) against 30-60 fps.** Split: film stage about
  30 ms on Vulkan (GPU busy about 20 ms: 22 kernel passes over 12 tiles of 512 + 32 px border, plus about
  10 ms of host copies and one submit-and-wait per tile), optics bloom about 18 ms (Pillow-exact 8-bit
  bicubic down/upscale and box blurs), the rest a few ms. Next steps, in order of gain: double-buffer
  the Vulkan tiles so host copies overlap the GPU (about -10 ms); write tiles straight into the mapped
  staging buffer instead of through `buf` (one copy less each way); fuse the resize transposes. The
  app's own preview is a proxy (stills 1300x950, video seek 1100 wide), which renders in about 40 ms
  with this look.
- `Renderer::submit` (not wired into the app yet; the viewer calls `Graph::run`) is slower than a plain
  `Graph::run` for early keys (78 vs 40 ms for Exposure): it copies each stage's input out of the shared
  cache entry, compares every output with its input and hashes the source. It wins only for late keys
  (Saturation 17 ms). Wire it in only after it caches by reference count instead of copying.
- The crystal engine is unchanged: 4.3 s for a 256 px view at 1x zoom on the GPU (double precision at
  1/64 rate on consumer GPUs, see `docs/crystal.md`), 0.5 s at 4x zoom. The CPU path is single-threaded
  by design (bit-identical tiles).
- Peak RSS rises slightly where freed buffers now stay in the heap (crystal +120 MB, slider +35 MB) and
  falls for export (-150 MB).
