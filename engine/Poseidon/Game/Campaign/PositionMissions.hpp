#pragma once

#include <Poseidon/Game/Campaign/PositionPlan.hpp>

#include <string>
#include <vector>

// Missions about the field positions (the owner 2026-12-13): a recon to find one of
// his we only suspect, a raid on one we know of, the defence of one of ours he
// knows of and is coming for. Each offer has the position's id and no site;
// `place` is what its texts call it.
namespace Poseidon::Campaign
{

constexpr float PositionMissionReach = 3000; // from a site of ours
constexpr float PositionSuspected = 0.45f;   // the chance, a turn, that one not found is suspected
constexpr float PositionRough = 250;         // ... about where (m off at most)
constexpr int PositionRaids = 2;             // on offer at once
constexpr float PositionAttackChance = 0.3f; // his going at one of ours he knows of, a turn (more on guard)
constexpr int PositionAttackMin = 6, PositionAttackMax = 16; // men

// An enemy force forming up (UnitKind::Counterattack) against a position of
// ours, not a site: Unit::guards says which.
constexpr int PositionTargetBase = -1000;
inline int PositionTarget(int id) { return PositionTargetBase - id; }
inline int TargetPosition(const Unit& u)
{
    return u.kind == UnitKind::Counterattack && u.guards <= PositionTargetBase ? PositionTargetBase - u.guards : -1;
}

// "the enemy command post at grid 045067", "our hilltop outpost ..."
std::string PositionPlace(const FieldPosition& position);
std::vector<MissionOffer> PositionOffers(const CampaignState& state);
// So few of its men left that it is done for (PositionFought's quarter).
bool PositionBroken(int men, int left);
// What such a mission did to it; the lines for the debrief.
std::vector<std::string> PositionMission(CampaignState& state, const MissionOffer& offer, const MissionResult& result);

} // namespace Poseidon::Campaign
