#pragma once

#include <Poseidon/Game/Campaign/CampaignModel.hpp>
#include <Poseidon/Game/Campaign/Positions.hpp>

#include <cstdint>
#include <vector>

// How his garrison spends its time round an objective (the owner 12-29), no more
// men than before but in smaller groups:
// - garrison patrols of two or three, each given a 100 m square, some well away
//   from the objective: an easy walk round within SquareRound of its middle,
//   with pauses;
// - pairs lying up as a makeshift observation post, with a view of a way in;
// - with men to spare, a roving patrol, here and there within RovingReach of the
//   objective (one from a patrol camp of his: of the camp, which keeps a guard);
// - off duty men sitting a little way off;
// - the rest at the objective.
// Expecting us (`alert`), the patrols and those off duty lie where they are and
// watch their arcs instead.
namespace Poseidon::Campaign
{

constexpr float SquareRound = 150;       // a patrol keeps this near the middle of its square
constexpr float SquareNear = 220, SquareFar = 600; // the squares, from the objective
constexpr float RovingReach = 500;       // from the objective, or its camp
constexpr float OffDutyNear = 100, OffDutyFar = 200;
constexpr float PatrolClearOfLanding = 350; // m from where the team comes in
constexpr int RovingFrom = 14, SecondRovingFrom = 22; // men there, for a roving patrol and for two
constexpr int CampPatrolMen = 3;         // the roving patrol from a patrol camp
constexpr int CampGuard = 2;             // men who stay at a patrol camp whose patrol is out

enum class PatrolRole
{
    None,    // (not one of these)
    Square,  // round its own square
    Post,    // lying up, watching a way in
    Roving,
    OffDuty,
};

// How many men go to what.
struct GarrisonSplit
{
    int core = 0;             // at the objective
    std::vector<std::pair<PatrolRole, int>> groups;
};
// `men` of them; `quiet`: the landing, and places with no room for more (only
// patrols on squares).
GarrisonSplit SplitGarrison(int men, bool quiet);

struct PatrolGroup
{
    PatrolRole role = PatrolRole::Square;
    int men = 0;
    Pos home;              // the middle of its square; the objective, the camp; the post
    float facing = 0;      // degrees: where a post watches, where the others look if they lie up
    std::vector<Pos> loop; // where it walks
};
// Where they go; those with no room are left out (their men stay at the
// objective). `ways`: where roads and our lines are from there.
std::vector<PatrolGroup> PlanPatrols(const Ground& ground, const GarrisonSplit& split, Pos objective, Pos insertion,
                                     const std::vector<Pos>& ways, const std::vector<Pos>& taken, uint32_t seed);
// A roving patrol's way: four to six points within RovingReach of `home`.
std::vector<Pos> RovingLoop(const Ground& ground, Pos home, Pos insertion, uint32_t& seed);
// The middle of the 100 m square `p` is in.
Pos SquareMiddle(Pos p);

} // namespace Poseidon::Campaign
