shader_type spatial;
render_mode unshaded, blend_add, cull_disabled, depth_draw_never;
#include "room.gdshaderinc"
// The light a developed film gives off into the dark. Every corner of a fine mesh adds up what the picture sends it.
uniform sampler2D look : source_color, hint_default_transparent, filter_linear, repeat_disable; // clear where nothing is developed
uniform vec4 from;  // the picture on this mesh: x, y (down), width, height, in the room's units
uniform vec2 reach; // half the mesh
instance uniform float show = 0.0;
instance uniform float mine = 0.0;
varying vec3 light;
void vertex() {
	vec2 at = vec2(VERTEX.x, -VERTEX.y);
	vec3 sum = vec3(0.0);
	for (int j = 0; j < 10; j++) for (int i = 0; i < 14; i++) {
		vec2 s = (vec2(float(i), float(j)) + 0.5) / vec2(14.0, 10.0);
		vec4 c = textureLod(look, s, 0.0);
		vec2 r = at - from.xy - s * from.zw;
		float r2 = dot(r, r);
		sum += c.rgb * c.a * (0.8 * exp(-r2 / 0.09) + 0.2 * exp(-r2 / 0.55));
	}
	vec2 e = abs(at) / reach;
	light = sum / 140.0 * (1.0 - smoothstep(0.45, 1.0, max(e.x, e.y))) * room_light(-(MODELVIEW_MATRIX * vec4(VERTEX, 1.0)).z, mine);
}
void fragment() { ALBEDO = light * show; }
