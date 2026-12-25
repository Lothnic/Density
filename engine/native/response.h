// How dense an even area of each film becomes at any exposure: the proof's stand-in for the crystals.
#pragma once
namespace film {
// Dye density of the red, green and blue record after exposing record `record` (0 red, 1 green, 2 blue) alone. 256 steps over 40 stops,
// the first at 2^-20 of the light a record receives. Silver has one record; ask for 0.
const float (*response(int stock, int record))[3];
}
