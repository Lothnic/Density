shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never;
#include "room.gdshaderinc"
// A print. Measures are the room's, from its top left corner.
uniform vec2 size = vec2(1.0, 0.7);
uniform float border = 0.02;
uniform vec3 paper : source_color = vec3(0.914, 0.906, 0.89);
uniform sampler2D now : source_color, hint_default_black, filter_linear_mipmap_anisotropic, repeat_disable;
uniform float lit = 1.0;                      // a picture that has just been read comes out of the dark
uniform vec4 part = vec4(0.0, 0.0, 1.0, 1.0); // what of `now` is on the paper: x, y, width, height
uniform float up = 1.0;                       // how far the picture has come up: shadows first, highlights last
uniform sampler2D close : source_color, hint_default_transparent, filter_linear, repeat_disable; // a part of it, magnified
uniform vec4 close_at = vec4(0.0);            // where that part is on the window, in pixels: x, y, width, height
uniform float close_k = 0.0;
uniform sampler2D before : source_color, hint_default_black, filter_linear_mipmap_anisotropic, repeat_disable; // the photo as it was taken ..
uniform vec4 before_part = vec4(0.0, 0.0, 1.0, 1.0);
uniform float split = 0.0;                    // .. and how much of the print it covers, from the left
instance uniform float mine = 0.0;
instance uniform float show = 1.0;
varying vec2 p;
varying float d;

void vertex() { p = UV * size; d = -(MODELVIEW_MATRIX * vec4(VERTEX, 1.0)).z; }

void fragment() {
	float px = 0.7071 * length(vec2(length(dFdx(p)), length(dFdy(p))));
	vec2 picture = size - 2.0 * border, q = abs(p - size * 0.5) - picture * 0.5;
	vec3 c = texture(now, part.xy + part.zw * (p - border) / picture, room_soft(d)).rgb;
	c *= lit;
	if (close_k > 0.0) {
		vec2 at = (FRAGCOORD.xy - close_at.xy) / close_at.zw;
		if (min(at.x, at.y) >= 0.0 && max(at.x, at.y) < 1.0) { vec4 n = textureLod(close, at, 0.0); c = mix(c, n.rgb, n.a * close_k); }
	}
	vec3 taken = texture(before, before_part.xy + before_part.zw * (p - border) / picture, room_soft(d)).rgb;
	if (split > 0.0) c = mix(c, taken, clamp(0.5 + (split * picture.x - p.x + border) / px, 0.0, 1.0));
	if (up < 1.0) {
		float light = pow(max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 0.0), 0.4545), k = smoothstep(0.0, 1.0, (up - 0.45 * light) / 0.55);
		c = exp(mix(log(paper + 0.002), log(c + 0.002), k)) - 0.002;
	}
	c = mix(paper, c, clamp(0.5 - max(q.x, q.y) / px, 0.0, 1.0));
	vec2 under = (p - vec2(size.x * 0.5 + 0.004, 0.026)) / vec2(0.030, 0.034);
	c *= 1.0 - 0.45 * exp(-dot(under, under)); // the clip keeps some light off it
	vec2 o = abs(p - size * 0.5) - size * 0.5;
	ALBEDO = c * room_light(d, mine);
	ALPHA = clamp(0.5 - max(o.x, o.y) / px, 0.0, 1.0) * room_show(d, mine, FRAGCOORD.xy) * show;
}
