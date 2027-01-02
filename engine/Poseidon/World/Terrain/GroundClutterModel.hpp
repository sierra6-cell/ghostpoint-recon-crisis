#pragma once

// Ground clutter (grass, weeds) — the pure rules, shared by the renderer and
// the AI so that what a man lies hidden in on screen is what hides him from
// the enemy's eyes.
//
//   - Which ground grows what: ClassifySurface, from a terrain texture's
//     file name and its CfgSurfaces soundEnviron.
//   - Where it grows thick or thin: ClutterPatch, a world-anchored value noise
//     (the GLSL in EngineGL33_Grass.cpp carries the same hash, bit for bit).
//   - How much it hides: GrassConcealment.
//
// No engine globals here; see GroundClutter.* for the landscape side.

#include <cstdint>
#include <string_view>

namespace Poseidon::GroundClutter
{

enum class Kind : std::uint8_t
{
    None,   // sand, rock, roads, concrete, water
    Grass,  // meadows: thick, knee high
    Field,  // crops / long dry grass: taller, yellower
    Forest, // forest floor: sparse, short, darker
    Dirt,   // bare earth / default: a few tufts
};

struct Clutter
{
    Kind kind = Kind::None;
    float density = 0;  // fraction of the ground covered (0..1)
    float height = 0;   // a typical blade's height (m)
    float tint = 0;     // 0 lush green .. 1 dry straw
};

// The clutter a terrain texture grows. `textureName` is the texture's path as
// the landscape names it (e.g. "data\\tr_trava.pac"); `soundEnv` its surface's
// soundEnviron ("grass", "forest", "sand", ...). The file name decides when it
// names the ground plainly; otherwise the sound environment does.
Clutter ClassifySurface(std::string_view textureName, std::string_view soundEnv);

// A short human-readable name for logs.
const char* KindName(Kind kind);

// The world-anchored patchiness at (x, z): 0..1, smooth over ~6 m. Same hash
// as the grass vertex shader.
float ClutterNoise(float x, float z);

struct Patch
{
    float density = 1; // multiplies the surface's density
    float height = 1;  // multiplies its height
};
Patch ClutterPatch(float x, float z);

// What actually grows at a spot: the surface's clutter shaped by the patch.
Clutter ClutterWithPatch(const Clutter& surface, float x, float z);

// A man's exposed height for his stance (Man::StanceSize: ~0.3 lying, 1 standing).
float BodyHeightForStance(float stanceSize);

// How much of a man the grass round him hides from an observer (0 none .. 1 all).
//   density      — the grass's cover there (0..1)
//   grassHeight  — its typical height (m)
//   bodyHeight   — the man's exposed height (BodyHeightForStance)
//   distance     — observer to man (m)
//   viewerAbove  — the observer's eye above the man's ground (m)
// Grass hides what is below its top, seen low across it: looking down into it
// from a hill or an aircraft, or from a few metres away, it hides little.
float GrassConcealment(float density, float grassHeight, float bodyHeight, float distance, float viewerAbove);

// The radius the grass is drawn to for a Terrain Detail tier (GraphicsConfig
// Tier as int: 1 Low .. 5 Extreme). 0 = no grass drawn.
float DrawRangeForTerrainTier(int tier);

} // namespace Poseidon::GroundClutter
