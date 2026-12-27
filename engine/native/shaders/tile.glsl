// What all stages that work on a tile share. Pixels, samples and cells are counted from the picture's corner,
// so neighbouring tiles agree about every crystal between them; only the buffers start at the tile.
layout(push_constant) uniform Tile {
    ivec2 pixel, pixels;            // first output pixel and how many
    ivec2 sampleAt, samples;        // density samples, 0.5 um apart
    ivec2 cell, cells;              // coating cells, 2 um wide
    ivec2 picture, windowAt;        // size of the light field and where its uploaded window starts
    int windowWidth;
    float pitch;                    // um of film per output pixel
    int silver;                     // one density per sample instead of three
    int resultWidth, resultAt;      // a batch's tiles lie side by side in the result
    int reversal;                   // a slide: the dye comes from the crystals that light did not reach
} tile;

// Whole numbers, so the order of additions is free. First all samples of the red record, then green, then blue: a cloud adds to
// neighbours of one record, and the card puts additions side by side in memory together.
layout(std430, binding = 2) buffer Density { uint density[]; };
int plane() { return tile.samples.x * tile.samples.y; }
const float ONE = 1048576.0;                                            // density 1.0
