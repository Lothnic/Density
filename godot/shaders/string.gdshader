shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never;
#include "room.gdshaderinc"
// Twisted cord. The mesh is a line: UV.x runs along it, UV.y is the side (-1 or 1), NORMAL points to that side.
uniform float thick = 0.0042;
instance uniform float mine = 0.0;
varying float d;
varying float thin;
void vertex() {
	d = -(MODELVIEW_MATRIX * vec4(VERTEX, 1.0)).z;
	float px = abs(2.0 * d / (PROJECTION_MATRIX[1][1] * VIEWPORT_SIZE.y));
	float w = max(thick, 1.25 * px); thin = thick / w;
	VERTEX += NORMAL * UV.y * w * 0.5;
}
void fragment() {
	float round = sqrt(max(1.0 - UV.y * UV.y, 0.0));
	float twist = 0.75 + 0.25 * sin(UV.x * 900.0 + UV.y * 2.2) * thin * thin;
	vec3 c = vec3(0.125, 0.118, 0.108) * (0.55 + 0.45 * round) * twist * (1.0 - 0.35 * UV.y);
	ALBEDO = c * room_light(d, mine);
	ALPHA = thin * room_show(d, mine, FRAGCOORD.xy) * smoothstep(0.0, 0.35, 1.0 - UV.y * UV.y);
}
