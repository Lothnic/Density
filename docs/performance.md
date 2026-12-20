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

## Before and after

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

## What was slow and what changed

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

## Remaining misses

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
