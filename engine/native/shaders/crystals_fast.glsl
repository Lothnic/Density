// DENSITY_ENGINE_GRAIN=fast: only the crystals that develop, see ../developed.h. Other crystals than the exact path's, but as many,
// as large and as scattered. Included by crystals.glsl in the place of its exposeCell.

// A PCG hash (Jarzynski and Olano, "Hash Functions for GPU Rendering", 2020): four words in, four mixed ones out.
uvec4 hashed(uvec4 v) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.w; v.y += v.z * v.x; v.z += v.x * v.y; v.w += v.y * v.z;
    v ^= v >> 16;
    v.x += v.y * v.w; v.y += v.z * v.x; v.z += v.x * v.y; v.w += v.y * v.z;
    return v;
}
float unit(uint bits) { return (float(bits >> 8) + 0.5) / 16777216.0; }

float logChance(float logPhotons) {
    float at = (logPhotons - LOWEST) * float(STEPS);
    if (at < 0.0) return chance[0] + at * (4.0 / float(STEPS));
    int i = min(int(at), CHANCES - 2);
    return mix(chance[i], chance[i + 1], min(at - float(i), 1.0));
}
// The most light in the pixels that lightOn may read for this cell.
float mostLight(ivec2 cell, uint channel) {
    vec2 at = vec2(2 * cell) / tile.pitch - 0.5, size = vec2(tile.picture - 1);
    ivec2 from = ivec2(clamp(floor(at - 0.02), vec2(0), size)), to = ivec2(clamp(floor(at + 2.0 / tile.pitch + 0.02) + 1.0, vec2(0), size));
    float most = 0.0;
    for (int y = from.y; y <= to.y; y++) for (int x = from.x; x <= to.x; x++) most = max(most, lightAt(x, y, channel));
    return most;
}

struct Cell { uvec3 key; int node; float usual, fogged; int crystals; };
Cell lookAt(Coating c, ivec2 cell) {
    uvec4 mixed = hashed(uvec4(cell, c.key));
    Cell o;
    o.key = mixed.xyz;
    o.usual = c.gain * c.radius * c.radius;
    float photons = log2(max(mostLight(cell, c.channel) * o.usual, 1e-30));
    o.node = clamp(int(ceil((photons - FIRST) * float(PER_OCTAVE))), 0, NODES - 1);
    float fog = c.fog * mass[NODES - 1], all = (1.0 - c.fog) * mass[o.node] + fog;
    o.fogged = fog / all;
    // Poisson by adding up the chances of 0, 1, 2 ... crystals. In the far end rounding may leave the sum short of the draw: enough then.
    float mean = -log(c.emptyCell) * all, p = exp(-mean), u = unit(mixed.w);
    o.crystals = 0;
    while (u >= p && (p > 1e-8 || float(o.crystals) < mean)) { u -= p; o.crystals++; p *= mean / float(o.crystals); }
    return o;
}
// Crystal i of a cell: centre and radius, or radius 0 if it does not develop.
vec3 crystal(Coating c, ivec2 cell, Cell o, int i) {
    uvec4 bits = hashed(uvec4(o.key, i));
    float u = unit(bits.w);
    bool fogged = u < o.fogged;                                         // develops without light
    // log2(size^2) of a bell curve that is shifted by what the slope of the chance asks for, and cut where all sizes end.
    float slope = fogged ? 0.0 : slopes[o.node];
    float b = sqrt(-2.0 * log(unit(bits.y))) * cos(6.2831853 * unit(bits.z)) + 2.0 * slope * c.sizeSpread;
    if (abs(b) > 2.5) return vec3(0);
    float size = 2.885390082 * (c.sizeSpread * b - 0.5 * c.sizeSpread * c.sizeSpread);
    vec2 centre = (vec2(cell) + (vec2(bits.x >> 16, bits.x & 0xffffu) + 0.5) / 65536.0) * 2.0;
    if (!fogged) {
        vec2 place = centre / tile.pitch;
        if (any(lessThan(place, vec2(0))) || any(greaterThanEqual(place, vec2(tile.picture)))) return vec3(0);
        float chance = logChance(log2(max(lightOn(place, c.channel) * o.usual, 1e-30)) + size) - heights[o.node] - slope * size;
        if ((u - o.fogged) / (1.0 - o.fogged) >= exp2(chance)) return vec3(0);
    }
    return vec3(centre, exp2(0.5 * size) * c.radius);
}
