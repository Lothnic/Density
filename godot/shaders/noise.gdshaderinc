// Chance that every card agrees on. It is made of whole numbers: the usual sine of a large one comes out differently from
// one line of the program to the next, and then neighbouring cells don't meet.
float noise(vec2 p) {
	uint h = uint(int(floor(p.x))) * 73856093u ^ uint(int(floor(p.y))) * 19349663u;
	h = (h ^ (h >> 13u)) * 1540483477u;
	return float((h ^ (h >> 15u)) >> 8u) / 16777216.0;
}
float soft_noise(vec2 p) {
	vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
	return mix(mix(noise(i), noise(i + vec2(1.0, 0.0)), f.x), mix(noise(i + vec2(0.0, 1.0)), noise(i + vec2(1.0, 1.0)), f.x), f.y);
}
