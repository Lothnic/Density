#pragma once
#include <cstdint>
#include <vector>
#include <string>
using uint=uint32_t;
struct Params {
#include "fields.inc"
};
static_assert(sizeof(Params)==112);
struct Options {
    uint seed,frame;
    int tile,backend,layers,reversal;
    float intensity,amount,chroma,iso,size,coefficient;
    float radius,halo,red,green,blue,gate;
    float threshold,clip,keep,broad;
    float shadows,midtones,highlights,crisp,diffusion,span;
};
#ifdef WITH_VULKAN
std::string deviceName(bool hardware);
void dispatch(float* host,int total,int start,int rgb,const std::vector<Params>& passes);
#endif
extern "C" const char* lumen_device(int backend);
extern "C" const char* lumen_render(const float* src,float* dst,int w,int h,
                                    const float* lut,int edge,const Options* settings);
