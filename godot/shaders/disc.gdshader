shader_type canvas_item;
// What the loupe shows, cut to a circle with a fine rim: film in the dark, or with light behind it.
uniform sampler2D look : filter_linear, repeat_disable, hint_default_transparent;
uniform float lit = 0.0;
uniform float radius = 150.0; // in pixels
uniform vec4 rim : source_color = vec4(0.57, 0.55, 0.53, 1.0);
void fragment() {
	float r = length((UV - 0.5) * 2.0) * (radius + 1.0);
	vec4 film = texture(look, 0.5 + (UV - 0.5) * (radius + 1.0) / radius);
	vec3 c = mix(vec3(0.028, 0.026, 0.026), film.rgb, film.a * lit);
	c = mix(c, rim.rgb, clamp(r - radius + 2.0, 0.0, 1.0));
	COLOR = vec4(c, clamp(radius + 0.5 - r, 0.0, 1.0) * COLOR.a);
}
