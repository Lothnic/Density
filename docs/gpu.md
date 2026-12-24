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
  device, or when the device fails the frame (storage range, memory, device lost), the whole graph runs
  again with `apply()`. After `VK_ERROR_DEVICE_LOST` the next frame builds a new device.
- `Renderer::stages` (the app's cached preview) does the same per run of GPU stages: one resident frame,
  whose output is cached under the run's last stage. A failure under Auto switches to the CPU for good.
- `finish()` (core/vulkan.cpp) runs once per segment. It copies the frame, `Image::luma` when set, and
  every pass's tables into one staging buffer. It records every pass into one command buffer with a full
  barrier between passes, submits once, waits, and copies the frame back. When a pass wrote luma, it
  copies luma back too. `Graph::run` and `Renderer::stages` pass their input as the frame's `source`:
  the first `finish()` uploads it directly and builds the output frame from the download, so the input
  is never copied on the host (docs/performance.md, "GPU port").
- Buffers are kept and grown between frames: staging, two RGB buffers (passes may ping-pong), luma,
  tables, and the film scratch. Pipelines are cached by SPIR-V pointer. Descriptor sets come from a
  pool that is reset each frame. One generic layout serves every stage shader: four storage buffers and
  128 bytes of push constants.
- Film stage: `FilmStage::gpu` builds the same `Plan` and tiles. Up to 4 MP the frame is one tile when
  its scratch fits `maxStorageBufferRange`; otherwise, and for larger frames, it keeps the CPU's `o.tile` tiles. The output is the same either way, because tile borders
  cover every kernel. Each tile copies its window into the scratch buffer on the device, runs
  `film.comp`'s passes, and copies its interior into the other RGB buffer. All tiles go in the frame's one
  command buffer. `FilmStage::apply` on Vulkan runs a one-stage frame (`test_native` uses it), and
  the CPU when that fails. The old per-tile `dispatch()` is gone. The crystal engine keeps its own path.
- Tone: `tone.comp` modes. 0 is exposure through flash, and writes luma. 1 is the analogize vertical blur
  into binding 1. 2 is the horizontal blur and mix, then contrast/fade, curves and HSL. 3 is saturation.
  The host builds the curve tables and the HSL wheel with the CPU's own code (`curveTable`, `hslWheel`).
- Every stage that has no GPU path yet has an "idle" `gpu()` that returns true only when its `apply()`
  would return the input unchanged. An idle stage therefore does not break residency. Lanes replace it.

- 8-bit frames (`graph::run8`): `bytes.comp` unpacks the upload and packs the download, a quarter of the size.
- The film stage's wide blurs run in `blur.comp`, which reads each line into shared memory once.

Not done (with reasons):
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

## Optics lane

`OpticsStage::gpu` (core/optics.cpp, core/optics.comp) runs vintage lens, mist filters, straylight leaks and
burns, bloom, vignette and acutance on the resident frame. Binding 1 is scratch. labBlur keeps float planes
there, and bloom's Pillow chain keeps 8-bit RGB packed into one float per pixel, with the same integer
arithmetic as Pillow. The resize weights, Gaussian kernels and box weights are tables made by resample.cpp's
own code. Straylight's NumPy draws are made on the host. Bloom reads the 1.0 `y` at binding 2, which
ToneStage, always ahead of optics, writes.

Parity, `tests/test_gpu_optics.cpp`, 15 settings sets (8-bit levels, RTX 4060): worst max 0.0002, mean
0.00002, p99.9 0.0001. Bloom matches exactly (max 0). On llvmpipe the worst is max 0.0003. The whole
Vulkan graph (optics with every control, grain and halation) against the CPU graph: max 0.034, mean
0.00003, p99.9 0.0011.

Grades that stay on the CPU (`gpu()` returns false):
- Renderer 1's Python halation. Its glows would need about five more scratch planes, and GoldStage, which
  follows it, is on the CPU anyway.
- A mist part blurred at full size (sigma <= 3, so filter 3 below a 2000 px long side, or any filter on
  small frames), and a downscaled vintage lens whose two planes do not fit binding 1 (long side 2250-3180 px).
  Both need more scratch planes than binding 1's w*h*3 floats.

Timings, `bench`. During these runs other lanes kept the load average at 30-40, so the times are high
and noisy. The CPU numbers are inflated the most.

| | CPU | Vulkan (GPU, with transfers) |
|---|---|---|
| optics (bloom), 1080p grain + halation | 52.0 (24.9 quiet, above) | 14.5 |
| optics (bloom), 720 px proxy | 6.9 | 2.5 |

`bench preview`, 1080p grain + halation, Vulkan, p50: 38.5-41.9 ms (24-26 fps). Back-to-back runs of the
foundation build under the same load gave 166-242 ms. Film Lab default: 26.6-27.3 ms. The frame is now one
upload and one download.

## Lane: print

`core/print.comp`, host code in `core/print.cpp` (`AgeStage::gpu`, `PrintStage::gpu`, and the shared
`printPass`, `printTaps`, `printBlur` declared in `print.h`) and `core/damage.cpp` (`DamageStage::gpu`).
Age, cinema, darkroom, scanner, optical and LED are one per-pixel pass. Sharpen reads the input's
neighbours, so with Sharpen the pass writes binding 1 and swaps. The projector flare and the damage texture
are `lab.blur`. On frames where it runs at full size, a vertical Gaussian pass writes binding 1, and the
final pass does the horizontal pass. Otherwise one pass does the Pillow bilinear downscale into binding 1,
then a vertical and a horizontal Gaussian run on the small copy, and the final pass resizes it back up
(taps from `taps()`, the same `precompute_coeffs` the CPU uses). The mottle grid is drawn on the host with
`rnd::normal`, the CPU's own counter hash (663 values), and resized up in the final pass. The parts that
use random numbers therefore match like the deterministic ones. The CPU darkroom returns no luma, so the
grain stage reads the print. The device darkroom writes that luma (`clip(lum(print))`).

Parity (`tests/test_gpu_print.cpp`, RTX 4060; llvmpipe the same within 0.0002): every case has max
<= 0.0001 and mean <= 0.00001 levels. The cases are the three age references, cinema, darkroom, scanner,
optical, LED, projector and damage references, the 1023x767 frame, a region, and a 4000x300 damage
frame (downscaled blur). The Vulkan graph (aged darkroom, then classic grain on the CPU reading luma)
also has max 0.0001.

1920x1080, ms, CPU `apply` / Vulkan stage alone (one upload and one download, ~7 ms of it). Load
average was 25-60 (other builds), so expect large noise: age 273 / 14, cinema 169 / 27, darkroom
126 / 31, scanner + sharpen 117 / 37, projector 206 / 17, damage (texture, mottle, edge fog) 334 / 14.
`bench preview` has no look with these stages, so it does not change.

Kept on the CPU (gpu() returns false and queues nothing):
- Projector with Sharpen: it needs the flare, the input's neighbours and the result at the same time.
  That is three frame-sized buffers, and GpuFrame has two.
- `lab.blur`'s downscaled copy and its vertical pass share the spare RGB buffer. When they do not fit
  (2 * small > frame: long side 240-340 px for the projector, 2500-3500 px for damage), the stage runs
  on the CPU.
- White point equal to Black point: 0/0 is NaN on the CPU, and the device clamps NaN its own way.

## Lane: grain-colour

Both stages run on the device; neither is kept on the CPU. Parity is `tests/test_gpu_grain.cpp` (ctest `gpu_grain`).

- **GrainStage (classic grain), `grain.comp`.** The host builds `classicGrain`'s plan (`grainPlan`, shared
  with the CPU: PIL bilinear taps, tone weights, amount) and uploads the taps. The shader evaluates
  `grainCell` (the same `scramble` hash and Box-Muller) at each tap instead of a host grid. `cos` is
  evaluated as `-cos(2 pi u - pi)`, which keeps the argument where the device `cos` is accurate. Luma is
  1.0's `y` at binding 2. The darkroom print (Output 2) is the one CPU path that drops luma before grain.
  There, the shader takes luma from RGB, as the CPU does. Off the graph, `gpu()` assumes luma is present
  unless Output is 2.
- **InputSpaceStage, `colour.comp`.** I did not bake a 3D table. The OCIO chain from `config()` is
  short: a source curve, two matrices folded into one 3x3 (`toLinear`, shared with the config), OCIO's
  sRGB moncurve, a clip and 1.0's 8-bit rounding. The shader evaluates that chain directly. A lattice
  table would add interpolation error to the curves, worst for the Linear and ACEScg inputs in the
  darks. Writing the chain out keeps every space within one rounding flip.

Parity, 8-bit levels (max / mean / p99.9). Grain uses the `sampled()` bound. The input space must stay
within one level and have a mean under 0.05. A flip of the 8-bit rounding is exactly one level, which
prints as 1.0000 and can sit an ulp above 1 in float.

| Case | max | mean | p99.9 |
|---|---|---|---|
| grain default / chroma / fine / coarse (tests/ref/grain) | 0.0002 | 0.00000 | 0.0000 |
| grain every control 1023x767 | 0.0005 | 0.00000 | 0.0000 |
| grain mono, 720 proxy span 3840 | 0.0003 | 0.00000 | 0.0000 |
| grain full chroma, region | 0.0014 | 0.00000 | 0.0000 |
| grain darkroom (own luma) | 0.0003 | 0.00000 | 0.0000 |
| Rec.709 / Display P3 / Adobe RGB (chart, 1023x767, region) | 1 | <= 0.00052 | 0.0000 |
| Linear / ACEScg (chart, 1023x767, region) | 1 | <= 0.00032 | 0.0000 |
| graph, P3 + tone + grain (Vulkan vs CPU) | 2.32 | 0.00060 | 0.0018 |
| graph, darkroom split | 1.93 | 0.00054 | 0.0002 |

The graph maxima come from tone's luma and curves feeding an input that differs by one rounding flip.
They stay inside the `sampled()` bound.

1080p, median of 15. "GPU alone" means the stage on its own resident frame, including upload and
download (about 7 ms for RGB, plus luma for grain). Load average was about 3.7.

| | CPU | GPU alone |
|---|---|---|
| classic grain (Grain 32, Chroma 40, Size 1.5) | 79.0 ms | 13.2 ms |
| input space Display P3 | 48.4 ms | 14.3 ms |
| input space ACEScg | 34.3 ms | 13.3 ms |
| graph: P3 input, tone, classic grain (one resident frame) | 178.2 ms | 29.3 ms |

The `bench` looks use physical grain and sRGB input, so neither stage runs in them, and `bench preview`
does not change. The numbers above come from a throwaway timer built against `lumenapi`.

## Texture lane: dust, scratches, weave, frames

`core/texture.comp`, `tests/test_gpu_texture.cpp` (ctest `gpu_texture`). The stages share their host
code with `apply()`: `specks`, `scratches`, `offsets` and `temporal::gateTransform` in core/temporal.cpp.

- **Dust**: mode 0 quantises the frame to 8-bit levels in place (`pil::fromImage`, then `/255` as
  `pil::toImage`, correctly rounded). The speck shapes are Pillow's integer ellipse rasteriser: the host
  draws each speck with `pil::ellipse` into a small mask (a few pixels at 1080p) and uploads the covered
  pixels with their level, later specks over earlier ones. Mode 1 writes them, one invocation each.
- **Scratches**: the host makes the scratch list (column, alpha, target) with the CPU's `rnd::` draws;
  mode 2 applies them per pixel in the CPU's order and rounds as the CPU does.
- **Weave**: Pillow's bilinear affine. The gate transform has no shear, so the host precomputes per
  column and per row the cell, the fraction and the inside test in double, exactly as `pil::affine`.
  `pil::affine` interpolates in double and truncates; mode 3 does it in float-float (hi + lo floats,
  about 48 bits), since plain float put single pixels one level off. Writes binding 1 and swaps.
- **Frames: kept on the CPU.** `FrameStage` is a chain of Pillow operations on whole planes:
  rounded rectangles, gate roughness, several box-approximated Gaussian blurs, an `ImageOps.fit` Lanczos
  resize, the paper noise, bicubic/bilinear/Lanczos resizes for Instant, and line drawing. Each would
  need its own exact port of libImaging's integer box blur and resampler; it runs once per frame on
  the final image, after every other stage, so the cost is one download and the CPU time. Its `gpu()`
  stays idle-only.

Parity, CPU vs Vulkan (RTX 4060 and llvmpipe), 8-bit levels: every case max 0, mean 0, p99.9 0. Cases:
dust (dust_stat sidecar, Film fps with Dust life, per-frame, region), scratches (scratches_stat, Film fps
with drift, per-frame, region), weave (weave and weave_plain sidecars, Film fps with weave + jitter +
breathing, per-frame jitter, region); 1023x767 and 1920x1080. A Vulkan graph (film grain + texture)
against the CPU graph: max 1, mean 0.00002, p99.9 0 (the film stage's sampled bound).

1080p, ms (median of 15, load average 4-11 while other lanes built):

| Stage | CPU | Vulkan (alone, with transfers) |
|---|---|---|
| dust (Dust 100) | 35.2 | 12.5 |
| scratches (Scratches 100) | 36.1 | 12.6 |
| weave (Weave 100, Jitter 60, Breathing 80) | 76.6 | 12.6 |
| all three on one resident frame | 110.9 | 15.4 |

Graph::run, 1080p grain + halation + those three: Vulkan 35-42 ms on this branch against 112-324 ms on
the foundation commit (texture stages on the CPU after a download).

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

Discrete sites run on the device with the CPU's own hashed draws: mode 3 or 4 counts them per class
(Bernoulli up to 256 sites, normal above). Crystal statistics (`Discrete sites=2`) add mode 6 per layer: the
CPU's `emitClouds` gathered per pixel into scratch, from the stock's power and sigma records
(`crystalNoiseTables`). Parity: discrete sites mean 0.00003, p99.9 0.0001 levels, with single pixels up to
about five levels where a draw sits on its threshold (under 0.02% of samples differ by more than 0.1);
crystal statistics max 0.1. Every crystal (`Discrete sites=3`) queues the same passes unless a photo export asks for the crystals; then
the stage declines and `apply()` runs crystal.comp in tiles (docs/crystal.md). Discrete sites with a wide blur on a large frame (Super 8, Size 10, 24 MP)
decline to the CPU: each blur tap redraws its sites, and a dispatch that long trips the GPU watchdog.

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

### Tube (Renderer 2)

The graph returns the Tube result immediately after the CPU or Vulkan read. No tone or film stages
follow it. A still starts with an empty target. Playback and video export maintain one target per
stream. The CPU and `tube.comp` share the same temporal constants, substep count and state layout.

- The target is at most 960 pixels on the long side. Larger frames are reduced and restored with
  separable passes using the CPU resampler’s 22-bit bilinear coefficients. Both axes preserve the
  8-bit rounding of the original pipeline.
- The first target pass integrates incident light and updates three channels of trapped and residual
  charge, fatigue and beam-limited readout. The next pass convolves the horizontal luma and chroma
  apertures. CPU and GPU both reset history if the target dimensions change.
- Binding 3 carries seven floats per target pixel for motion. The host keeps the previous state until
  the frame has completed and its output is ready. A failed dispatch can retry the same frame on the
  CPU without advancing charge twice. The extra upload and readback amount to about 14 MB each for
  a 960 × 540 target. Stills skip this transfer.
- `gpu_tube` checks resize, cadence changes, history, backend transitions and geometry resets.
  `gpu_tube_none` also checks fallback with no Vulkan device. On software Vulkan (llvmpipe), measured
  maximum error was one 8-bit level and mean error was below 0.005 levels for each case. The earlier
  RTX 4060 benchmarks predate this port. Hardware performance remains unmeasured.
