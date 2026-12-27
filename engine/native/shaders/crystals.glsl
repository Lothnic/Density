// Places the crystals of each cell, exposes them and lays the dye cloud of every developed one into the density.
// SHARE_WORK: the 64 lanes of a group first collect their developed crystals, then draw them together.
// FAST: crystals_fast.glsl makes other crystals of the same kind.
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
#ifndef FAST
layout(std430, binding = 1) readonly buffer Coatings { Coating coatings[]; };
#else
const int PER_OCTAVE = 8, NODES = 124, STEPS = 16, CHANCES = 304;     // as in ../developed.h
const float FIRST = -6.0, LOWEST = -8.0;
layout(std430, binding = 1) readonly buffer Coatings { Coating coatings[9]; float mass[NODES], heights[NODES], slopes[NODES], chance[CHANCES]; };
#endif

#ifndef FAST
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

// SplitMix64. A cell's stream depends on its place, the coating and the seed only. A place in it is just a count, STEP further for each
// number, so one can be had without those before it. As a draw its upper 24 bits lie inside (0, 1).
const uvec2 STEP = uvec2(0x7f4a7c15u, 0x9e3779b9u), STEP2 = uvec2(0xfe94f82au, 0x3c6ef372u), STEP3 = uvec2(0x7ddf743fu, 0xdaa66d2cu), STEP4 = uvec2(0xfd29f054u, 0x78dde6e5u);
uvec2 on(uvec2 place, uvec2 by) { uint low = place.x + by.x; return uvec2(low, place.y + by.y + (low < by.x ? 1u : 0u)); }
uint bitsAt(uvec2 place) { return mixed(place).y; }
float unit(uint bits) { return (float(bits >> 8) + 0.5) / 16777216.0; }
float drawAt(uvec2 place) { return unit(bitsAt(place)); }
// Our own cosine of a part of a full turn: a driver's would decide differently about a rejected draw and shift all that
// follow. Every fma here and below is meant: one rounding, on any card.
float cosine(float turn) {
    float halves = floor(fma(turn, 2.0, 0.5));
    float rest = fma(halves, 8.742278e-8, fma(turn, 6.2831853, halves * -3.141592741012573));
    float s = rest * rest;
    float c = fma(s, fma(s, fma(s, fma(s, fma(s, fma(s, 0.000000002087676, -0.00000027557319), 0.0000248015873), -0.001388888889), 0.04166666667), -0.5), 1.0);
    return halves == 1.0 ? -c : c;
}
// Normal distribution from the two draws at `place`, the first of them `bits`. It is cut at 2.5 sigma: beyond, the next two are taken.
float bell(uint bits, uvec2 place) { return sqrt(-2.0 * log(unit(bits))) * cosine(drawAt(on(place, STEP))); }
// Goes on to the two draws that count, and leaves the second alone. Only a first draw under exp(-2.5 * 2.5 / 2) = .0439 can lead
// beyond. UNSURE is .0442, which would give 2.4976: a thousandth to spare, where log, sqrt and cosine are right to a few millionths.
const uint UNSURE = 189837555u;
uint settle(inout uvec2 place) {
    uint bits = bitsAt(place);
    while (bits < UNSURE && abs(bell(bits, place)) > 2.5) bits = bitsAt(place = on(place, STEP2));
    return bits;
}

#endif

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

#ifndef FAST
// No crystal of this cell sees more: the largest amount in the pixels that lightOn may read for it. Places are a little wide
// because a card may divide with an error of 2.5 units in the last place.
float mostLight(ivec2 cell, uint channel) {
    vec2 at = vec2(2 * cell) / tile.pitch - 0.5, size = vec2(tile.picture - 1);
    ivec2 from = ivec2(clamp(floor(at - 0.02), vec2(0), size)), to = ivec2(clamp(floor(at + 2.0 / tile.pitch + 0.02) + 1.0, vec2(0), size));
    float most = 0.0;
    for (int y = from.y; y <= to.y; y++) for (int x = from.x; x <= to.x; x++) most = max(most, abs(lightAt(x, y, channel)));
    return most;
}

#endif
const float CUT = 3.75;                                                 // a cloud ends at this many sigma
void addCloud(Coating c, vec2 centre, float radius, ivec2 first, ivec2 step) {          // every step-th column and row from the first on
    float variance = fma(1.21 * radius, radius, c.cloud * c.cloud);
    float peak = c.mass * radius * radius * c.thickness / (variance * 6.27763224);    // 2 pi, less the part that is cut off
    float reach = fma(CUT, sqrt(variance), 0.03125);                   // a little wide; the distance decides below
    ivec2 from = max(ivec2(0), ivec2(ceil((centre - reach) * 2.0 - 0.5)) - tile.sampleAt);
    ivec2 to = min(tile.samples - 1, ivec2(floor((centre + reach) * 2.0 - 0.5)) - tile.sampleAt);
    for (int y = from.y + first.y; y <= to.y; y += step.y) for (int x = from.x + first.x; x <= to.x; x += step.x) {
        vec2 away = (vec2(tile.sampleAt + ivec2(x, y)) + 0.5) * 0.5 - centre;
        float squared = dot(away, away) / variance;
        if (squared > CUT * CUT) continue;
        uint dye = uint(fma(peak * exp(-0.5 * squared), ONE, 0.5));
        int at = y * tile.samples.x + x;
        atomicAdd(density[int(c.channel) * plane() + at], dye);
    }
}

#ifdef SHARE_WORK
const uint ROOM = 256u;
const int WIDE = 8, TALL = 4, LANES = WIDE * TALL;                      // lanes to a crystal, each with some of its columns and rows
shared vec4 developed[ROOM];                                            // centre, radius
shared uint found;
#endif

#ifdef FAST
#include "crystals_fast.glsl"
void exposeCell(Coating c, ivec2 cell) {
    Cell o = lookAt(c, cell);
    for (int i = 0; i < o.crystals; i++) {
        vec3 made = crystal(c, cell, o, i);
        if (made.z == 0.0) continue;
        uint slot = atomicAdd(found, 1u);
        if (slot < ROOM) developed[slot] = vec4(made, 0); else addCloud(c, made.xy, made.z, ivec2(0), ivec2(1));
    }
}
#else
void exposeCell(Coating c, ivec2 cell) {
    uvec2 stream = on(mixed(uvec2(cell)) ^ c.key, STEP);                // always at the next number
    int crystals = -1;                                                  // Poisson: draws until the product falls to emptyCell
    float left = 1.0;
    do { left *= drawAt(stream); stream = on(stream, STEP); crystals++; } while (left > c.emptyCell && crystals < 256);

    // A crystal needs x, y, two for the size, two for the speed, four for the photons, one for fog: always all of them, so light never
    // changes the stream. It develops if light * gain * radius^2 reaches -log(four), four being the product of the four draws.
    // The left side is at most `most`: the most light, and size and speed at their cut. So with four under exp(-most) it cannot, and
    // needs no size, no speed and no logarithm. The thousandth more is far above all rounding: the products and exp are right to
    // 2e-5 (Vulkan allows exp 3 + 2x units), log to 2^-21 or 3 units. Where exp becomes 0 nothing is left out.
    float edge = exp(2.5 * c.sizeSpread - 0.5 * c.sizeSpread * c.sizeSpread) * c.radius;
    float dark = exp(-1.001 * mostLight(cell, c.channel) * c.gain * exp(2.5 * c.speedSpread) * edge * edge - 0.001);
    for (int i = 0; i < crystals; i++) {
        uvec2 start = stream, sizeAt = on(start, STEP2);
        uint sizeBits = settle(sizeAt);
        uvec2 speedAt = on(sizeAt, STEP2);
        uint speedBits = settle(speedAt);
        uvec2 photon = on(speedAt, STEP2), fog = on(photon, STEP4);
        stream = on(fog, STEP);
        bool fogged = drawAt(fog) < c.fog;
        float four = drawAt(photon);                                    // it only gets smaller
        for (int n = 1; n < 4 && four >= dark; n++) four *= drawAt(photon = on(photon, STEP));
        if (tile.reversal != 0 ? fogged : four < dark && !fogged) continue;
        float x = (float(cell.x) + drawAt(start)) * 2.0;
        float y = (float(cell.y) + drawAt(on(start, STEP))) * 2.0;
        float radius = c.radius * exp(fma(c.sizeSpread, bell(sizeBits, sizeAt), -(0.5 * c.sizeSpread * c.sizeSpread)));
        if (tile.reversal != 0) {                                       // beyond the picture the light of its edge goes on
            if (four >= dark && lightOn(vec2(x, y) / tile.pitch, c.channel) * c.gain * exp(c.speedSpread * bell(speedBits, speedAt)) * radius * radius >= -log(four)) continue;
        } else if (!fogged) {
            float gain = c.gain * exp(c.speedSpread * bell(speedBits, speedAt));
            vec2 place = vec2(x, y) / tile.pitch;
            if (any(lessThan(place, vec2(0))) || any(greaterThanEqual(place, vec2(tile.picture)))) continue;
            if (lightOn(place, c.channel) * gain * radius * radius < -log(four)) continue;
        }
#ifdef SHARE_WORK
        uint slot = atomicAdd(found, 1u);
        if (slot < ROOM) { developed[slot] = vec4(x, y, radius, 0); continue; }
#endif
        addCloud(c, vec2(x, y), radius, ivec2(0), ivec2(1));
    }
}

#endif

void main() {
    ivec2 id = ivec2(gl_GlobalInvocationID.xy);
    Coating c = coatings[gl_GlobalInvocationID.z];
    bool inside = all(lessThan(id, tile.cells));
#ifdef SHARE_WORK
    if (gl_LocalInvocationIndex == 0u) found = 0u;
    barrier();
    if (inside) exposeCell(c, tile.cell + id);
    barrier();
    int lane = int(gl_LocalInvocationIndex) % LANES;
    for (uint i = gl_LocalInvocationIndex / uint(LANES); i < min(found, ROOM); i += uint(64 / LANES))
        addCloud(c, developed[i].xy, developed[i].z, ivec2(lane % WIDE, lane / WIDE), ivec2(WIDE, TALL));
#else
    if (inside) exposeCell(c, tile.cell + id);
#endif
}
