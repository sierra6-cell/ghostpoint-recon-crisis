#pragma once

#include <string_view>

namespace Poseidon::TextureBump
{

// How strongly a texture's own brightness is read as relief (dark = dents,
// light = bumps) when the sun lights it per pixel. 0 = flat. Plain
// surfaces (ground, rock, wood, concrete, plain-painted vehicles) get
// relief; textures whose dark parts are paint, not shape (camouflage,
// markings, text, faces, uniforms), sky, water, glass, lights, effects,
// sights and anything with alpha (leaves, decals) stay flat.
float StrengthForTexture(std::string_view textureName, bool hasAlpha);

// A texture with a made-ahead height map next to it (<name>_bump.paa,
// grey 0.5 = flat, its contrast already scaled): this strength, whatever
// its name says. One texel's full 0..1 step tilts the surface 8:1.
inline constexpr float kHeightMapStrength = 8.0f;

// Ground (terrain) textures: their height maps are read this much stronger,
// so the relief shows at the low, grazing angles the ground is seen at.
inline constexpr float kGroundHeightMapBoost = 1.75f;

// Whether the texture is ground (corner-coded terrain, grass, field, forest
// floor, dirt, sand, rock).
bool IsGroundTexture(std::string_view textureName);

// How much a texture's dark, grey parts shine like metal (guns: blued or
// parkerised steel, black finish): a sun glint and a sky sheen at grazing
// angles. 1 for weapon textures, else 0 (alpha textures stay 0).
// Glass returns kGlass instead (whole surface, sharper glint, sky reflection).
inline constexpr float kGlass = 3.0f;
// the sea: its own shading in the detail shader (bumpCtl.z above 4.5)
inline constexpr float kWater = 5.0f;
// gun metal levels (MetalForTexture; below kGlass's 2.5 threshold in the shader)
inline constexpr float kMetalWest = 0.6f;
inline constexpr float kMetalM60 = 2.0f;
float MetalForTexture(std::string_view textureName, bool hasAlpha);

// What the thermal sight sees a texture as (how it heats and cools over the
// day), 0 = not known (walls, painted things: masonry-like).
enum ThermalClass : int
{
    kThermalDefault = 0,
    kThermalAsphalt = 1,  // roads, runways: soak up heat, warm all night
    kThermalStone = 2,    // concrete, rock, brick, stone walls
    kThermalSoil = 3,     // bare earth, sand, dirt tracks: hot by day, cool fast
    kThermalGrass = 4,    // grass, crops: near the air's temperature
    kThermalFoliage = 5,  // leaves, needles, bushes: near the air's, even
    kThermalWood = 6,     // planks, trunks, bark
    kThermalSheet = 7,    // tin and sheet-metal roofs: hot in sun, very cold at night
    kThermalGround = 8,   // terrain: told apart by its colour in the shader
    kThermalCloth = 9,    // tents, nets, canvas: near the air's
    kNeedles = 16,        // added to foliage: a conifer's needles (green all winter; the shaders' GpNeedles)
};
int ThermalClassForTexture(std::string_view textureName, bool hasAlpha);

} // namespace Poseidon::TextureBump
