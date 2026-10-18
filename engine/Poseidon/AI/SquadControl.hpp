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

#include <vector>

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

// Ghost Recon rules of engagement.
enum class Rules
{
    Recon,    // stealthy, fire only when fired upon
    Assault,  // move with purpose, engage what they see
    Suppress, // careful, fire at will, spread out
};
const char* RulesName(Rules rules);

// Team orders, to the living soldiers of `team` (TeamMain = the whole squad)
// other than the player. Each returns false when there is nobody to order.
bool OrderHold(AIGroup* group, Team team);                            // stop where they are
bool OrderAdvance(AIGroup* group, Team team, Vector3Par destination); // move there
bool OrderRegroup(AIGroup* group, Team team);                         // back into formation
bool OrderRules(AIGroup* group, Team team, Rules rules);

// Bounding overwatch to `destination`: one fire team moves a bound (about
// 40 m) while the other kneels and covers towards the destination, then they
// swap, leapfrogging until both are there. `first` is the team that moves
// first (TeamMain = Alpha). Needs soldiers in both teams; false otherwise.
// Any other team order (or a new bound) ends it.
bool OrderBound(AIGroup* group, Team first, Vector3Par destination);
bool IsBounding();
void StopBounding();       // the teams stay where they are
void StopPlans(Team team); // bounding and the team's route (TeamMain: both teams)

// Map orders: each fire team follows a route of waypoints, as one unit,
// and holds at the last one, facing the way it was ordered (if it was).
struct RoutePoint
{
    Vector3 position;
    Vector3 facing; // horizontal unit direction, or zero for none
};
// The team the order keys (and map clicks) command: Alpha, Bravo, or
// TeamMain for the whole squad.
Team SelectedTeam();
// Adds a waypoint to the end of the team's route (append) or starts a new
// route with it. Returns its index, or -1 when the team has nobody left.
int AddRoutePoint(AIGroup* group, Team team, Vector3Par position, bool append);
void SetRouteFacing(Team team, int index, Vector3Par towards);
const std::vector<RoutePoint>& Route(Team team); // still to go, the next first
void ClearRoute(Team team);
// The team's leader: its living soldier in the lowest slot, not the player.
AIUnit* TeamLeaderOf(AIGroup* group, Team team);

// Per frame, from World::Simulate: the squad keys (next/previous soldier,
// select Alpha/Bravo, team orders) and fire team assignment for the
// player's group. Orders go to the team last selected with its key (pressing
// it again goes back to the whole squad).
void Update();
} // namespace Squad
} // namespace Poseidon
