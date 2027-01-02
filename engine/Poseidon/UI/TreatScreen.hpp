#pragma once
// A casualty being treated by the player (the medic system, docs/MEDIC-PLAN.md):
// the body lying on its side, his condition, and the tools at hand. A click
// near a wound marks it and says what it is; a tool, then the place, treats
// it. The game goes on meanwhile.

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
} // namespace TreatScreen
} // namespace Poseidon
