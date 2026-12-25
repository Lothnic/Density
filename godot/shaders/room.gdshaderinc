// How the dark works. Everything that hangs in the room takes its light from here.
global uniform float room_focus; // how far the eye is from what it looks at
global uniform float room_dim;   // 1 as usual; toward 0 only the piece in front stays lit

global uniform vec4 room_words;  // where words stand, in pixels: below .x; and above .w, left of .y or right of .z

// `d`: distance straight ahead of the eye. `mine`: 1 for the piece in front.
float room_light(float d, float mine) { return mix(room_dim, 1.0, mine) * exp(-0.36 * max(d - room_focus, 0.0)); }
// What the eye has passed is gone before it could be in the way, what gets no light at all isn't there, and nothing but
// the piece in front hangs behind words. `at`: FRAGCOORD.xy.
float room_show(float d, float mine, vec2 at) {
	float corner = max(smoothstep(room_words.y + 48.0, room_words.y, at.x), smoothstep(room_words.z - 48.0, room_words.z, at.x)) * smoothstep(room_words.w + 20.0, room_words.w, at.y);
	float others = smoothstep(0.0, 0.08, room_dim) * (1.0 - max(smoothstep(room_words.x, room_words.x + 16.0, at.y), corner));
	return smoothstep(0.42, 0.86, d / room_focus) * mix(others, 1.0, mine);
}

float room_soft(float d) { return clamp(0.45 * (d - room_focus), 0.0, 4.0); }

float box(vec2 p, vec2 middle, vec2 half_size, float r) {
	vec2 q = abs(p - middle) - half_size + r;
	return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
