// SkSL port of LumenCamera 0.3.0 assets/film.frag: the viewfinder for every film table.
// Conventions shared by every film shader in this folder:
//   children  `source` = camera frame, `cube` = 33x1089 LUT image; both sampled in PIXEL coords
//   main(p)   p is in frame pixel coords, `size` is the frame size in pixels
//   uniforms  exposure (stops), amount/grain/halo (0..1), seed (frame counter)
// GLSL's `pixel` (1/width) offsets become whole-pixel offsets here.
// ponytail: the viewfinder approximates grain and halation; the C++ core develops the actual shot.
export const INSTANT_SKSL = `
uniform shader source;
uniform shader cube;
uniform float2 size;
uniform float exposure;
uniform float amount;
uniform float grain;
uniform float halo;
uniform float seed;

float3 cam(float2 p) { return float3(source.eval(clamp(p, float2(0.5), size - 0.5)).rgb); }

float3 film(float3 x) {
  float3 g = clamp(x, 0.0, 1.0) * 32.0;
  float b = min(floor(g.z), 31.0);
  float2 q = float2(g.x + 0.5, g.y + 0.5 + b * 33.0);
  return mix(float3(cube.eval(q).rgb), float3(cube.eval(q + float2(0.0, 33.0)).rgb), g.z - b);
}

float hash(float2 p) {
  float3 t = fract(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973) + seed * 0.017);
  t += dot(t, t.yzx + 33.33);
  return fract((t.x + t.y) * t.z);
}

float bright(float2 p) { return smoothstep(0.76, 1.0, dot(cam(p), float3(0.25, 0.63, 0.12))); }

half4 main(float2 p) {
  float3 x = cam(p);
  if (exposure != 0.0) x = pow(clamp(pow(x, float3(2.2)) * exp2(exposure), 0.0, 1.0), float3(1.0 / 2.2));
  float3 base = x;
  if (amount <= 0.0) return half4(half3(x), 1.0);
  if (halo > 0.0) {
    float2 d = float2(2.0);
    float nearGlow = bright(p + float2(d.x, 0.0)) + bright(p - float2(d.x, 0.0))
                   + bright(p + float2(0.0, d.y)) + bright(p - float2(0.0, d.y));
    d *= 2.2;
    float farGlow = bright(p + d) + bright(p - d) + bright(p + float2(-d.x, d.y)) + bright(p + float2(d.x, -d.y));
    float bounce = (nearGlow * 0.17 + farGlow * 0.08) * (1.0 - smoothstep(0.6, 1.0, x.r));
    x = sqrt(x * x + halo * bounce * float3(0.14, 0.033, 0.007));
  }
  float3 c = film(x);
  float y = dot(c, float3(0.2126, 0.7152, 0.0722));
  float2 cell = floor(p);
  float n = hash(cell) + hash(cell + float2(113.0, 41.0)) + hash(floor(cell * 0.62) + 8.0) - 1.5;
  c += n * grain * 0.115 * (0.12 + 3.52 * y * (1.0 - y));
  return half4(half3(clamp(mix(base, c, amount), 0.0, 1.0)), 1.0);
}
`;
