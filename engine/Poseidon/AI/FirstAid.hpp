#pragma once
#include <string>
// Men going to treat a casualty of ours (the medic system, docs/MEDIC-PLAN.md):
// one of the player's squad, called to him ("Call for aid"), and the other
// teams' men on their own. What they do for him, and how long it takes, is the
// treatment screen's own rules (Casualty.hpp), without the screen.

namespace Poseidon
{
class AIGroup;
class Man;

namespace FirstAid
{
// From Squad::Update, every frame.
void Update();
// A man of the player's squad sent to `casualty`: the medic, else the nearest
// rifleman. False (and a hint why) when nobody can go.
bool CallForAid(Man* casualty);
// The nearest casualty of ours round `at` (within `reach` m) nobody is with, or null.
Man* NearestCasualty(Vector3Par at, float reach);
std::string NameOf(const Man* man); // "2, Miller", another team's "Miller"
// Someone is going to him, or at work on him.
bool IsHelped(const Man* casualty);
// The player himself is at work on him (the treatment screen): nobody else is.
void PlayerTreats(Man* casualty, bool on);
} // namespace FirstAid
} // namespace Poseidon
