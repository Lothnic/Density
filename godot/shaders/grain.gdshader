shader_type canvas_item;
#include "noise.gdshaderinc"
// One silver halide crystal: a thin plate with cut corners, or a cube. Light has left a speck on some of them; in the
// developer those turn to black silver from there, and dye forms around them.
// What the numbers say: bridge/README.md, ask_grains(). Sizes are true: the shape has the area the engine gave it.
uniform float t = 0.0;          // time in the developer, 0..1
uniform float crystals = 1.0;   // how much of the crystals and their silver is seen
uniform float clouds = 1.0;     // .. and of the dye
uniform float shown = 1.0;
uniform bool traces = false;    // where developer has been: only the outlines of those that developed
uniform vec3 disc = vec3(0.0, 0.0, 1e6); // only inside this circle of the window: x, y, radius in pixels
varying flat vec4 kind;         // dye, plate, thickness, chance
varying flat vec4 body;         // size, angle, depth, what became of it
const float WIDE = 5.0;         // half the quad, in crystal radii

void vertex() {
	kind = COLOR; body = INSTANCE_CUSTOM;
	float c = cos(body.y), s = sin(body.y);
	VERTEX = mat2(vec2(c, s), vec2(-s, c)) * VERTEX * body.x * WIDE;
}

void fragment() {
	vec2 p = (UV - 0.5) * 2.0 * WIDE;                  // 1: the radius of the circle with its area
	float px = length(vec2(length(dFdx(p)), length(dFdy(p)))) * 0.7071;
	float chance = kind.a;
	int became = int(body.w + 0.5);
	bool speck = became % 2 == 1, develops = (became / 2) % 2 == 1, gone = traces && became > 3;
	float d;                                           // to its edge, below 0 inside
	if (kind.g > 0.5) {                                // three long sides and three short ones, in turn
		float q = 0.66 + 0.34 * fract(chance * 7.31), a = sqrt(1.8138 / (4.0 * q - 1.0 - q * q));
		d = -10.0;
		for (int i = 0; i < 3; i++) { float w = float(i) * 2.0944, s = dot(p, vec2(cos(w), sin(w))); d = max(d, max(s - a, -s - q * a)); }
	} else { vec2 q = abs(p) - 0.80; d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - 0.09; }
	float inside = clamp(0.5 - d / px, 0.0, 1.0);

	// The crystal: hardly there, brightest at its edge and where light grazes it.
	float rim = inside * clamp(1.0 + (d + 0.02) / max(1.6 * px, 0.05), 0.0, 1.0);
	float ring = inside * clamp(1.0 - abs(d + 0.34) / max(1.2 * px, 0.03), 0.0, 1.0) * kind.g;
	float sheen = 0.5 + 0.5 * dot(normalize(p + 1e-4), vec2(-0.5, -0.8)) * smoothstep(0.0, 1.0, length(p));
	vec3 pale = mix(mix(vec3(0.74, 0.86, 0.88), vec3(0.90, 0.80, 0.86), smoothstep(0.0, 0.5, kind.r)), vec3(0.92, 0.89, 0.72), smoothstep(0.5, 1.0, kind.r));
	vec4 c = vec4(pale * mix(1.0, 0.5, body.z), inside * (0.07 + 0.10 * sheen) + rim * 0.42 + ring * 0.08);

	// Development starts at the speck and eats through it.
	if (gone) c.a = develops ? rim * 0.7 + inside * 0.05 : 0.0;
	float mine = develops ? smoothstep(0.0, 1.0, (t - 0.5 * chance) / 0.5) : 0.0;
	vec2 at = 0.72 * vec2(cos(chance * 40.0), sin(chance * 40.0));
	float rough = soft_noise(p * 5.0 + chance * 90.0) * 0.7 + soft_noise(p * 13.0 - chance * 50.0) * 0.4;
	float front = length(p - at) + 0.55 * (rough - 0.55);
	float silver = smoothstep(0.05, -0.05, front - 2.3 * mine) * smoothstep(0.14, -0.10, d + 0.22 * (rough - 0.75)) * step(0.001, mine);
	vec3 metal = vec3(0.014, 0.013, 0.013) + 0.05 * smoothstep(0.62, 0.95, soft_noise(p * 9.0 + chance * 20.0));
	float light = (speck && !gone ? 0.9 : 0.0) * smoothstep(0.17 + px, 0.17 - px, length(p - at)) * (1.0 - smoothstep(0.02, 0.3, mine));
	c.rgb = mix(c.rgb, vec3(1.0, 0.93, 0.78), light); c.a = max(c.a, light);
	c.rgb = mix(c.rgb, metal, silver); c.a = mix(c.a, 0.96, silver) * crystals;

	// Dye spreads out of it and stays when the silver is gone.
	vec3 dye = mix(mix(vec3(0.05, 0.55, 0.66), vec3(0.78, 0.13, 0.42), smoothstep(0.0, 0.5, kind.r)), vec3(0.93, 0.68, 0.06), smoothstep(0.5, 1.0, kind.r));
	float r = length(p), wide = mix(0.8, 1.7, smoothstep(0.2, 1.0, mine));
	float cloud = smoothstep(0.15, 1.0, mine) * exp(-0.5 * r * r / (wide * wide)) * smoothstep(WIDE, WIDE * 0.7, r) * 0.42 * clouds;
	float a = c.a + cloud * (1.0 - c.a);
	COLOR = vec4((c.rgb * c.a + dye * cloud * (1.0 - c.a)) / max(a, 1e-4), a * shown * clamp(disc.z + 0.5 - distance(FRAGCOORD.xy, disc.xy), 0.0, 1.0));
}
