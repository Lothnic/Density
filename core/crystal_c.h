/* C API of the crystal engine (core/film/crystal.h) for the 1.x bridge: liblumencrystal.
   All buffers are owned by the caller. Functions return 0 on success, -1 on error
   (message from lumen_crystal_error, valid until the next call on the same thread). */
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int stock;      /* 0 colour (three layers), 1 mono (one layer) */
    double size;    /* crystal diameter scale, 1 = the stock's own; scaled medians must stay within 0.2-2 um
                       within 0.1-4: colour stock 0.71-4, mono 0.29-2.85 */
    double ev, kelvin, time, temp, push, halo;
    double gate;    /* long side of the image on film, mm */
} lumen_crystal_settings;

typedef struct {
    float x, y, z;              /* centre, um from the full image's top-left corner and the base */
    float diameter, thickness;  /* um */
    float photons;              /* expected absorbed photons */
    uint16_t hits;
    uint8_t layer, tabular, latent, developed;
} lumen_crystal;

void lumen_crystal_defaults(lumen_crystal_settings* s);
const char* lumen_crystal_error(void);
int lumen_crystal_layers(const lumen_crystal_settings* s);  /* layer count, or -1 */
/* Margin in image pixels the input needs for the region to equal a full-frame render. */
int lumen_crystal_margin(const lumen_crystal_settings* s, int full_width, int full_height);

/* Renders region (x, y, width, height) of a full_width x full_height frame.
   linear: float RGB of the region plus margin, (width + 2 margin) x (height + 2 margin), row-major.
   rgb: sRGB output, (width scale) x (height scale) x 3 floats. Optional (NULL to skip):
   density: layers x out_height x out_width dye density; developed: out_height x out_width bit masks;
   box (x0, y0, z0, x1, y1, z1 um) with crystals[capacity]: crystals centred in the box, *total counts all. */
int lumen_crystal_render(const lumen_crystal_settings* s, uint32_t seed, int frame, int full_width,
                         int full_height, int x, int y, int width, int height, int margin, int scale,
                         const float* linear, float* rgb, float* density, uint8_t* developed,
                         const float* box, lumen_crystal* crystals, size_t capacity, size_t* total);

#ifdef __cplusplus
}
#endif
