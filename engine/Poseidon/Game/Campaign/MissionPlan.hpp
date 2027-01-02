#pragma once

#include <Poseidon/Game/Campaign/CampaignModel.hpp>

#include <string>
#include <vector>

// The player's own plan for a mission, made on the planning screen (the owner
// 12-29): how the team goes in and where, and what goes with it. The rules
// only; the screen and the ground are Campaign.cpp's. What the player has not
// chosen stays as the game suggests it (PlanInsertion, PlaceInsertions).
namespace Poseidon::Campaign
{

// On foot: no nearer the objective than this (a recon: farther, to stay
// unseen), and from our side of it, at most this far round from where the game
// would have put him.
constexpr float FootNearest = 300, FootNearestRecon = 400;
constexpr float FootTurn = 60; // degrees
// By vehicle or helicopter: from any side, no nearer than this.
constexpr float VehicleNearest = 500, HelicopterNearest = 600;
// However he goes in, no farther from it, and no nearer to an enemy intel knows of.
constexpr float InsertionFarthest = 2500;
constexpr float InsertionClear = 250;
// Vehicles coming in past FootTurn are on a flank route: lights off.
bool FlankRoute(const MissionOffer& offer);

// Whether how and where he goes in is his to choose: an assault, a recon, a
// raid or a rescue (the landing, boats, a defence and the hunts are not).
bool InsertionChoosable(const MissionOffer& offer);
// The offer as the game made it, kept to go back to: once, before anything is chosen.
void KeepSuggestion(MissionOffer& offer);

// One way in, as the screen shows it.
struct InsertionOption
{
    InsertBy by = InsertBy::Suggested;
    bool allowed = true;
    std::string why;                // not allowed: why
    std::vector<std::string> notes; // '+' for, '-' against (MissionOffer::notes)
};
// All four, the suggestion first. `airDefence`: his anti-aircraft guns or
// missiles, as far as we know, near enough to keep a helicopter out.
std::vector<InsertionOption> InsertionOptions(const CampaignState& state, const MissionOffer& offer, bool airDefence);
const char* InsertByName(InsertBy by);

// How near the objective he may go in so.
float InsertionNearest(const MissionOffer& offer, InsertBy by);
// What is wrong with going in at `at` so ("": nothing, as far as distance,
// direction and what intel knows go; the ground is the caller's).
std::string InsertionProblem(const CampaignState& state, const MissionOffer& offer, InsertBy by, Pos at);
// Going in at `at`: the mission area takes it in.
void MoveInsertion(MissionOffer& offer, Pos at);
// As the game suggested again.
void ResetInsertion(MissionOffer& offer);

// The fire teams that go (0 to those intel called for and manpower allows),
// Delta in place of one of them if so.
int PlannedSupport(const MissionOffer& offer);

// The plan kept with the campaign (CampaignState::plan), for the mission
// started again or the campaign loaded: made from the offer, and put back on
// the same one the same turn, as far as it can still be had.
void KeepPlan(CampaignState& state, const MissionOffer& offer);
// The offer it was put back on (an index), or -1.
int RecallPlan(const CampaignState& state, std::vector<MissionOffer>& offers);

} // namespace Poseidon::Campaign
