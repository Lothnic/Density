// SkSL port of LumenCamera 0.3.0 assets/tube.frag + tube_display.frag (Tube · Colour), driven like FilmGL.tube().
// Same conventions as instant.ts: children sampled in PIXEL coords, `size` = camera frame size in pixels.
// The tube keeps a persistent target charge in small offscreen surfaces (540 wide, 720 or 960 long), ping-ponged.
//
// TUBE_STATE_SKSL uniforms: source, trapped, residual, stressed (shaders);
//   size (float2, frame px), grid (float2, state px), exposure, retention, beam, damage, dt, fresh, outputKind
// TUBE_DISPLAY_SKSL uniforms: voltage (shader); size (float2, frame px), grid (float2, state px), pitch (float2, state px)
//
// Differences from the GLSL:
// - Stress lives in its own surface (red channel), not the alpha of `trapped`. Skia surfaces are premultiplied,
//   so arbitrary data in alpha is not safe to round-trip; every state surface here stores alpha = 1.
//   That makes 4 state passes (outputKind 0 traps, 1 residual, 2 stress, 3 signal; GL's 2 = signal is 3 here) instead of 3.
// - The state grid follows the frame's orientation (720x540 / 960x540 for landscape frames) and maps the whole frame
//   by stretching, instead of GL's crop/turn/mirror into a portrait target. Skia side handles orientation.
// - `pitch` is in state pixels (GL: 1/tw in uv). drawTube passes (1, 0): the horizontal scan line of the *frame*.
//   If the frame is sensor-rotated 90 degrees, the scan smear runs vertically on screen; pass (0, 1) there if it matters.
import { BlendMode, FilterMode, MipmapMode, Skia, TileMode } from '@shopify/react-native-skia';
import type { SkCanvas, SkImage, SkRuntimeEffect, SkSurface } from '@shopify/react-native-skia';

export const TUBE_STATE_SKSL = `
uniform shader source;
uniform shader trapped;
uniform shader residual;
uniform shader stressed;
uniform float2 size;
uniform float2 grid;
uniform float exposure;
uniform float retention;
uniform float beam;
uniform float damage;
uniform float dt;
uniform float fresh;
uniform float outputKind;

half4 main(float2 p) {
    // Units are relative target charge and seconds. Three pickup tubes.
    float3 x = float3(source.eval(clamp(p * size / grid, float2(0.5), size - 0.5)).rgb);
    float3 light = x * (x * (.305306011 * x + .682171111) + .012522878) * exp2(exposure);
    float3 oldT = float3(trapped.eval(p).rgb) * (1. - fresh);
    float oldS = float(stressed.eval(p).r) * (1. - fresh);
    float3 oldQ = float3(residual.eval(p).rgb) * (1. - fresh);
    float3 stored = oldT * oldT * 6.;
    float3 target = oldQ * oldQ * 4.;
    float3 drive = light + 3.5 * max(light - .70, float3(0.));
    float3 incoming = drive * (dt * 30.);
    // Traps capture charge and subsequently return it to the target.
    float3 tau = (.028 + retention * 1.2) * float3(1.18, .82, 1.04);
    float3 release = stored * (1. - exp(-dt / tau));
    float3 capture = min(incoming * (.04 + .47 * retention), max(float3(0.), 6. - stored + release));
    float3 state = stored + capture - release;
    // Overexposure temporarily lowers green sensitivity at a hot target site.
    float stress = oldS * exp(-dt / 3.5) + dt * max(0., max(drive.r, max(drive.g, drive.b)) - 1.1) * damage * 3.25;
    stress = clamp(stress, 0., 1.);
    if (outputKind < .5) return half4(half3(max(float3(0.), sqrt(max(float3(0.), state / 6.)) - .00198)), 1.);
    if (outputKind > 1.5 && outputKind < 2.5) return half4(max(0., stress - .00198), 0., 0., 1.);
    float3 pre = target * exp(-dt / .85) + incoming - capture + release;
    // Finite beam current and voltage dependent landing efficiency.
    float3 efficiency = 1. - exp(-dt * (55. + 90. * min(pre, float3(1.))));
    float limit = (.78 + 1.5 * beam) * dt * 30.;
    float3 readout = min(pre * efficiency, float3(limit));
    if (outputKind < 1.5) {
        float3 left = clamp((pre - readout) / 4., 0., 1.);
        return half4(half3(max(float3(0.), sqrt(left) - .00198)), 1.);
    }
    float3 signal = readout / (dt * 30.);
    signal *= float3(1. - .06 * stress, 1. - .63 * stress, 1. - .015 * stress);
    // Store a log-like voltage response for the video output stage.
    return half4(half3(sqrt(signal / (signal + .82))), 1.);
}
`;

export const TUBE_DISPLAY_SKSL = `
uniform shader voltage;
uniform float2 size;
uniform float2 grid;
uniform float2 pitch;

float3 v(float2 q) { return float3(voltage.eval(q).rgb); }

half4 main(float2 p) {
    float2 q = p * grid / size;
    float3 c = v(q);
    float3 s = .7 * c + .15 * (v(q - pitch) + v(q + pitch));
    float3 slow = .5 * s + .25 * (v(q - 2. * pitch) + v(q + 2. * pitch));
    float3 Y = float3(.299, .587, .114);
    float3 rgb = slow + dot(s - slow, Y);
    rgb = 1.22 * rgb - .012;
    return half4(half3(clamp(rgb, 0., 1.)), 1.);
}
`;

function compile(name: string, src: string): SkRuntimeEffect {
  const e = Skia.RuntimeEffect.Make(src);
  if (!e) throw new Error(`Lumen: ${name} SkSL failed to compile`);
  return e;
}
const stateEffect = compile('tube state', TUBE_STATE_SKSL);
const displayEffect = compile('tube display', TUBE_DISPLAY_SKSL);

// Plain numbers so the worklet doesn't capture enum objects.
const CLAMP = TileMode.Clamp;
const NEAREST = FilterMode.Nearest;
const LINEAR = FilterMode.Linear;
const NO_MIP = MipmapMode.None;
const SRC = BlendMode.Src;

/** Flattens named uniform values into the order `effect` declares them (children are not uniforms). */
export function uniformArray(effect: SkRuntimeEffect, values: Record<string, number | readonly number[]>): number[] {
  'worklet';
  const out: number[] = [];
  for (let i = 0; i < effect.getUniformCount(); i++) {
    const name = effect.getUniformName(i);
    const v = values[name];
    if (v === undefined) throw new Error(`Lumen: no value for uniform ${name}`);
    if (typeof v === 'number') out.push(v);
    else for (const n of v) out.push(n);
  }
  return out;
}

// state.surfaces layout: [traps read, traps write, residual read, residual write, stress read, stress write, signal].
export function drawTube(
  canvas: SkCanvas,
  frame: SkImage,
  p: { amount: number; exposure: number; grain: number; halo: number; seed: number; dt: number },
  state: { surfaces: (SkSurface | null)[]; fresh: boolean },
): void {
  'worklet';
  const fw = frame.width();
  const fh = frame.height();
  const long = Math.min(fw, fh) / Math.max(fw, fh) < 0.65 ? 960 : 720;
  const tw = fw >= fh ? long : 540;
  const th = fw >= fh ? 540 : long;
  const s = state.surfaces;
  if (s.length !== 7 || !s[0] || s[0].width() !== tw || s[0].height() !== th) {
    for (const old of s) old?.dispose();
    s.length = 0;
    for (let i = 0; i < 7; i++) {
      const made = Skia.Surface.MakeOffscreen(tw, th);
      if (!made) throw new Error('Lumen: tube storage unavailable');
      s.push(made);
    }
    state.fresh = true;
  }
  const surf = s as SkSurface[];
  const read = [surf[0].makeImageSnapshot(), surf[2].makeImageSnapshot(), surf[4].makeImageSnapshot()];
  const exact = (img: SkImage) => img.makeShaderOptions(CLAMP, CLAMP, NEAREST, NO_MIP);
  const camera = frame.makeShaderOptions(CLAMP, CLAMP, LINEAR, NO_MIP);
  const children = [camera, exact(read[0]), exact(read[1]), exact(read[2])];
  const paint = Skia.Paint();
  paint.setBlendMode(SRC);
  const stateRect = Skia.XYWHRect(0, 0, tw, th);
  // ponytail: one shader per pass just to change outputKind; a RuntimeShaderBuilder could reuse it if this shows up in a profile.
  const dst = [1, 3, 5, 6];
  for (let kind = 0; kind < 4; kind++) {
    const uniforms = uniformArray(stateEffect, {
      size: [fw, fh],
      grid: [tw, th],
      exposure: p.exposure,
      retention: p.amount,
      beam: p.grain,
      damage: p.halo,
      dt: Math.max(0.001, Math.min(0.2, p.dt)),
      fresh: state.fresh ? 1 : 0,
      outputKind: kind,
    });
    paint.setShader(stateEffect.makeShaderWithChildren(uniforms, children));
    surf[dst[kind]].getCanvas().drawRect(stateRect, paint);
    surf[dst[kind]].flush();
  }
  for (const img of read) img.dispose();
  // Ping-pong: what was just written becomes next frame's read side.
  for (const i of [0, 2, 4]) {
    const t = surf[i];
    surf[i] = surf[i + 1];
    surf[i + 1] = t;
  }
  state.fresh = false;

  const voltage = surf[6].makeImageSnapshot();
  const display = Skia.Paint();
  display.setShader(
    displayEffect.makeShaderWithChildren(
      uniformArray(displayEffect, { size: [fw, fh], grid: [tw, th], pitch: [1, 0] }),
      [voltage.makeShaderOptions(CLAMP, CLAMP, LINEAR, NO_MIP)],
    ),
  );
  canvas.drawRect(Skia.XYWHRect(0, 0, fw, fh), display);
  voltage.dispose();
}
