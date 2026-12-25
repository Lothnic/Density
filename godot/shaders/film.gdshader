shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never;
#include "room.gdshaderinc"
#include "noise.gdshaderinc"
// A piece of film. Measures are millimetres on the film, from its top left corner: holes, margins and gate are those of
// the real formats (ISO 1007, ISO 1700, ISO 732).
uniform vec2 size = vec2(38.0, 35.0);
uniform vec4 gate = vec4(1.0, 5.5, 36.0, 24.0); // where the picture is: x, y, width, height
uniform int format = 1;                         // 0 Super 8, 1 35 mm, 2 medium
uniform bool upright = false;                   // the film runs up and down
uniform sampler2D proof : source_color, hint_default_black, filter_linear_mipmap_anisotropic, repeat_disable;
uniform float projected = 0.0;                  // how strongly the proof shines on the blank film
uniform sampler2D now : source_color, hint_default_transparent, filter_linear_mipmap_anisotropic, repeat_disable; // what is developed, clear where it isn't
uniform sampler2D soak : hint_default_black, filter_linear, repeat_disable; // and how far that has soaked in there, 0..1
uniform float done = 0.0;                       // developed to the edges
uniform vec3 base : source_color = vec3(0.808, 0.569, 0.4); // developed film with nothing on it
uniform sampler2D edge : hint_default_black, filter_linear_mipmap_anisotropic, repeat_disable; // what is printed on the edges
uniform sampler2D close : source_color, hint_default_transparent, filter_linear, repeat_disable; // a part of it, magnified
uniform vec4 close_at = vec4(0.0);              // where that part is on the window, in pixels: x, y, width, height
uniform float close_k = 0.0;
uniform float close_all = 0.0;                  // 1: it shows all that is developed there, wherever the stain has got to
uniform float paper_at = 0.0;                   // where the print in front of it ends, 0..1 down
uniform float paper_shade = 0.0;
uniform vec4 clip_at = vec4(0.5, 0.0, 1e-4, 1e-4);
instance uniform float mine = 0.0;
instance uniform float show = 1.0;
varying vec2 mm;
varying float d;

void vertex() { mm = UV * size; d = -(MODELVIEW_MATRIX * vec4(VERTEX, 1.0)).z; }

void fragment() {
	float px = 0.7071 * length(vec2(length(dFdx(mm)), length(dFdy(mm))));
	float shape = box(mm, size * 0.5, size * 0.5, format == 0 ? 0.08 : 0.35);
	vec2 s = upright ? size.yx : size, p = upright ? mm.yx : mm; // x runs with the film
	if (format == 1) {
		vec2 q = vec2(mod(p.x - 0.5 * s.x, 4.75) - 2.375, min(abs(p.y - 3.407), abs(p.y - s.y + 3.407)));
		shape = max(shape, -box(q, vec2(0.0), vec2(0.99, 1.397), 0.45));
	} else if (format == 0) {
		shape = max(shape, -box(p, vec2(s.x * 0.5, 0.967), vec2(0.5715, 0.457), 0.13));
	}
	float outside = box(mm, gate.xy + gate.zw * 0.5, gate.zw * 0.5, 0.008 * max(gate.z, gate.w));
	float inside = clamp(0.5 - outside / px, 0.0, 1.0);
	vec2 at = (mm - gate.xy) / gate.zw;

	// Blank: a dull grey brown that hardly shows in the dark, with the proof shining on it.
	vec3 blank = vec3(0.0105, 0.0092, 0.0095) * (1.25 - 0.4 * UV.y);
	float gate_blur = 0.014 * max(gate.z, gate.w);
	blank = mix(blank, texture(proof, at, room_soft(d)).rgb, smoothstep(0.35 * gate_blur, -gate_blur, outside) * projected);
	// Developed: lit from behind, a little less toward the edges, with its own grain.
	vec3 clear = base * (1.0 - 0.34 * clamp(outside / (0.15 * max(gate.z, gate.w)), 0.0, 1.0));
	clear *= 1.0 + 0.10 * (noise(floor(mm / 0.03)) - 0.5) * clamp(0.05 / px, 0.0, 1.0);
	clear = mix(clear, 0.16 * base * base, texture(edge, UV).r);
	vec3 c = mix(blank, clear, done);
	vec4 film = texture(now, at, room_soft(d));
	float soaked = inside;
	if (done < 1.0) {
		// It creeps as unevenly as a fluid does. The noise is made on grids, each turned another way, so that none shows.
		vec2 q = mm / max(gate.z, gate.w);
		float n = 0.5 * soft_noise(mat2(vec2(0.8, 0.6), vec2(-0.6, 0.8)) * q * 13.0) + 0.3 * soft_noise(mat2(vec2(0.28, 0.96), vec2(-0.96, 0.28)) * q * 31.0 + 7.0)
				+ 0.2 * soft_noise(mat2(vec2(0.96, 0.28), vec2(-0.28, 0.96)) * q * 74.0 + 3.0);
		soaked *= mix(smoothstep(n * 0.7, n * 0.7 + 0.3, texture(soak, at).r), 1.0, done);
	}
	c = mix(c, film.rgb, film.a * soaked);
	if (close_k > 0.0) {
		vec2 q = (FRAGCOORD.xy - close_at.xy) / close_at.zw;
		if (min(q.x, q.y) >= 0.0 && max(q.x, q.y) < 1.0) { vec4 n = textureLod(close, q, 0.0); c = mix(c, n.rgb, n.a * mix(soaked, inside, close_all) * close_k); }
	}
	c *= mix(1.0, mix(0.30, 1.0, smoothstep(-0.15, 0.9, (UV.y - paper_at) / max(1.0 - paper_at, 1e-3))), paper_shade); // what the print in front takes away
	vec2 under = (UV - clip_at.xy) / clip_at.zw;
	c *= 1.0 - 0.45 * exp(-dot(under, under)); // and the clip
	// The cut edge catches a little light.
	c += 0.016 * clamp(1.0 - abs(shape / px + 0.9), 0.0, 1.0) * (1.0 - 0.6 * done);
	ALBEDO = c * room_light(d, mine);
	ALPHA = clamp(0.5 - shape / px, 0.0, 1.0) * room_show(d, mine, FRAGCOORD.xy) * show * (paper_shade > 0.999 ? step(paper_at, UV.y) : 1.0);
}
