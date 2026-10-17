#pragma once

// Military-style grid references for the map and radio.
//
// Replaces the alphanumeric "Ca52" style grid with numeric eastings and
// northings counted in 100 m squares from the map's south-west corner, so a
// position reads as a 6-figure reference such as "034071" (easting 034,
// northing 071).

namespace Poseidon::GridReference
{
// Size of one grid square in metres; a 6-figure reference resolves to this.
constexpr float SquareSize = 100.0f;
// Spacing of the major (kilometre) grid lines.
constexpr float MajorSize = 1000.0f;

// Grid square index along an axis: floor(coord / step), wrapped into
// [0, modulus) so positions off the map's west or south edge stay valid.
int SquareIndex(float coord, float step, int modulus);

// Writes the 6-figure reference "EEENNN" for a world position. worldX grows
// east, worldZ grows north (the engine's ground plane). out must hold 7 chars.
void Format6(float worldX, float worldZ, char* out);

// Writes the edge label for grid line `index` drawn every `step` metres:
// 3 digits for 100 m lines ("034"), 2 digits for 1 km lines ("03"), matching
// how the leading digits of a 6-figure reference are read off a paper map.
// out must hold 4 chars.
void FormatAxisLabel(int index, float step, char* out);

// Line spacing for the map at the given zoom: 100 m when the 100 m squares
// would be at least minPixels wide on screen, 1 km otherwise.
float LineStep(float pixelsPerMetre, float minPixels);
} // namespace Poseidon::GridReference
