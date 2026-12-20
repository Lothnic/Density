# GPU port

The render stages are moving from the CPU to Vulkan compute. The CPU path stays as it is: it is the
reference, and it is the fallback when there is no Vulkan device or Vulkan fails. The parity tests
against 1.0 run on the CPU path and do not change.

Machine and method are the ones in `docs/performance.md`: Ryzen 7 7840HS, RTX 4060 Laptop GPU (driver 580),
Release build, `build/rel/bench --work build/bench stages|preview`. The desktop was running and the load
average was 4-6, so single runs vary by 10-20 %.

## Measurements

### Before: v2.0.0

Per stage, 1080p frame 1, ms. Only stages over 0.5 ms are listed; every other stage is idle for these looks.

| Stage | Film Lab default, CPU | Film Lab default, Vulkan | grain + halation, CPU | grain + halation, Vulkan |
|---|---|---|---|---|
| tone | 2.5 | 2.4 (CPU) | 3.0 | 2.4 (CPU) |
| optics (bloom) | - | - | 12.7 | 19.6 (CPU) |
| film | 13.0 | 21.8 | 290.0 | 32.5 |
| encode (8-bit) | 4.2 | 3.2 | 3.5 | 4.1 |

720 px playback proxy of a 4K source (span 3840): film 1.4 / 2.3 ms (CPU / Vulkan) stock only;
tone 1.1, optics 2.1, film 26.0 / 3.9 ms grain + halation.

`bench preview` (Graph::run + 8-bit, p50): Film Lab default 26.1 ms on Vulkan, 22.5 ms on the CPU;
grain + halation 61.1 ms on Vulkan, 322.7 ms on the CPU.

In 2.0.0 the Vulkan film stage cut the frame into 512 px tiles and, for each tile, copied it into a
staging buffer, submitted, waited and copied it back. That costs more than the stock cube on the CPU.

### After: this commit

Per stage. On Vulkan, a stage with a GPU path is timed alone on a resident frame, so its time includes
one upload and one download. At 1080p those cost about 7 ms: about 2 ms for each host copy and 4-5 ms
for the PCIe copies.

| Stage | Film Lab default, CPU | Film Lab default, Vulkan | grain + halation, CPU | grain + halation, Vulkan |
|---|---|---|---|---|
| tone | 2.5 | 8.9 (GPU + transfers) | 2.7 | 9.3 (GPU + transfers) |
| optics (bloom) | - | - | 24.9 | 24.5 (CPU) |
| film | 13.2 | 11.0 (GPU + transfers) | 318.0 | 21.8 (GPU + transfers; ~16 ms compute) |
| encode (8-bit) | 4.5 | 4.2 | 4.5 | 3.3 |

720 px proxy, span 3840, Vulkan: tone 1.0, film 1.4 (stock only); tone 1.3, optics 1.3, film 2.8 ms
(grain + halation).

| bench preview, p50 (p95) | Target | v2.0.0 | This commit |
|---|---|---|---|
| 1080p Film Lab default, Vulkan | 30-60 fps | 26.1 (32.2) | **22.2 (23.0), 45 fps** |
| 1080p grain + halation, Vulkan | 30-60 fps | 61.1 (70.3) | 61.3 (65.2), 16 fps (miss) |
| 1080p Film Lab default, CPU | | 22.5 (27.0) | 24.4 (26.4) |
| 1080p grain + halation, CPU | | 322.7 (336.6) | 350.1 (388.6) (unchanged code; load) |

Film Lab default is one resident frame: tone, then film, one upload and one download. Grain + halation
still downloads after tone, because bloom (optics) is on the CPU. It then uploads again for the film
stage. The film stage itself went from 32.5 to 21.8 ms. The optics lane removes the extra round trip
and the 25 ms CPU bloom. The expected frame is then one round trip (~7 ms) plus about 20 ms of kernels
plus the encode, about 30 ms.

## Design

- `core/gpu.h` `GpuFrame` is the device-resident frame of one `Graph::run`. `Stage::gpu(GpuFrame&, ...)`
  queues the stage's work and returns true. It also returns true with nothing queued when the grade leaves
  the frame unchanged. It returns false when the stage needs the CPU.
- `Graph::run` on `Backend::Vulkan` gives each stage the frame. When a stage returns false, the graph
  calls `finish()` (download) and runs `apply()` on the CPU. The next GPU stage uploads again. With no
  device, every stage runs `apply()` as before.
- `finish()` (core/vulkan.cpp) runs once per segment. It copies the frame, `Image::luma` when set, and
  every pass's tables into one staging buffer. It records every pass into one command buffer with a full
  barrier between passes, submits once, waits, and copies the frame back. When a pass wrote luma, it
  copies luma back too.
- Buffers are kept and grown between frames: staging, two RGB buffers (passes may ping-pong), luma,
  tables, and the film scratch. Pipelines are cached by SPIR-V pointer. Descriptor sets come from a
  pool that is reset each frame. One generic layout serves every stage shader: four storage buffers and
  128 bytes of push constants.
- Film stage: `FilmStage::gpu` builds the same `Plan` and tiles. Up to 4 MP the frame is one tile;
  larger frames keep the CPU's `o.tile` tiles. The output is the same either way, because tile borders
  cover every kernel. Each tile copies its window into the scratch buffer on the device, runs
  `film.comp`'s passes, and copies its interior into the other RGB buffer. All tiles go in the frame's one
  command buffer. `FilmStage::apply` on Vulkan runs a one-stage frame, which the scheduler's cached path
  and `test_native` use. The old per-tile `dispatch()` is gone. The crystal engine keeps its own path.
- Tone: `tone.comp` modes. 0 is exposure through flash, and writes luma. 1 is the analogize vertical blur
  into binding 1. 2 is the horizontal blur and mix, then contrast/fade, curves and HSL. 3 is saturation.
  The host builds the curve tables and the HSL wheel with the CPU's own code (`curveTable`, `hslWheel`).
- Every stage that has no GPU path yet has an "idle" `gpu()` that returns true only when its `apply()`
  would return the input unchanged. An idle stage therefore does not break residency. Lanes replace it.

Not done (with reasons):
- 8-bit encode on the device would make the download a quarter of the size (about 2-3 ms at 1080p). The
  viewer calls `encode` outside the graph; add it when the graph's output is consumed as 8-bit.
- `Renderer::stages` (scheduler stage cache) still calls stages one at a time with `apply()`, so the
  ported tone runs on the CPU there; the film stage runs as a one-stage frame.
- A device without `shaderInt64`/`shaderFloat64` still works for the stage shaders; only crystal needs them.

## Contract: porting a stage

Files a lane touches: its stage `.cpp`, a new `core/<name>.comp` (and any `core/<name>.inc`), a new
`tests/test_gpu_<lane>.cpp`, and its own section in this file. The stage headers already declare
`gpu()`. Do not edit the shared files: `core/gpu.h`, `core/vulkan.cpp`, `core/graph.*`, `core/stage.h`,
`core/CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/gpu_check.h`. Ask the foundation for any change
to them.

1. **Shader.** Write `core/<name>.comp` (GLSL 450). CMake compiles every `core/*.comp` with
   glslangValidator (`--target-env vulkan1.2`) into `<name>_comp.h`, which holds the array `<name>_comp`.
   `film.comp` is the only exception. Bindings: 0 the frame RGB (w*h*3 floats, read/write in place),
   1 the other RGB buffer, 2 luma (w*h), 3 your tables (read-only). Use `local_size_x=16, local_size_y=16`
   and dispatch `(w+15)/16, (h+15)/16`. Push constants are at most 128 bytes and scalars only, mirrored
   by a C++ struct in the same order. `core/tone.comp` is the worked example.
2. **Stage::gpu** goes in the stage's `.cpp`, next to `apply()`:
   - Compute the push constants and tables on the host. Factor the CPU's table code into a function that
     both paths call; do not write a second copy.
   - Queue with `g.pass(<name>_comp, sizeof <name>_comp, push, gx, gy, tables, swap, luma)`. Wrap the
     include of `<name>_comp.h` and the pass call in `#ifdef WITH_VULKAN`, as `tonePass` does.
   - Return true. For an idle grade, return true without queuing anything. Return false only for a grade
     the GPU path cannot do; the graph then downloads the frame and calls `apply()`.
   - Out-of-place work, such as a separable blur: write binding 1 in one pass and read it in the next,
     writing binding 0 in place (tone modes 1 and 2). Or write binding 1 and set `swap`.
   - Read `g.width()`/`g.height()`, never the `Image`, and `FrameInfo` for region offsets and full size.
   - A pass that writes luma sets `luma`. Luma uploaded from the host is at binding 2 whenever
     `Image::luma` was set.
3. **Same arithmetic.** Use the same float operations in the same order as the CPU loop. Double
   accumulators may become float if the test stays within bounds. Where a branch tests an exact value
   (zero, equality, a table edge), an ulp can flip the branch. Use correctly rounded division (`div` in
   tone.comp) or restructure, as tone.comp does for the HSL skip test.
4. **Random parts** must call the CPU's counter hash: port `scramble`, `grainCell`, or `rnd::key`/
   `rnd::uniform`/`rnd::normal` to GLSL in your own `.inc`. Never use a different generator. Draws from
   NumPy-emulating sequential generators (`numpyrng.h`) are made on the host and uploaded as a table.
5. **Parity test.** Write `tests/test_gpu_<lane>.cpp`; the glob picks it up as ctest `gpu_<lane>`. Use
   `tests/gpu_check.h`:
   - `haveGpu()` first: SKIP and pass without a device.
   - Run the stage alone with `onGpu(stage, in, s, f)` against `stage.apply(in, s, f)`.
   - Use at least three settings sets (reuse the `tests/ref/<stage>` sidecars), the odd-sized
     `testFrame()` (1023x767), and one region `FrameInfo` (x, y, fullWidth, fullHeight).
   - `levels()` prints max/mean/p99.9 in 8-bit levels. Check with `deterministic()` (max <= 1, mean
     < 0.05) or, for hashed random parts, `sampled()` (mean < 0.01, p99.9 < 0.15, max < 4).
   - Also compare `luma` when the stage writes it.
   - A stage that cannot meet its bound stays on the CPU. Its `gpu()` stays idle-only, and this file
     says why.
6. **Measure.** `bench stages` prints `(GPU, with transfers)` for stages that took the GPU path. Record
   your stage's CPU and GPU times and the `bench preview` result in your section below.
7. **Check.** Run the full ctest, including the 1.0 parity tests, which must be unchanged. Run it once
   more with `VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json` (llvmpipe) and once with
   `VK_DRIVER_FILES=/nonexistent.json` (no device: CPU fallback).

## Lanes

Each lane owns the files listed; no two lanes share a file. Helpers that are read-only for everyone
except their owner: `resample.cpp` (optics), `pil.cpp` (texture), `numpyrng.h` and `frames.h`
(nobody; the headers already declare `gpu()`).

| Lane | Stages | Files | Notes |
|---|---|---|---|
| optics | OpticsStage: vintage lens, diffusion, straylight leaks/burns, bloom, vignette, acutance | core/optics.cpp, core/resample.cpp, core/optics.comp, tests/test_gpu_optics.cpp | The biggest win: bloom is the last CPU stage between tone and film in the grain + halation look (25 ms plus a round trip). Bloom uses Pillow-exact resizes (resample.cpp) and reads luma at binding 2. `numpyrng.h` draws are made on the host as tables. |
| print | AgeStage, PrintStage (cinema, darkroom, scanner, optical, LED, projector), DamageStage | core/print.cpp, core/damage.cpp, core/print.comp, tests/test_gpu_print.cpp | Print calls resample.h (read-only here; use your own shader blur). Damage uses the `rnd::` counter hash (port it) and `pil` (read-only). Age is per-pixel and an easy first pass. |
| grain-colour | GrainStage (classic grain), InputSpaceStage (colour.to_working, OCIO/LittleCMS) | core/grain.cpp, core/colour.cpp, core/grain.comp, core/colour.comp, tests/test_gpu_grain.cpp | `grainCell` is the `scramble` hash plus Box-Muller: port it exactly and use `sampled()`. Bake the input transform into a 3D table on the host (OCIO CPU processor over a lattice). Keep the 8-bit rounding. If a space misses one level, keep that space on the CPU. |
| texture | DustStage, ScratchStage, WeaveStage, FrameStage | core/temporal.cpp, core/frames.cpp, core/pil.cpp, core/texture.comp, tests/test_gpu_texture.cpp | These stages work on 8-bit planes (`pil::fromImage` quantising). Specks, scratches and frame drawing use Pillow primitives and the `rnd::` hash. Weave is a Pillow affine resample. Port what reproduces exactly; Pillow ellipse/line rasterisation may stay on the CPU, and the reason goes here. |
| renderers | GoldStage (Renderer 1, gold physics), TubeStage (Renderer 2) | core/film/gold.cpp, core/tube.cpp, core/gold.comp, core/tube.comp, tests/test_gpu_renderers.cpp | Alternative renderers, off by default. Gold's film model uses doubles in places; `shaderFloat64` is enabled only on crystal-capable devices, so prefer float within bounds. Graph::run stops after the tube read; export and playback carry `Tube` charge outside the graph (state stays host-side). |

## Renderers lane

**Gold (Renderer 1): on the GPU**, `core/gold.comp`. The film model is per layer until the scan, so
`GoldStage::gpu` queues four modes per channel and one final pass: 1 vertical halation blur of the exposure
(computed from the frame at each tap) into the luma binding, used as scratch; 2 exposure plus the horizontal
halation blur into binding 1; 3 vertical blur of the grain noise (latent variance and `gold::normal` at each
tap) into scratch; 4 developed density plus the horizontal noise blur into binding 1; 5 scan, shoulder and
mix with the base into the frame. That is at most 13 passes, and the frame never leaves the device. Host
tables come from the CPU's own code: `classRate`/`classMass`, `scanTables()`, and `gaussian()` (blur taps,
now shared with `gold::blur`). `plan()` and `options()` (grade to render options) are shared with the CPU
path. The CPU's `mix64`/`key`/`uniform`/`normal` counter hash runs on 32-bit halves, so no `shaderInt64` is
needed. The double sums run in float.

Luma: gold uses the luma binding as scratch. The CPU path returns an image without luma, and nothing
after gold reads luma under Renderer 1 (classic grain and the film stage are off).

Discrete sites stay on the CPU: `gpu()` returns false when "Discrete sites" and grain are both set. Each
pixel draws up to thousands of hashed Bernoulli samples, and the noise plane needs a buffer that the four
bindings do not have room for.

Parity (`tests/test_gpu_renderers.cpp`, 8-bit levels, RTX 4060; llvmpipe is within 0.002 of these):

| Case | max | mean | p99.9 |
|---|---|---|---|
| nograin, 128x96 (1.0 sidecar) | 0.0002 | 0.00002 | 0.0001 |
| colour: halation, push, illuminant, dev, mix 80 | 0.0002 | 0.00001 | 0.0001 |
| grain (sidecar, hashed noise) | 0.0002 | 0.00002 | 0.0001 |
| colour, 1023x767 | 0.0002 | 0.00001 | 0.0001 |
| grain, no blur, 1023x767 | 0.0005 | 0.00001 | 0.0001 |
| grain + halation, 1023x767 | 0.0007 | 0.00001 | 0.0001 |
| grain + halation, region (37, 11 in 1400x900) | 0.0010 | 0.00001 | 0.0001 |
| gauge 5.8: halation radius 56, noise radius 4 | 0.0007 | 0.00001 | 0.0001 |
| mix 0, exposure -0.7 | 0.0001 | 0.00001 | 0.0000 |
| Vulkan graph vs CPU graph, Renderer 1 + tone | 0.0006 | 0.00001 | 0.0002 |

Times, ms (median of 21 runs after warm-up, load average 2-3). The GPU times include upload and download:

| Gold look (gauge 36 mm) | CPU 720p | GPU 720p | CPU 1080p | GPU 1080p |
|---|---|---|---|---|
| default | 490 | 4.0 | 1110 | 10.7 |
| grain 40 | 570 | 4.0 | 1340 | 10.8 |
| grain 40 + halation 50, size 4 (noise blur on) | 930 | 5.5 | 2400 | 17-20 |

A Vulkan graph with Renderer 1 now takes 12.5 ms at 1080p (it was 1.1-1.3 s). With halation, the graph
takes 105-170 ms, because the optics stage's Renderer 1 halation still runs on the CPU (optics lane).

**Tube (Renderer 2): stays on the CPU.** `TubeStage::gpu` still declines Renderer 2, for three reasons:
- `Graph::run` ends after the tube's `apply()`. A tube queued on the device would be followed by tone and
  the stages after it, so the graph would need a change to stop after a GPU tube (foundation).
- Frames over 960 px are resized down and up with Pillow's 8-bit bilinear resample, which needs the
  coefficients that are private to `pil.cpp` (texture lane).
- Export and playback read through a host `Tube` that carries its charge between frames outside the
  graph. Only stills take the in-graph path.
The CPU tube costs 66 ms at 720p and 100 ms at 1080p, and it is the last stage of its graph. If the first
two blockers are removed, the port is a per-pixel physics pass plus a row pass.
