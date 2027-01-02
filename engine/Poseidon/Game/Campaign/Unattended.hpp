#pragma once

#include <Poseidon/Game/Campaign/CampaignModel.hpp>

#include <string>
#include <vector>

// The urgent missions the player does not take (the owner 12-29): a site or a
// position of ours attacked, saboteurs, his recon patrols, an aircrew down.
// Each is decided by strength: the men already there and what the task force
// has left to send (fire teams, the battery, a helicopter, vehicles), against
// what the enemy has there. Each of these goes to one of them a turn, the most
// worth saving first. Recons, assaults and raids are never decided so: they
// stay on offer.
namespace Poseidon::Campaign
{

constexpr int UnattendedTeams = 3;        // fire teams a turn, those with the player among them
constexpr float UnattendedEnough = 0.75f; // no more sent once it is this likely to go well
constexpr float UnattendedGuns = 0.35f;   // the battery: our men there worth this much more
constexpr int UnattendedAir = 6;          // a helicopter in a fight: worth so many men
constexpr int UnattendedArmour = 6;       // vehicles too
constexpr float UnattendedSpotter = 1.5f; // a helicopter over a hunt: our men worth this much more

// What goes to each (PlanUnattended), all of them left to the others but
// `taken` (the player's mission; null: every one).
std::vector<Unattended> PlanUnattended(const CampaignState& state, const MissionOffer* taken);
// The one for unit or crew `id` (none planned: what is there alone).
Unattended UnattendedFor(const CampaignState& state, int id);
// "6 men there, 2 fire teams, the battery and a helicopter"
std::string UnattendedForces(const Unattended& u);
// For its brief: "If you go elsewhere: about 45% that it holds (...)."
std::string UnattendedText(const Unattended& u);

} // namespace Poseidon::Campaign
