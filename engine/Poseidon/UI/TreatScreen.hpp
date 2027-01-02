#pragma once
// A casualty being treated by the player (the medic system, docs/MEDIC-PLAN.md):
// his own picture, lying with his head to the left, his condition, and the tools at hand. A click
// near a wound marks it and says what it is; a tool, then the place, treats
// it. The game goes on meanwhile.

#include <Poseidon/UI/WeaponSelect.hpp>

namespace Poseidon
{
class Man;

namespace TreatScreen
{
bool Open(Man* helper, Man* casualty);
void Close();
bool IsOpen();
// (ImGui, between NewFrame and Render)
void Draw();
void SetTextureFunctions(WeaponSelect::TextureMaker make, WeaponSelect::TextureFreer free);
} // namespace TreatScreen
} // namespace Poseidon
