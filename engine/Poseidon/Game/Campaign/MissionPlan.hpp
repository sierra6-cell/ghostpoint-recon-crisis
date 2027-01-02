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
constexpr float VehicleNearest = 500;
// A helicopter: anywhere, onto the objective too (the owner 12-29), but for a
// recon, which is to stay unseen. A jump lands them scattered: not quite there.
constexpr float HelicopterNearestRecon = 600, JumpNearest = 300;
// The helicopter down this near the objective: its defenders shaken (the
// mission's shock), and the fire teams with it go straight in.
constexpr float HotLanding = 300;
bool LandsHot(const MissionOffer& offer); // the helicopter put down that near, by his choice
// By air, where he chose: what goes by road or on foot still comes from our side.
bool ComesByAir(InsertBy by);
Pos GroundWayIn(const MissionOffer& offer);
// The Cobra sent with it escorts the helicopter in: first the guns intel or the
// team knows of, then fire support for so long (s), on red smoke and IR strobes too.
constexpr float EscortOnStation = 300;
bool EscortGoes(const MissionOffer& offer, Ride ride);
// People live there: no rockets or missiles from the helicopters with the
// team (a stand-in until the campaign has civilians; the owner 12-29).
bool CiviliansPresent(const Site& site);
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
// All of them, the suggestion first, in InsertBy's order. `airDefence`: his anti-aircraft guns or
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

// --- the teams: Bravo (0), Charlie (1), Delta (2) ---

constexpr int DeltaTeam = 2;
// Where a team may wait: no nearer the objective than this, no nearer an enemy
// intel knows of, and not out of the mission's reach. Delta by its weapon
// (TeamReach): the M2 to where it still hits, the TOW and the mortar farther.
constexpr float TeamNearest = 150, TeamClear = 100;
struct Reach
{
    float nearest = TeamNearest, farthest = 1200;
};
Reach TeamReach(const MissionOffer& offer, int team);
// What is wrong with it waiting at `at` ("": nothing, but for the ground).
std::string TeamPlaceProblem(const CampaignState& state, const MissionOffer& offer, int team, Pos at);
// ... with Delta going in at `at`.
std::string DeltaStartProblem(const CampaignState& state, const MissionOffer& offer, Pos at);
// Whether its positions are his to choose: any mission with an objective to go
// to on foot (not a defence, and the landing's teams fly in).
bool TeamsPlannable(const MissionOffer& offer);

// Why no team can be a vehicle on this one ("": it can): they come by the way in
// from our lines, by road or (tracked, later on) across country.
std::string NoVehicleTeams(const CampaignState& state, const MissionOffer& offer);

// --- what comes after the first shots (the owner 12-29) ---

// His help on its way to the objective once the assault opens, as far as intel
// knows: the patrols that come in (ReinforceMost of them, the nearest within
// ReinforceReach), and the roads from his sites nobody has looked at.
constexpr int ReinforceMost = 2;
constexpr float ReinforceReach = 3000, ReinforceWith = 1500; // (a road patrol passing nearer is with the garrison already)
constexpr float ReinforceSpeed = 3.5f;                       // m/s: at a run, with its halts
struct Reinforcement
{
    bool known = false; // else a road that may bring someone: strength unknown
    Pos from;
    int low = 0, high = 0;               // men, as intel has them
    int soonest = 0, latest = 0;         // minutes from the first shots
};
// "infantry, 4-6, in 8-12 min" or "possible, strength unknown, in 6-9 min".
std::string ReinforcementText(const Reinforcement& r);
std::vector<Reinforcement> ReinforcementsExpected(const CampaignState& state, const MissionOffer& offer);
// Which way the garrison runs once it is beaten (RefugeFrom); false: nowhere to.
bool EscapeRoute(const CampaignState& state, const MissionOffer& offer, Pos& to);
// The garrison breaks: of `start` men this few left.
constexpr int RoutFrom = 6;
// (shelled lately, or its officer dead: at half of them)
bool GarrisonBreaks(int start, int alive, bool shaken = false);

// Whether a team holding goes in now. `radio`: the call was given; `opened`:
// the assault has opened; `underFire`: it is being fired at.
bool TeamGoes(TeamGo go, bool radio, bool opened, bool underFire, bool inPosition);
const char* TeamGoName(TeamGo go);
const char* TeamRoleName(TeamRole role);
const char* TeamTaskName(TeamTask task);
const char* FireRuleName(FireRule rule);
// What it comes to, in a sentence: "Attacks the objective on the radio call or once the assault opens."
std::string TeamPlanText(const TeamPlan& plan);

// The plan kept with the campaign (CampaignState::plan), for the mission
// started again or the campaign loaded: made from the offer, and put back on
// the same one the same turn, as far as it can still be had.
void KeepPlan(CampaignState& state, const MissionOffer& offer);
// The offer it was put back on (an index), or -1.
int RecallPlan(const CampaignState& state, std::vector<MissionOffer>& offers);

} // namespace Poseidon::Campaign
