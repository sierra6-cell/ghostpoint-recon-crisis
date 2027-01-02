#pragma once

#include <Poseidon/Game/Campaign/Positions.hpp>

#include <string>
#include <vector>

// Which field positions each side has, where, and when they move (the owner
// 2026-12-13): they differ from campaign to campaign (its seed) and follow
// the war. Asked every turn what the war calls for:
// - an overlook by a town near the front (its holder's; now and then the
//   other side's, watching it);
// - an outpost on a hill that commands the ground where the two sides meet:
//   which hills those are goes by who holds the sites round them, the best of
//   them 1 to 2 km from the front; it follows the front (the owner 12-13);
// - a forward command post behind the front, out of the towns;
// - patrol camps on the line between the two sides, even a little forward of
//   it, in the gaps between the sites and away from the main roads and the
//   supply routes: never in the rear;
// - artillery further back, in range of it;
// - (the East's) main camp and vehicle pool, at its rear (ours: HqPos).
// What a side has for them (PositionLimit) sets how many. One the front has
// left behind is given up. One attacked or shelled that held moves elsewhere,
// and what the other side knew of it is worth nothing; an outpost stays on its
// hill unless another that matters is near. One destroyed is gone, and none
// takes its place for PositionGapTurns; an outpost taken is the taker's.
namespace Poseidon::Campaign
{

constexpr float SpoiledReach = 600; // one of his destroyed: none of his this near that spot again
constexpr int PositionGapTurns = 3;
constexpr float OutpostFollows = 5000;   // how far one goes to keep up with the front
constexpr float OutpostMoveReach = 2500; // another hill "near"
constexpr int PositionGapKept = 6;       // turns more a replacement counts as one
constexpr float MovedReady = 0.5f;       // how far set up one is the turn it moved (or is new)
constexpr float ReplacedReady = 0.25f;   // ... one in the place of one destroyed
constexpr int ReplacedTurns = 3, ReplacedTurnsBig = 5; // ... and the turns to full (a command post, a battery, a main camp, a vehicle pool)
constexpr int PatrolCampTurns = 4;       // a patrol camp moves on after these, attacked or not

// How threatened the East feels, 0 to 1 (the owner 2026-12-13): its posture
// (EnemyPosture), the men its garrisons have lost, how near our sites are to
// its strategic ones, our attacks and what we are massing for one, our patrols
// seen. The more, the denser its positions: more of them and likelier
// (within what its men allow), two overlooks at a town by the front, bigger
// garrisons.
float EastThreat(const CampaignState& state);
// How many positions a side can keep up, by the sites and men it has (and the
// East's threat).
int PositionLimit(const CampaignState& state, Side side);
int PositionMen(PositionKind kind); // at full strength
// What setting a new one up takes: manpower (a quarter of its men; the rest are
// there anyway) and, ours, requisition.
int PositionCost(PositionKind kind);
int PositionRequisition(PositionKind kind);
int PositionMen(const CampaignState& state, Side side, PositionKind kind); // ... as things stand

// Heavy weapons (the owner 2026-12-13): the launchers a position wants where the other
// side's armour is expected, a mortar where it feels pressed and the front is
// in reach. A position gets them once set up, as its side can pay: ours
// HeavyCost requisition each, never the last of it; the East as many as its men
// allow.
constexpr int HeavyCost = 30, HeavyKeeps = 150;
constexpr float MortarReach = 4000;
int LaunchersWanted(const CampaignState& state, const FieldPosition& position);
int MortarsWanted(const CampaignState& state, const FieldPosition& position);

// Whether it is near the front (its guns and sandbags hidden among bushes).
bool PositionAtFront(const CampaignState& state, const FieldPosition& position);

// Its men (the owner 2026-12-13: not riflemen alone): what each does, his class, and
// the weapon he has in place of the class's own ("": that).
enum class Duty
{
    Gun,   // on one of the machine guns
    Post,  // behind a wall (or by a howitzer), looking out
    Round, // walking round it
    Inside,
    Rest, // off duty: sitting or talking
};
struct GarrisonMan
{
    Duty duty = Duty::Post;
    KitMan kit;
};
// `men` of them for a position with so many guns and walls; `armour`: the
// other side's is about (an anti-tank team in place of riflemen).
std::vector<GarrisonMan> PositionGarrison(Side side, int men, int guns, int walls, bool armour);

// What its men are at (the owner 2026-12-13), by how near the front it is and how
// long ago it was last attacked:
// - Rest: half of them off duty, more at night, sitting and talking; ours only
//   in a main camp, the East's at any position far from the front, by a fire;
// - Guard: at their posts but at ease; some rest at night;
// - Front: everybody at his post, weapons down; some rest at night;
// - Stealth: closest to the front, and patrol camps: in and out low and slow,
//   no fires, no talk.
enum class Stance
{
    Rest,
    Guard,
    Front,
    Stealth,
};
constexpr int RestAfterAttack = 3; // turns without one before anybody rests
Stance PositionStance(const CampaignState& state, const FieldPosition& position);
// How many of `men` are off duty.
int OffDuty(Stance stance, Side side, int men, bool night);
// ... taken from the list: those with nothing to do first, never off the guns.
void StandDown(std::vector<GarrisonMan>& list, int men);

// The turn's changes: call it once a turn (more does nothing). The lines are
// for our log: our own only.
std::vector<std::string> PositionTurn(CampaignState& state, const Ground& ground);

FieldPosition* FindFieldPosition(CampaignState& state, int id);
// Attacked, shelled or struck, with `men` left: it held.
void PositionHeld(CampaignState& state, int id, int men);
// Overrun by `taker`, or (None) destroyed; the lines: what it breaks up.
std::vector<std::string> PositionLost(CampaignState& state, int id, Side taker);
// How a mission left it: `lost` of its men down, `seen` the enemy (held or
// lost by what is left of it; nothing down, it was not attacked).
std::vector<std::string> PositionFought(CampaignState& state, int id, int lost, Side by);

} // namespace Poseidon::Campaign
