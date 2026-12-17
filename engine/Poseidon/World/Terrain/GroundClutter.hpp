#pragma once

// Ground clutter (grass) on the live landscape: the grid the renderer grows
// grass on, and what the grass at a spot hides from the AI. The rules
// themselves are in GroundClutterModel.*.

#include <Poseidon/World/Terrain/GroundClutterModel.hpp>

namespace Poseidon
{
class Landscape;
class Scene;
class EntityAI;

namespace GroundClutter
{

// Bring the grass grid round the camera up to date and hand it to the engine
// to draw. Called once per landscape draw, after the opaque objects.
void DrawForScene(const Landscape& land, Scene& scene);

// What grows at (x, z) of the landscape: nothing on roads, floors, bridges,
// under water or on cliffs; else the ground's clutter, patchy.
Clutter At(const Landscape& land, float x, float z);

// Multiplies `target`'s concealment (EntityAI::GetHidden, 1 = in plain view)
// for `viewer` `distance` metres away: a man lying in the grass is hidden.
float HiddenFactor(const EntityAI* viewer, const EntityAI* target, float distance);

} // namespace GroundClutter
} // namespace Poseidon
