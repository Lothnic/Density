#pragma once
// A photograph as the light of its scene: camera RAW, or any normal picture with the camera's own curve taken back, so
// that the film gets the same from both (docs/paper.md).
#include <filesystem>
#include <optional>
#include <string>
#include "image.h"
#include "recipe.h"

namespace latent {

struct Photo {
    Image linear;                       // linear sRGB, upright: .18 is grey, nothing is below 0. White is 2.42 in a
                                        // normal picture; RAW is as bright as the JPEG inside it and may go higher
    int fullWidth = 0, fullHeight = 0;  // upright size of the file itself
    std::string captured;               // "YYYY-MM-DDTHH:MM:SS" as the camera wrote it, or empty
    bool raw = false;
    // Colour temperature of the light in the scene, which the camera's white balance took out of `linear`: from the RAW
    // file's multipliers, or what a JPEG says about itself. 0: unknown.
    double kelvin = 0;
    // What a lamp that was cut off reads in `linear`, each colour: 2.42, or where all of a sensor's colours end. The film
    // takes it for brighter (docs/silver.md). 0: this file has no such end.
    double white = 0;
};

// `side` > 0: no larger than needed for a long side of `side` px (faster and smaller: reduced JPEG or half-size RAW
// decode, then averaged in linear light). 0: the full picture. Throws std::runtime_error with a sentence a
// photographer understands ("This file isn't a picture Density can open.").
Photo openPhoto(const std::filesystem::path& file, int side = 0);

// The photograph as the camera or its owner finished it, for the screen: what to hold a print against. Upright, at most
// `side` px long, never enlarged; 0: the full picture. RAW gets the camera's usual curve, at the brightness of its JPEG.
Rgb8 asTaken(const std::filesystem::path& file, int side = 0);

// Cameras finish a picture for the screen: deeper shadows, and nearly four stops of highlights pressed into two and a
// half. This takes the usual amount of that back: linear sRGB on the screen, 0..1, to light in the scene.
Vec3 sceneLight(const Vec3& shown);
constexpr float cameraWhite = 2.42f;  // what white becomes: 3.75 stops over grey

// Lower-case extensions with the dot, for file dialogs and dropped folders.
bool looksLikePhoto(const std::filesystem::path& file);

// Automatic exposure, in stops for Shot::meter. The same photo gives the same answer (within .05) at any size from
// 480 px up, so the proof and the negative agree.
double meter(const Image& linear);

}  // namespace latent
