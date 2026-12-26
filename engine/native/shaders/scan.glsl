// The scanner: one group of 32 lanes averages the light over one output pixel, blurred by 1 um, and takes its density.
// CACHED: transmit has already turned the density into light.
#include "transmission.glsl"
layout(local_size_x = 32) in;
layout(std430, binding = 3) writeonly buffer Result { vec4 result[]; };
shared float rowWeight[800];                                            // pitch 384 um and the margin need 790
shared vec4 part[32];

float normalBelow(float x) {                                            // integral of the bell curve up to x
    float a = abs(x), n = fma(0.2316419, a, 1.0), t = 1.0 / n;
    float curve = 0.3989422804 * exp(-0.5 * a * a) * t;
    float series = fma(t, fma(t, fma(t, -1.821255978 + 1.330274429 / n, 1.781477937), -0.356563782), 0.319381530);
    return x >= 0.0 ? fma(-curve, series, 1.0) : curve * series;
}
float weight(int at, float corner) {                                    // of a row or column of samples in the pixel at `corner`
    float toPixel = fma(-0.5 - float(at), 0.5, corner);
    return normalBelow(toPixel + tile.pitch) - normalBelow(toPixel);
}

vec3 lightThrough(int at) {
#ifdef CACHED
    if (tile.silver != 0) return vec3(uintBitsToFloat(density[at]));
    return uintBitsToFloat(uvec3(density[at], density[plane() + at], density[2 * plane() + at]));
#else
    return transmission(at);
#endif
}

void main() {
    int lane = int(gl_LocalInvocationIndex);
    ivec2 id = ivec2(gl_WorkGroupID.xy);
    vec2 corner = vec2(tile.pixel + id) * tile.pitch;
    ivec2 from = ivec2(floor((corner - 3.5) * 2.0)), to = ivec2(ceil((corner + tile.pitch + 3.5) * 2.0));
    for (int y = from.y + lane; y <= to.y; y += 32) rowWeight[y - from.y] = weight(y, corner.y);
    barrier();
    vec4 sum = vec4(0);                                                 // light, weight
    for (int x = from.x + lane; x <= to.x; x += 32) {
        float columnWeight = weight(x, corner.x);
        for (int y = from.y; y <= to.y; y++)
            sum += columnWeight * rowWeight[y - from.y] * vec4(lightThrough((y - tile.sampleAt.y) * tile.samples.x + (x - tile.sampleAt.x)), 1);
    }
    part[lane] = sum;
    for (int half_ = 16; half_ > 0; half_ /= 2) {                       // always the same pairs, so both variants round alike
        barrier();
        if (lane < half_) part[lane] += part[lane + half_];
    }
    if (lane == 0) result[id.y * tile.resultWidth + tile.resultAt + id.x] = vec4(log(max(part[0].xyz / part[0].w, vec3(1e-10))) * -0.434294462, 1);
}
