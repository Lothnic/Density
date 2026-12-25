shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never;
#include "room.gdshaderinc"
// A steel film clip, 1 wide and 2.4 tall: a plate folded over the string, a spring, and jaws.
instance uniform float mine = 0.0;
instance uniform float show = 1.0;
varying float d;
void vertex() { d = -(MODELVIEW_MATRIX * vec4(VERTEX, 1.0)).z; }
void fragment() {
	vec2 p = (UV - vec2(0.5, 0.0)) * vec2(1.16, 2.5) - vec2(0.0, 0.05); // a little room around it for smooth edges
	float px = 0.7071 * length(vec2(length(dFdx(p)), length(dFdy(p))));
	float plank = box(p, vec2(0.0, 1.20), vec2(0.31, 1.15), 0.07);
	float m = p.y < 1.09 ? 0.98 : 1.20;                                             // its spring: two turns of wire
	float wire = box(p, vec2(0.0, m), vec2(0.40, 0.055), 0.05);
	float shape = min(plank, wire);
	float c = 0.34 + 0.10 * smoothstep(0.35, -0.1, abs(p.x + 0.10)) - 0.05 * smoothstep(0.0, 0.31, p.x);
	c *= 1.0 + clamp(0.05 / px, 0.0, 1.0) * (0.10 * sin(p.x * 34.0 + 1.3 * sin(p.y * 2.1)) + 0.05 * sin(p.x * 71.0 + p.y * 0.8)); // grain
	c *= 1.0 - 0.16 * smoothstep(0.3, 2.3, p.y);
	c += 0.22 * smoothstep(0.07, 0.0, abs(p.y - 0.10)) * step(plank, 0.0);          // its upper end
	c *= 1.0 - 0.35 * smoothstep(0.10, 0.0, wire) * step(0.0, wire);
	if (wire < 0.0) { float r = (p.y - m) / 0.055; c = 0.75 * sqrt(max(1.0 - r * r, 0.0)) * (0.60 - 0.40 * r) + 0.04; }
	else c = mix(c, c * 0.5, clamp(1.0 + plank / max(0.035, px), 0.0, 1.0));
	ALBEDO = vec3(1.0, 0.95, 0.87) * c * 0.62 * room_light(d, mine);
	ALPHA = clamp(0.5 - shape / px, 0.0, 1.0) * room_show(d, mine, FRAGCOORD.xy) * show;
}
