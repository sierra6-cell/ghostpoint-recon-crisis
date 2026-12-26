#pragma once

#include <Poseidon/Game/Campaign/PositionPlan.hpp>

#include <optional>
#include <string>
#include <vector>

// What each field position does for the side that holds it (the owner 2026-12-13),
// both sides alike, all of it scaled by how far it is set up
// (FieldPosition::ready: a replacement for one destroyed starts at a quarter and
// takes turns over it, the big ones longer; one that moved, one turn at half):
// - an overlook sees his patrols and massing round it, and warns its town: an
//   attack there is no surprise, and the town holds better;
// - a hilltop outpost sees further (as held high ground), helps the sites by
//   it hold, and shuts the gap it stands in to patrols;
// - the command post: attacks on several fronts, reach, and quicker and surer
//   fire missions; lost, what was being massed for breaks up;
// - the artillery: the fire missions, and its weight in the fights near it
//   that the player is not in;
// - a patrol camp: more patrols, further, through narrower gaps;
// - a mortar pit helps the sites in its reach hold;
// - a supply point: what is being set up near it is ready sooner;
// - an ambush and an air defence site: what they shoot at in a mission;
// - the main camp (ours: the HQ camp): the reserves, and staging; lost or
//   moved, an attack being massed for waits a turn.
// With none of a kind (never one, or a save from before them) nothing changes
// from how the war went without.
namespace Poseidon::Campaign
{

constexpr float GunReach = 8000;          // artillery weighs in on fights this near it
constexpr float GunWeight = 0.25f;        // ... this much
constexpr float CommandReach = 5000;      // what a command post runs
constexpr float CampReach = 3500;         // the sites a patrol camp's patrols go to
constexpr float OutpostHelps = 2000;      // the sites an outpost helps hold
constexpr float MortarHelps = 2500;       // the sites a mortar pit supports
constexpr float SupplyReach = 5000;       // the positions a supply point serves
constexpr float OverlookView = 1500;
constexpr float PositionSees = 0.12f;     // a patrol's step in view of one seen
constexpr int PositionFireCost = 60;      // requisition, a fire mission on one of his positions
constexpr float PositionFireHit = 0.7f;   // ... that it hits at all
constexpr float PositionFireKill = 0.35f; // ... and a hit destroys it
constexpr float ShellingChance = 0.35f;   // his guns on one of ours he knows of, a turn

// The best set up of a side's positions of a kind (its other form too), within
// `range` of `at`: 0 none.
float PositionReady(const CampaignState& state, Side side, PositionKind kind, Pos at, float range);
// The side's one command post, battery or main camp: how far set up; 0:
// destroyed and not replaced yet; -1: it has none to lose.
float SingleReady(const CampaignState& state, Side side, PositionKind kind);

// A position of the side's sees what moves at `at`.
bool PositionWatches(const CampaignState& state, Side side, Pos at);
// How likely a step there is missed by all of them (1: nobody near).
float PositionMisses(const CampaignState& state, Side side, Pos at, float woods);
// An overlook warns the town at `at` of an attack.
bool OverlookWarns(const CampaignState& state, Side side, Pos at);
// Men's worth its positions add to a site's defence.
int PositionHolders(const CampaignState& state, Side side, const Site& site);
// What a side's strength in a fight at `at` counts for with its guns (1 up).
float GunsWeigh(const CampaignState& state, Side side, Pos at);

// Our battery: where it fires from (the artillery position, else the base).
std::optional<Pos> BatteryAt(const CampaignState& state);
// What a fire mission's chance comes to: the battery's state, a command post
// near the target.
float FireChance(const CampaignState& state, float chance, Pos target);
int FireCooldown(const CampaignState& state, Pos target, int cooldown);
bool PositionFireAvailable(const CampaignState& state, const FieldPosition& position, std::string* why);
std::vector<std::string> PositionFireMission(CampaignState& state, int id);

// His guns on those of ours he knows of (EnemyTurn).
std::vector<std::string> PositionShelling(CampaignState& state);
// What losing one (or its moving) does to an attack the side is massing for.
std::vector<std::string> PositionDisrupts(CampaignState& state, Side side, PositionKind kind, bool lost);

// Set up to: "50%, full next turn"; "" when fully.
std::string ReadyText(const FieldPosition& position);
// What it does, for the map screen.
const char* PositionDoes(PositionKind kind);

} // namespace Poseidon::Campaign
