#pragma once

// The dynamic campaign director in the game (first milestone).
//
// The campaign's template mission (gp_campaign.Eden, written by `gr mod`)
// holds only the player's 4-man team; its init.sqs calls `gpCampaign`. That
// opens the campaign screen: the island with NATO symbols for our units and
// what intel says about the enemy, and the missions on offer. The picked
// mission is built in the running mission: the team moves to the insertion
// point, the enemy near the route and objective is spawned (the rest of the
// war stays numbers), and the director watches the mission area, the
// objective and what the team sees. At the end it writes the result into the
// campaign save (<user content>/campaign/<world>.gpc), shows the debriefing,
// and ends the mission; start the template mission again for the next one.
//
// The rules (generation, offers, results, save format) are in
// CampaignModel.hpp.

namespace Poseidon::Campaign
{
// `gpCampaign` (script): starts or resumes the campaign on this island.
void Start();
// Every frame of a mission (from Squad::Update).
void Update();
// The campaign screen is up (the mission waits).
bool IsScreenOpen();
// Draws the screen (ImGui, between NewFrame and Render) while it is open.
void Draw();
// The player restarts the mission (its end screen's or the pause menu's Retry):
// the campaign is put back as it was when the mission began, its results
// undone, and the same mission is picked again on the screen.
void Retry();
// The mission ended or was left: forget the running campaign mission.
void Reset();
// Makes and frees GL textures for ImGui (the island map); set by the debug
// overlay, which owns the GL context.
void SetTextureFunctions(unsigned int (*make)(const unsigned char* rgba, int width, int height),
                         void (*free)(unsigned int texture));
} // namespace Poseidon::Campaign
