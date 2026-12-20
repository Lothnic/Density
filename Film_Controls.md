# Lumen Desk 1.0.0 • Film controls

This is a companion to the architecture plan. The right sidebar shows the page for the current workspace (Develop, Film Lab, Motion, Deliver). Film contains Stock, Expired, Diffuse and Prints. Light, Color, Texture and Optics are peers of Film. The film stage supports CPU and Vulkan compute. The grain inspector compares the rendered output at three zoom levels.

## Try one complete edit

1. Open a photo and choose Kodak Gold 200 in Film → Stock. Set intensity to 80%. This value mixes the stock transform with the source colour. The independent effects keep their own strength.
2. In Expired, drag the point right to 15 years and up to 60% damage. Switch between Fridge and Hot car. Select Warm and try Lab correction. New roll changes the pattern without changing the age. Fresh film sets the age to zero.
3. In Diffuse, select Black Pro-Mist with strength 0.500. Compare against Off. Use a photo with a bright lamp and a dark background.
4. In Prints, choose Cinema and Neutral print. Try exposure +0.25 and print contrast 0.80. Compare with Direct. Other modes keep their stored controls when you switch back.
5. Save the .lumen project and reopen it. Use Ctrl+E to render to a new filename. The original media must remain at its saved path.

## Film controls

| Panel | Behaviour in this build |
|---|---|
| Stock | Kodak Gold 200 (a table baked from the physical model in gold_physics.py), your imported profiles and the creative looks. Intensity 0–100%. Isolate colour table clears other adjustments and applies the direct LUT. Undo restores the earlier edit. |
| Expired | 0–50 years. The pad changes all three damage controls together in 5% increments. After editing individual sliders the pad shows their average. The defaults are 70% Texture, 70% Mottle, 50% Edge Fog, Drawer, Warm, correction off and 0 years. |
| Storage | Fridge, Drawer and Hot car assume 5, 20 and 35 °C, and the ageing rate doubles every 10 °C. A 10-year roll therefore enters the model at about 3.5, 10 or 28 effective years. |
| Character | Warm, Teal, Magenta and Neutral use separate channel weights. Monochrome stocks use neutral ageing. |
| Diffuse | Off, Pro-Mist, Black Pro-Mist, Glimmer, Cinebloom and Lens (clean glass). Strength 0.125–2.000. Warmth −1 to +1. Each filter mixes two or three blur radii with its own weights. Black Pro-Mist, Glimmer and Lens weight the source by luminance. These are design values with CPU blur approximations. |
| Prints | Direct, Cinema, Darkroom, Scanner, Optical, LED Table and Projector. Only the controls relevant to the active output appear. |

### Print behaviour

| Output | Available controls |
|---|---|
| Direct | Bypasses the additional output stage. |
| Cinema | Neutral, Warm or Contrast print, ±2 stops of exposure and contrast 0.40–1.20. The print is a logistic curve in log exposure with mid grey near 0.46. Use a colour negative for the intended workflow. Lumen Desk permits experimental combinations with other inputs. |
| Darkroom | Grade 0–5 (grade 2 is neutral) and paper warmth −1 to +1. Independent shadow and highlight toners with 0–100% amounts. Selenium, Sepia, Gold, Cyanotype and Platinum are available in each. Neutral defaults can look identical to Direct. |
| Scanner | Slightly lifted cool shadows plus scanner adjustments. |
| Optical | Warmer paper and raised black point plus scanner adjustments. |
| LED Table | A cool shift in bright regions plus scanner adjustments. |
| Projector | A colour matrix and highlight flare plus scanner adjustments. |

The four viewing modes share white point 0.80–1.00, black point 0–0.20 and sharpen 0–2.00. Their base responses differ.

## Other sections

Placement of related effects outside Film is provisional.

- Light includes exposure, midtones, whites, blacks, contrast, shadows, highlights and master and RGB curves.
- Color includes temperature, tint, vibrance, saturation, fade and eight HSL bands.
- Texture includes classic and physical grain, grain scale, colour grain, dust, analogize, push, flash, gate weave, jitter, breathing, flicker, seed, grain ISO, a grain inspector and procedural gate, 35 mm, Super 8 and instant frames.
- Film fps (Texture → Motion, 0 = off) quantises a clip to film exposures independent of the output rate. Each exposure is rendered once and held, and grain, flicker, gate weave, dust (living Dust life exposures) and scratches (fixed or drifting) follow the seed and exposure index, so seeking reproduces a frame.
- Optics includes bloom, halation (threshold, clip boost, broad halo, backing), vignette, acutance, vintage lens, edge burns and light leaks.
- Physical · Gold 200 adds push/pull development from −2 to +3 stops: higher density gain and contrast, about a third of a stop of speed per stop, and coarser grain.

Framing and stray light are original approximations. Film markings and neighboring film frames are omitted. Some effects use simplified CPU calculations. The age response, fog grids, lab correction, diffusion kernels, cinema timing and projector flare need paired reference images.

## Validation

The offscreen Qt tests check the pad and undo, the four characters, three storage choices, roll changes, filter strength and warmth, seven outputs, three print looks, five toners and the scanner sliders. They compare reopened settings and rendered pixels, verify PNG output, accept a version 2 project, and export a 24-frame H.264 clip with AAC audio. sh check.sh runs the suite. These exercise a Linux CPU build with synthetic inputs. They do not measure visual equivalence to physical film.
