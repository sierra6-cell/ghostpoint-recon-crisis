#pragma once

// Ghost Recon squad play: the player can take over any soldier of his squad,
// and the squad is split into fire teams, Alpha, Bravo and (big squads) Charlie.
//
// Switching moves the player into the other soldier and makes him the group
// leader, so the player commands the whole squad from whichever body he is in
// (as in Ghost Recon, where nobody else leads); the
// soldier he leaves goes back to the AI. Fire teams use the engine's unit
// teams: Alpha is the red team, Bravo the green one. Selecting a team selects
// its soldiers for the command menu, so the next order goes to that team.

#include <Poseidon/AI/AIGroup.hpp>

#include <vector>

namespace Poseidon
{
class AIUnit;
class Person;
class EntityAI;

namespace Squad
{
constexpr Team Alpha = TeamRed;
constexpr Team Bravo = TeamGreen;
constexpr Team Charlie = TeamBlue; // empty until soldiers are put in it (command menu, Team Blue)
constexpr Team FireTeams[] = {Alpha, Bravo, Charlie};

const char* TeamName(Team team); // "Alpha", "Bravo", "Charlie", "Squad" (TeamMain)

// A stock campaign's mission or one of the game's own single missions (not
// the mod's missions, the dynamic campaign's, nor the editor's).
bool IsStockMission();
// Squad play (switching soldiers by key, going on in another soldier after
// death, fire teams split) is for every mission but a stock one the player
// does not begin in command: there he is who the mission made him, its
// scripts and its leader's waypoints as they were written (the owner 12-04).
bool SquadPlayAllowed();

// The stock missions' AI (the owner 12-05). In one (StockSenses: kept from Update,
// cheap to ask) the vehicles' crews are the stock game's: radar where there
// is a scanner, night vision as it was, none of our sights' and crews' extras;
// its helicopters fly and fight as the stock game's (no stand-off, no breaking
// off, the gunner waiting for the word) and tank commanders stay off their
// machine guns. Its infantry keep our AI, but no squad goes off to look at
// something it cannot make out (its scripts' waypoints held). And nobody sees
// farther than the view distance the mission was made for (StockSightLimit:
// its own setViewDistance, else its Intel's, else 900 m; 0 outside a stock
// mission), whatever the player's: its "detected by" triggers, its ambushes
// and its patrols as their maker saw them.
bool StockSenses();
float StockSightLimit();
// An AI group (or a soldier of one) in a stock mission that has no player in it:
// the stock game's AI, as its missions and cutscenes were made for (the owner 12-06),
// but in COMBAT ours under fire (UnderFire: suppressing, returning fire,
// pinned down; no moves of their own, retreats or contact drills), smoke
// popped when pinned and at night flares over enemy it knows of
// (StockGroupThink; the owner 12-06). The player's own group keeps all of ours.
bool StockAI(const AIGroup* group);
bool StockAI(const AIUnit* unit);
// setViewDistance from a mission's script (the distance it was made for).
void NoteScriptViewDistance(float metres);

// Moves the player into `target`, a living soldier of the player's own group.
// Returns false (and changes nothing) when that is not possible.
bool SwitchPlayerTo(AIUnit* target);

// A soldier the player put in a stance and switched away from keeps it until
// he is given an order (`ordered`: back to his team's ordered stance) or a
// stance (not). Called for each soldier an order or a stance is given to.
void ReleaseHeldStance(AIUnit* unit, bool ordered);

// Ghost Recon: the mission goes on while the squad lives. Called every frame
// of a single-player mission: with the player alive it notes his squad; once
// he is dead it plays a Ghost Recon death sting, lets the death be seen for
// DeathPause seconds, then puts him in the next living soldier of his fire
// team (of the squad, when the team is gone), who then commands the squad.
// Returns false when nobody is left: the mission is lost.
constexpr float DeathPause = 2.5f;
void NotePlayerAlive(AIUnit* player);
bool ContinueAfterDeath();
// Whether a soldier of the player's squad other than him still lives.
bool FightsOn();
// The player killed while his squad fought on: his death camera script
// (onPlayerKilled.sqs, which brings up the end of the mission) held back.
// Should the squad then fall before he goes on in another soldier (all of
// them killed at once), ContinueAfterDeath plays it after all, or the mission
// would never end (the owner 11-27). PlayPlayerKilled starts it (Man::KilledBy's).
void NoteDeathUnseen(Person* dead, EntityAI* killer);
void PlayPlayerKilled(Person* dead, EntityAI* killer);

// Switches to the next (+1) or previous (-1) living soldier of the player's
// group, in slot order, wrapping round.
bool SwitchToNext(int direction);

// Splits the player's squad (Ghost Recon's or stock) into fire teams when none
// are assigned, in slot order: up to six men two teams (Alpha, Bravo), more
// three (and Charlie).
void AssignFireTeams(AIGroup* group);

// Selects the soldiers of a fire team (not the player) for the command menu.
// Returns how many were selected.
int SelectTeam(AIGroup* group, Team team);

// Ghost Recon rules of engagement.
enum class Rules
{
    Recon,    // stealthy, hold fire
    Assault,  // move with purpose, engage what they see
    Aggressive, // careful, fire at will (covering fire), spread out
    Suppress,   // a waypoint's only: the team stays where it is and fires at the
                // waypoint (and enemy known there); nothing follows it
    ReturnFire, // move with purpose, hold fire till fired at, then fire back at
                // those who did, and hold again once they are quiet (the owner 12-29)
};
const char* RulesName(Rules rules);

// Stance a team is ordered to keep (Auto: the soldiers choose).
enum class Stance
{
    Auto,
    Up,
    Crouch,
    Prone,
};
const char* StanceName(Stance stance);

// How fast a team moves: walk, the normal pace, or as fast as it can.
enum class Pace
{
    Walk,
    Normal,
    Fast,
};
const char* PaceName(Pace pace);

// How a team moves together: its formation, and how far apart its soldiers keep.
enum class Formation
{
    File,     // one behind the other
    Staggered, // a staggered column
    Wedge,
    Line,
};
const char* FormationName(Formation formation);
enum class Spacing
{
    Tight,
    Normal,
    Wide,
};
const char* SpacingName(Spacing spacing);
float SpacingFactor(Spacing spacing); // on the formation's usual distances

// A team's standing orders; each waypoint carries its own, which the team
// takes up on the leg to it.
struct Orders
{
    Rules rules = Rules::Assault;
    Stance stance = Stance::Auto;
    Pace pace = Pace::Normal;
    Formation formation = Formation::Wedge;
    Spacing spacing = Spacing::Normal;
};
// The team's current orders (TeamMain: the whole squad's), which new
// waypoints of the team are given.
const Orders& TeamOrders(Team team);

// Team orders, to the living soldiers of `team` (TeamMain = the whole squad)
// other than the player. Each returns false when there is nobody to order.
bool OrderHold(AIGroup* group, Team team);                            // stop where they are
bool OrderAdvance(AIGroup* group, Team team, Vector3Par destination); // move there
bool OrderRegroup(AIGroup* group, Team team);                         // back into formation
bool OrderRules(AIGroup* group, Team team, Rules rules);
bool OrderStance(AIGroup* group, Team team, Stance stance);
bool OrderPace(AIGroup* group, Team team, Pace pace);
// All three at once, and remembered as the team's orders.
bool OrderAll(AIGroup* group, Team team, const Orders& orders);

// Bounding overwatch to `destination`: one fire team moves a bound (about
// 20 m) while the other kneels and covers towards the destination, then they
// swap, leapfrogging until both are there. `first` is the team that moves
// first (TeamMain = Alpha). Needs soldiers in both teams; false otherwise.
// Any other team order (or a new bound) ends it.
bool OrderBound(AIGroup* group, Team first, Vector3Par destination);
// The whole squad to `destination`: by bounding overwatch (Alpha first), at
// a walk or the normal pace; straight there when ordered to move fast (or a
// team is empty). Returns false when there is nobody to order; `bounding`
// says which it was.
bool AdvanceSquad(AIGroup* group, Vector3Par destination, bool* bounding = nullptr);
// A fire team to `destination`: in two elements (the team leader's and the
// rest) leapfrogging 20 m bounds, one moving while the other covers; straight
// there when ordered to move fast or with one man left. Each leg of a team's
// route goes the same way. TeamMain: AdvanceSquad.
bool AdvanceTeam(AIGroup* group, Team team, Vector3Par destination, bool* bounding = nullptr);
// A fighting retreat: the fire team (TeamMain: each fire team) falls back
// RetreatDistance from the nearest enemy it knows of (or from the way its
// leader faces) in two elements. Before each bound half the moving element
// (a man alone: he) throws smoke towards the enemy, and they move once it is
// up; the other element covers facing the enemy. Then they hold. False when
// there is nobody to order.
constexpr float RetreatDistance = 100; // metres
bool OrderRetreat(AIGroup* group, Team team);
bool IsRetreating(Team team);
bool IsBounding();
void StopBounding();       // the teams stay where they are
void StopPlans(Team team); // bounding and the team's route (TeamMain: both teams)

// Map orders: each fire team follows a route of waypoints, as one unit,
// and holds at the last one, facing the way it was ordered (if it was).
struct RoutePoint
{
    Vector3 position;
    Vector3 facing; // horizontal unit direction, or zero for none
    Orders orders;  // taken up on the leg to this waypoint
};
// The team the order keys (and map clicks) command: Alpha, Bravo, Charlie,
// or TeamMain for the whole squad.
Team SelectedTeam();
// Selects the team as its key does (TeamMain: the whole squad). Returns how
// many soldiers it has.
int SelectOrderTeam(AIGroup* group, Team team);
// The map's team buttons: selects the team (TeamMain: the whole squad, its
// soldiers selected too), or, when it already is, deselects it (nobody
// selected). Returns how many soldiers are selected.
int ToggleOrderTeam(AIGroup* group, Team team);
// The whole squad picked with the Squad button (not just nobody selected).
bool WholeSquadSelected();
// Changes a waypoint's orders (the leg to it takes them up; the one the team
// is on now, at once).
void SetRoutePointOrders(AIGroup* group, Team team, int index, const Orders& orders);
// Adds a waypoint to the end of the team's route (append) or starts a new
// route with it. Returns its index, or -1 when the team has nobody left.
int AddRoutePoint(AIGroup* group, Team team, Vector3Par position, bool append);
// A Suppress waypoint for the fire team at `position`: a new route (the team
// fires from where it is), or with `append` the end of its route (fired at
// from the waypoint before; a Suppress waypoint already there is moved).
// Returns its index, or -1.
int AddSuppressPoint(AIGroup* group, Team team, Vector3Par position, bool append);
// How far round a Suppress waypoint the team's rounds go (radius, metres):
// 25 m at 300 m, in proportion to the distance it is fired from.
float SuppressRadius(float distance);
// Where the whole squad was last sent (AdvanceSquad), while it is on its way;
// false once it is there or has other orders.
bool SquadDestination(AIGroup* group, Vector3& destination);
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
// Where the player is looking: the ground under the view's middle, up to 300 m.
Vector3 AimedPoint();
} // namespace Squad
} // namespace Poseidon
