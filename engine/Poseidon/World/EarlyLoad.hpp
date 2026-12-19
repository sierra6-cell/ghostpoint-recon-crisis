#pragma once

#include <string>
#include <vector>

// Things loaded with the mission, not when first seen or needed in play: each
// stopped the game for a moment. Each has a switch to leave it out, to compare
// with the stutter log on: GHOSTPOINT_NO_EARLY=textures,wrecks,screens,ground
// (or all).
namespace Poseidon
{
class World;

namespace EarlyLoad
{
enum class What
{
    Textures, // of the mission's men, vehicles and weapons, with all their detail
    Wrecks,   // the parts thrown off destroyed vehicles
    Screens,  // the cockpit screens' and sights' shader programs
    Ground    // ahead of the camera, as it moves
};
// `without`: the switch's text
bool Enabled(What what, const char* without);
bool Enabled(What what);

// "data\x\T72.p3d" -> "t72"
std::string ModelKey(const char* shapeName);
// Whether the thing class `name` is a wreck part of one of the models
bool IsWreckPartOf(const char* name, const std::vector<std::string>& modelKeys);

// With the mission's vehicles all made, before the models' buffers are
void Models(World& world);
// After them, the loading screen still up
void Textures(World& world);
// The mission over: the parts held are let go
void Release();

// The squares of the ground (cells `cell` across) within `radius` of either the
// camera or where it is going, the nearest to the latter first
struct Cell
{
    int x, z;
    float distance2;
};
void GroundWanted(std::vector<Cell>& out, float x, float z, float toX, float toZ, float radius, float cell);
// Where the camera will be: `seconds` on, no more than `most` metres
void Ahead(float& x, float& z, float speedX, float speedZ, float seconds, float most);
} // namespace EarlyLoad
} // namespace Poseidon
