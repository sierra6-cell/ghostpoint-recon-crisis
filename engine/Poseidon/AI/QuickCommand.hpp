#pragma once

#include <Poseidon/Graphics/Rendering/Draw/Font.hpp>

namespace Poseidon
{
class AIGroup;

// The quick command menu: a wheel of orders round the middle of the view, for
// the squad's leader. On foot the next target key (Tab) opens it, in a vehicle or
// with a weapon that locks on that key held (tapped, it is the next target).
// The marker in the middle of the view shows where the orders go. The mouse
// picks (held right, it looks round instead), the wheel changes the team, a
// left click or letting go of the key on an order gives it.
namespace QuickCommand
{
// From Squad::Update, before the other squad keys.
void Update(AIGroup* group, bool leader);
bool IsOpen();
// The next target key tapped where holding it opens the menu (read once).
bool TargetTapped();
void Draw(Font* font);
} // namespace QuickCommand
} // namespace Poseidon
