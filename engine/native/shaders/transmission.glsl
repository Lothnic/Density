// The light that passes one density sample.
#include "tile.glsl"
vec3 transmission(int at) {
    vec3 seen;
    if (tile.silver != 0) seen = vec3(float(density[at]) / ONE);
    else {                                                              // what each dye absorbs in red, green and blue
        vec3 dye = vec3(density[at], density[plane() + at], density[2 * plane() + at]) / ONE;
        seen = vec3(0.84, 0.08, 0.025) * dye.x + vec3(0.015, 0.98, 0.17) * dye.y + vec3(0.002, 0.04, 0.92) * dye.z;
    }
    return exp(-2.30258509 * seen);
}
