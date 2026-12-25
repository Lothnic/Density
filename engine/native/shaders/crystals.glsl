// Places the crystals of each cell, exposes them and lays the dye cloud of every developed one into the density.
// SHARE_WORK: the 64 lanes of a group first collect their developed crystals, then draw them together.
#include "tile.glsl"
layout(local_size_x = 8, local_size_y = 8) in;                          // x, y: cells; z: coating

struct Coating {
    float radius, thickness, sizeSpread, emptyCell;                     // emptyCell: chance that a cell has no crystal
    float gain, mass, fog, cloud;
    uint channel;
    float speedSpread;
    uvec2 key;
};
layout(std430, binding = 0) readonly buffer Light { float light[]; };   // four per pixel
layout(std430, binding = 1) readonly buffer Coatings { Coating coatings[]; };

// 64-bit whole numbers as (low, high).
uvec2 product(uvec2 a, uvec2 b) {
    uint low, high;
    umulExtended(a.x, b.x, high, low);
    return uvec2(low, high + a.x * b.y + a.y * b.x);
}
uvec2 fold(uvec2 v, int by) { return v ^ uvec2(v.x >> by | v.y << (32 - by), v.y >> by); }
uvec2 mixed(uvec2 v) {
    v = product(fold(v, 30), uvec2(0x1ce4e5b9u, 0xbf58476du));
    v = product(fold(v, 27), uvec2(0x133111ebu, 0x94d049bbu));
    return fold(v, 31);
}

// SplitMix64. A cell's stream depends on its place, the coating and the seed only. Results lie inside (0, 1).
uvec2 stream;
float draw() {
    const uvec2 step = uvec2(0x7f4a7c15u, 0x9e3779b9u);
    stream += step;
    if (stream.x < step.x) stream.y++;
    return (float(mixed(stream).y >> 8) + 0.5) / 16777216.0;
}
// Our own cosine of a part of a full turn: a driver's would decide differently about a rejected draw and shift all that
// follow. Every fma here and below is meant: one rounding, on any card.
float cosine(float turn) {
    float halves = floor(fma(turn, 2.0, 0.5));
    float rest = fma(halves, 8.742278e-8, fma(turn, 6.2831853, halves * -3.141592741012573));
    float s = rest * rest;
    float c = fma(s, fma(s, fma(s, fma(s, fma(s, fma(s, 0.000000002087676, -0.00000027557319), 0.0000248015873), -0.001388888889), 0.04166666667), -0.5), 1.0);
    return halves == 1.0 ? -c : c;
}
float bell() {                                                          // normal distribution, cut at 2.5 sigma
    for (;;) {
        float distance = sqrt(-2.0 * log(draw()));
        float value = distance * cosine(draw());
        if (!(abs(value) > 2.5)) return value;
    }
}

float lightAt(int x, int y, uint channel) {
    return light[4 * ((y - tile.windowAt.y) * tile.windowWidth + (x - tile.windowAt.x)) + int(channel)];
}
float lightOn(vec2 place, uint channel) {                               // between pixel centres, held at the picture's edge
    place = clamp(place - 0.5, vec2(0), vec2(tile.picture - 1));
    ivec2 a = ivec2(place), b = min(a + 1, tile.picture - 1);
    vec2 part = fract(place);
    return mix(mix(lightAt(a.x, a.y, channel), lightAt(b.x, a.y, channel), part.x),
               mix(lightAt(a.x, b.y, channel), lightAt(b.x, b.y, channel), part.x), part.y);
}

const float CUT = 3.75;                                                 // a cloud ends at this many sigma
void addCloud(Coating c, vec2 centre, float radius, int firstColumn, int columnStep) {
    float variance = fma(1.21 * radius, radius, c.cloud * c.cloud);
    float peak = c.mass * radius * radius * c.thickness / (variance * 6.27763224);    // 2 pi, less the part that is cut off
    float reach = fma(CUT, sqrt(variance), 0.03125);                   // a little wide; the distance decides below
    ivec2 from = max(ivec2(0), ivec2(ceil((centre - reach) * 2.0 - 0.5)) - tile.sampleAt);
    ivec2 to = min(tile.samples - 1, ivec2(floor((centre + reach) * 2.0 - 0.5)) - tile.sampleAt);
    for (int y = from.y; y <= to.y; y++) for (int x = from.x + firstColumn; x <= to.x; x += columnStep) {
        vec2 away = (vec2(tile.sampleAt + ivec2(x, y)) + 0.5) * 0.5 - centre;
        float squared = dot(away, away) / variance;
        if (squared > CUT * CUT) continue;
        uint dye = uint(fma(peak * exp(-0.5 * squared), ONE, 0.5));
        int at = y * tile.samples.x + x;
        atomicAdd(density[tile.silver != 0 ? at : 3 * at + int(c.channel)], dye);
    }
}

#ifdef SHARE_WORK
const uint ROOM = 256u;
shared vec4 developed[ROOM];                                            // centre, radius
shared uint found;
#endif

void exposeCell(Coating c, ivec2 cell) {
    stream = mixed(uvec2(cell)) ^ c.key;
    int crystals = -1;                                                  // Poisson: draws until the product falls to emptyCell
    float left = 1.0;
    do { left *= draw(); crystals++; } while (left > c.emptyCell && crystals < 256);
    for (int i = 0; i < crystals; i++) {
        // All draws come before any test, so light never changes the stream.
        float x = (float(cell.x) + draw()) * 2.0;
        float y = (float(cell.y) + draw()) * 2.0;
        float radius = c.radius * exp(fma(c.sizeSpread, bell(), -(0.5 * c.sizeSpread * c.sizeSpread)));
        float gain = c.gain * exp(c.speedSpread * bell());
        float four = draw();                                            // -log of the product: light that brings four photons
        four *= draw();
        four *= draw();
        four *= draw();
        if (!(draw() < c.fog)) {
            vec2 place = vec2(x, y) / tile.pitch;
            if (any(lessThan(place, vec2(0))) || any(greaterThanEqual(place, vec2(tile.picture)))) continue;
            if (lightOn(place, c.channel) * gain * radius * radius < -log(four)) continue;
        }
#ifdef SHARE_WORK
        uint slot = atomicAdd(found, 1u);
        if (slot < ROOM) { developed[slot] = vec4(x, y, radius, 0); continue; }
#endif
        addCloud(c, vec2(x, y), radius, 0, 1);
    }
}

void main() {
    ivec2 id = ivec2(gl_GlobalInvocationID.xy);
    Coating c = coatings[gl_GlobalInvocationID.z];
    bool inside = all(lessThan(id, tile.cells));
#ifdef SHARE_WORK
    if (gl_LocalInvocationIndex == 0u) found = 0u;
    barrier();
    if (inside) exposeCell(c, tile.cell + id);
    barrier();
    // Eight lanes to a crystal, each with every eighth column.
    for (uint i = gl_LocalInvocationIndex / 8u; i < min(found, ROOM); i += 8u)
        addCloud(c, developed[i].xy, developed[i].z, int(gl_LocalInvocationIndex % 8u), 8);
#else
    if (inside) exposeCell(c, tile.cell + id);
#endif
}
