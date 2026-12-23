# Gold 200 measurement lab

Use `tools/calibration/gold_lab.py` to answer three questions about a **specified camera, processing and scanner chain**.

1. Does a frozen exposure correction improve Gold 200 chart predictions on a fresh roll?
2. How do noise, apparent granularity and bright-edge spread compare with actual scans?
3. Does an actual Lumen export reproduce those results?

The fitting step adjusts **one exposure offset** in the Python physical reference. It leaves colour balance, spectral sensitivities, development, scanner response and grain parameters unchanged. It never writes settings into an app or stock. This repository has no independent controlled roll to report. The nine scenes in [Physical.md](../Physical.md) were inspected during development and cannot serve as the holdout.

## Capture a reproducible pair

- Allocate one or more rolls for development and at least one unopened roll for evaluation. Assign unique roll and frame IDs before capture. Reserve independent scenes and digital files for evaluation. Never split crops of the same exposure between stages. Keep image files and manifests private unless you have permission to distribute them.
- Use the same stock, format, storage, metering method, camera white balance, C-41 process, scanner settings and profiling throughout. Log emulsion batch, dates, lens and aperture, film and digital exposure settings, illuminant, measured scanner resolution, black/white reference readings, scan profile and conversion version. Keep these records under a fixed protocol ID. A different scanner workflow needs a separate fit.
- Lock the camera support, match field of view and keep lighting constant. Fill the frame with a rectangular colour chart and neutral steps under measured, even light. Include a grey card. Bracket the negative at −2, −1, 0, +1 and +2 stops around the metered exposure. Record the relative exposure `ev` in stops **of the film versus its digital input**. If both cameras were bracketed together this is normally zero. Positive means the film received more exposure. Avoid clipped digital highlights. Record a fresh paired RAW on the independent roll.
- Scan at native optical resolution. Disable scene-dependent colour, contrast, sharpening, dust removal, scaling and denoising. Keep an untouched linear transparency scan and a positive produced with the same inversion/profile for all frames. Include film base and opaque reference areas where possible. Preserve high precision.
- Collect flat exposures of a uniform field at shadow, midtone and highlight levels. Make repeat scans to estimate scanner variability. Make a separate exposure of a straight, vertical, bright-left/dark-right boundary with sufficient dark area to reach the background. Measure pixel pitch from a known film distance and the native number of pixels spanning it. For example 36 mm divided by 6000 samples is 6 µm per pixel. Match the render scale to this pitch before cropping.
- Keep the development manifest physically separate from the holdout. Freeze the protocol, selected exposure correction, renderer settings, evaluation criteria and source version before looking at holdout scores. Retire a holdout after using it for tuning.

## Run

From the source root, use a Python environment with the dependencies in `tools/calibration/requirements.txt`. RAW imports need rawpy. The final command exercises synthetic fixtures only.

```sh
python tools/calibration/gold_lab.py session/fit.json -o session/frozen.json
python tools/calibration/gold_lab.py session/check.json --holdout session/frozen.json -o session/scores.json
python tools/calibration/test_gold_lab.py -v
```

The output filename must be new. File names inside each manifest are relative to that manifest. A minimal `fit.json` follows. Both inputs here are assumed cropped to the exact chart boundary.

```json
{
  "stage": "fit",
  "protocol": "Gold200-35mm-C41-scannerA-v1",
  "frames": [
    {"kind":"chart", "id":"A-01", "roll":"A", "ev":0, "kelvin":5500,
     "input":"A-01-digital.png", "scan":"A-01-positive.npy"}
  ]
}
```

Include separate frame records for other exposures and rolls. Below is an illustrative `check.json` with a RAW chart, a chart exported by Lumen, and optional spatial measurements. Replace the example names, boxes, exposure and pitch with real capture values. Each stage requires at least one chart. Use a unique ID per record.

```json
{
  "stage": "holdout",
  "protocol": "Gold200-35mm-C41-scannerA-v1",
  "frames": [
    {"kind":"chart", "id":"B-01", "roll":"B", "ev":0, "kelvin":5500,
     "input":"B-01.dng", "input_box":[300,200,3600,2400],
     "scan":"B-01-positive.npy", "scan_box":[400,320,4200,2800],
     "render":"B-01-export.png", "render_box":[300,200,3600,2400], "grid":[4,6]},
    {"kind":"grain", "id":"B-02-flat", "roll":"B", "ev":0, "pitch_um":6,
     "scan":"B-02-positive-crop.npy", "render":"B-02-export-crop.npy"},
    {"kind":"transmission", "id":"B-02-negative", "roll":"B", "ev":0, "pitch_um":6,
     "scan":"B-02-transmission-crop.npy"},
    {"kind":"edge", "id":"B-03", "roll":"B", "ev":1, "pitch_um":6, "edge_x":120,
     "scan":"B-03-positive-edge.npy", "render":"B-03-export-edge.npy"}
  ]
}
```

### Chart scoring

- The optional boxes are `[left, top, width, height]` after orientation. The default covers the whole image. Register the chart in each image independently. Use straight-on, evenly spaced grids in the same order. For perspective distortion rectify a separate chart copy first. Avoid geometric resampling for spatial tests.
- The default grid is four rows and six columns. The tool takes per-channel medians from approximately the middle half of each cell in each direction. Allow at least eight pixels per cell in both axes. Inspect `clipped_fraction_by_patch` before accepting a session. Investigate clipped channels and recapture where necessary. Clipped samples stay in the scores.
- For camera RAW, the tool uses Lumen's rawpy demosaic, camera white balance and linear camera-to-sRGB matrix before taking medians. A digital positive uses the sRGB transfer curve. For colour positives use 8-bit sRGB PNG or TIFF (embedded ICC profiles are converted to sRGB), or unsigned 8/16-bit H×W×3 RGB sRGB `.npy`. Use the NumPy format to retain 16-bit precision. Set the illuminant in kelvin, 2800–9000.
- The physical predictor uses `gold_physics.colour` on linear patch medians with nominal development, no grain or halation. It scans offsets from −2 to +2 EV at desktop increments of 0.1 stop. It minimizes mean CIE76 under D65 with equal weight per patch within a frame, per frame within a roll, and per roll. Ties prefer smaller absolute correction. An `at_limit` result warrants checking exposures and profiling. Avoid extrapolating this offset to unrelated camera/scanner setups.
- `mean_delta_e76` compares the unadjusted digital input, nominal physical prediction at the recorded exposure, and physical prediction at recorded exposure plus the frozen offset. Lower is better. Per-frame `metrics` include mean, median, p95, maximum ΔE76 and RGB RMSE in 0–255 levels. The report includes per-patch errors and predicted sRGB values in row-major order. Compare exposure groups and individual rolls before trusting any mean.
- To evaluate the application itself, select Physical Gold/Harvest, set exposure to the pair's `ev` plus `offset_ev`, fix the illuminant, use default development and disable other effects. Supply the positive as `render`. The report compares the actual export without correcting it further. A session-wide render mean appears only when every chart has a render.
- The holdout command checks the protocol, source hashes, roll IDs and file content digests against the fit report. It performs no fitting. It cannot detect renamed rolls with re-encoded or overlapping captures. Keep both manifests, fit report, source revision, Python package versions, exported project and acquisition notes together.

### Spatial measurements

Use pre-cropped, lossless samples, 64–2048 pixels per side, at matched pitch and orientation. The spatial reader accepts RGB or greyscale PNG/TIFF or unsigned 8/16-bit NumPy arrays. Supply 16-bit RGB as H×W×3 `.npy`. Convert positives to sRGB first. Embedded profiles are ignored by this reader. `ev` records acquisition conditions. Spatial measurements use supplied images directly.

- **Grain.** Use matching, evenly exposed positive patches, preferably at least 256 × 256, with the intended production grain enabled in the export. The existing grain meter removes a quadratic trend. It reports channel RMS in 0–255 levels, spatial autocorrelation at 1, 2, 4 and 8 pixels, inter-channel correlation and render/scan RMS ratio. Check tone and clipping warnings. Matched fluctuations need not occupy the same pixels.
- **Transmission.** Black-subtract the negative scan and divide by the open-beam reading minus black per channel. Scale that linear fraction to 0–65535, rounded to uint16. Use unclipped uniform patches, no tone curve, pitch ≤8 µm, and width and height each at least six aperture diameters. The tool averages transmittance within a 48 µm diameter disk with subpixel rim coverage, computes −log₁₀ of the mean transmission and removes a quadratic density trend. `rms48_x1000` is 1000 times the population standard deviation of the residual. The overlapping windows are correlated. Scanner optics, noise, quantization, dye cross-talk and development all affect it. This is an apparent scanner-band measurement. Do not substitute it directly for a dye-layer granularity target in the crystal engine.
- **Edge.** Use aligned positive RGB crops, with the intended halation setting enabled for the render. `edge_x` is the zero-based first dark column. Leave at least 16 bright and 32 dark columns. The tool takes the column median in linear light, normalizes each channel by the far-side bright and dark plateaus, and reports the dark-side profile and signed integrated excess in µm. Compare the red tail to green and blue, repeat at different exposures and use a second export with halation off as a control. Registration, lens flare, defocus, scanner blur and clipping can all alter the result. The area alone cannot identify emulsion scattering.
