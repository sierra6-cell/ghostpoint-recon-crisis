#pragma once

// The sample mission (the owner 2027-01-02): one assault on a town, set up
// ready to try what is being built, with everything an assault of the campaign
// has (the plan, the roster, the armory, the gear, the debriefing). It is a
// campaign of its own in a save of its own, made afresh each time it is
// started; the player's campaign is never touched. No game state here, so the
// unit tests cover it; Campaign.cpp puts it into the game (gpCampaignSample).

#include <Poseidon/Game/Campaign/CampaignModel.hpp>

#include <vector>

namespace Poseidon::Campaign
{
constexpr uint32_t SampleSeed = 1985; // (the same war round it each time)
constexpr int SampleGarrisons[] = {6, 12, 24}; // a fire team or two, a squad, a platoon

// The towns it can be played at, the best first: none a strategic point or the
// capital, each with a place for our base in reach.
std::vector<int> SampleTowns(const CampaignState& state);

// A campaign just made (Generate) set up for it: ashore, a base by `town` and
// the places round it ours, the town held by `garrison` men and reconned, the
// highest rank, the whole armory, eight men with two more back, and means
// enough for anything on the plan. False: no base within reach of it.
bool PrepareSample(CampaignState& state, int town, int garrison);

// The town it is set up at; -1: not a sample.
int SampleTown(const CampaignState& state);

// How many hold the town, changed on its plan.
void SetSampleGarrison(CampaignState& state, int garrison);

// Of what is on offer: the assault on the town alone.
void KeepSampleOffer(const CampaignState& state, std::vector<MissionOffer>& offers);
} // namespace Poseidon::Campaign
