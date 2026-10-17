#pragma once

// Ghost Recon squad play: the player can take over any soldier of his squad,
// and the squad is split into two fire teams, Alpha and Bravo.
//
// Switching moves the player into the other soldier and makes him the group
// leader, so the player commands the squad from whichever body he is in; the
// soldier he leaves goes back to the AI. Fire teams use the engine's unit
// teams: Alpha is the red team, Bravo the green one. Selecting a team selects
// its soldiers for the command menu, so the next order goes to that team.

#include <Poseidon/AI/AIGroup.hpp>

namespace Poseidon
{
class AIUnit;

namespace Squad
{
constexpr Team Alpha = TeamRed;
constexpr Team Bravo = TeamGreen;

// Moves the player into `target`, a living soldier of the player's own group.
// Returns false (and changes nothing) when that is not possible.
bool SwitchPlayerTo(AIUnit* target);

// Switches to the next (+1) or previous (-1) living soldier of the player's
// group, in slot order, wrapping round.
bool SwitchToNext(int direction);

// Splits a Ghost Recon squad into fire teams when none are assigned: the
// first half of the slots (the leader's) is Alpha, the rest Bravo. Only
// groups of Ghost Recon soldiers (class names starting "GR_") are touched.
void AssignFireTeams(AIGroup* group);

// Selects the soldiers of a fire team (not the player) for the command menu.
// Returns how many were selected.
int SelectTeam(AIGroup* group, Team team);

// Per frame, from World::Simulate: the squad keys (next/previous soldier,
// select Alpha/Bravo) and fire team assignment for the player's group.
void Update();
} // namespace Squad
} // namespace Poseidon
