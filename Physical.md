# Lumen · model notes and limits

18 December 2026 · Lumen Desk 1.0.0 and Lumen Camera 0.3.0

## Gold 200

Gold 200 is a research model. The [Kodak Alaris E-7022 data sheet](https://imaging.kodakalaris.com/sites/default/files/files/resources/E7022_Gold_200.pdf) supplied the daylight log-exposure reference of −1.14 and the source graph for the inherited approximate Status M density readings. No proprietary film formula, calibrated scanner or measured grain population was available.

1. Estimate radiant power at 31 wavelengths from 400 to 700 nm in 10 nm steps. The RGB basis, layer sensitivities and optical transmission are assumed smooth functions. The relative blackbody illuminant defaults to 6500 K. An RGB image cannot uniquely determine its spectrum. The three-basis exposure integral is factored into a matrix before rendering. Desktop gold_physics.expose_spectrum also accepts 31 actual samples per pixel.
2. Weight light by wavelength for relative photon counts. Normalize to the reference exposure of an 18% neutral patch. Increase exposure before developing, including reflected light from a red-biased backing. The desktop uses a Gaussian kernel with a nominal 80 μm width. The phone uses a compact sampling pattern.
3. Model sixteen sensitivity classes per layer. For a Poisson arrival count, the probability of at least four effective hits is 1 − exp(−q) × (1 + q + q²/2 + q³/6). This threshold is an idealization informed by [latent-image formation](https://old.iupac.org/didac/Didac02/Content/A09.htm). Nonnegative regularized least squares fits density contributions to the 17 graph positions. The density fit RMS of about 0.0045 is an in-sample diagnostic.
4. Desk can sample developed-site counts from a binomial distribution within each class. The faster path uses a variance estimate. Mobile uses the same mean and an approximate random perturbation. The effective site count, grain scale and cloud blur are assumptions. This is a statistical model of grain populations. It does not track each individual crystal or photon trajectory.
5. Scale the density by an assumed first-order development response. The desktop controls use a relative rate doubling per 10 °C. Mobile uses nominal development. The model uses Status M differences as dye amounts, an approximation that can introduce cross-talk.
6. Compute spectral transmission with the Beer–Lambert relation, integrate the scanner bands, normalize against the unexposed mask and invert scanner cross-talk near middle grey. The final shoulder and RGB balance are creative choices. Instant Proof samples this model at 33³ points under nominal conditions, without spatial effects.

## Pickup tubes

The target integrates incident light, retains some charge in slow traps, leaks residual charge and undergoes a beam-current-limited read. Released charge can persist after the source moves. The detector uses a voltage-dependent removal fraction and an exponential trap lifetime. Bright overload can temporarily reduce green sensitivity, and a horizontal aperture limits chroma detail. See the [Electro-Optics Handbook discussion of camera tube lag](https://www.g8wrb.co.uk/data/Burle/Electro-Optics-Handbook.pdf#page=185).

Desktop uses floating-point state. Android alternates pairs of texture buffers for stored and residual charge. Preview and recording share one read per camera update. These effective states have finite precision. Channel time constants, beam limits and fatigue response are assumptions. The model omits a continuous raster beam trajectory, interlacing, detailed electronics and magnetic tape. It has not been calibrated to a particular tube camera or compared directly with another app.

## Nine-scene colour check

We reused 1,146 matched 15 × 15 regions from [Jan Šedivý’s comparison](https://www.jan-sedivy.com/foceni-na-film-a-na-digital-nikon-100f-vs-fujifilm-xt5/). Inputs were already graded digital exports, with a published film scan as each target. The Android shader ran off-device on the same regions with grain and halo off, EV zero. The metric is the D65 CIE76 distance of each region’s per-channel median. Each scene contributes equal weight to the final mean.

| Process | Mean ΔE76 |
|---|---:|
| Digital as published | 8.40 |
| Instant Daylight 25% | 8.01 |
| Instant Daylight 100% | 12.80 |
| Instant Desk 100% | 15.17 |
| Physical 25% | 8.17 |
| Physical 50% | 8.03 |
| Physical 75% | 8.00 |
| Physical 100% | 8.01 |

Physical at full strength improved six of nine scenes over the input. Against the desktop colour model on these sampled pixels, the mobile shader had a mean absolute difference of 0.26 RGB levels. These scenes were already inspected during development. The two 8.01 scores are effectively tied. The test has no independent roll, controlled scanner settings, RAW validation or full-resolution grain measurements. Gold200_Results.csv contains the individual scores.
