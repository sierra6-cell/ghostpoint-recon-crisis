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

#include <vector>

namespace Poseidon::Campaign
{
// `gpCampaign` (script): starts or resumes the campaign on this island.
void Start();
// `gpCampaignSample` (script): the sample mission (Sample.hpp), a campaign of
// its own (<world>_sample.gpc) made afresh at each start.
void StartSample();
// Every frame of a mission (from Squad::Update).
void Update();
// The campaign screen is up (the mission waits).
bool IsScreenOpen();
// A round or a charge burst at `pos` (from Landscape::ExplosionDammage): what
// it does to his missile ship, beyond the usual damage.
void NoteBurst(const AmmoType* ammo, Vector3Par pos);
// Draws the screen (ImGui, between NewFrame and Render) while it is open.
void Draw();
// The player restarts the mission (its end screen's or the pause menu's Retry):
// the campaign is put back as it was when the mission began, its results
// undone, and the same mission is picked again on the screen.
void Retry();
// The mission ended or was left: forget the running campaign mission.
void Reset();
// How much likelier weapons are to stop in the running campaign mission, ours
// (`west`) or the enemy's, by the area's supply and morale (AreaStoppageFactor);
// 1 outside the campaign.
float StoppageFactor(bool west);
// Makes and frees GL textures for ImGui (the island map); set by the debug
// overlay, which owns the GL context.
void SetTextureFunctions(unsigned int (*make)(const unsigned char* rgba, int width, int height),
                         void (*free)(unsigned int texture));

// A Sergeant First Class (and up) orders the other squads with the team
// (Bravo, Charlie) from the map, each as a whole: its rules of engagement
// (0 Recon, 1 Assault, 2 Aggressive, 4 Return Fire: Squad::Rules), its pace (0 walk,
// 1 normal, 2 fast: Squad::Pace; always standing when fast), a route of
// waypoints, a Suppress waypoint at its end (fired at, not gone to), STOP and
// clear route. Once ordered, the campaign no longer moves it on its own.
constexpr int SquadRulesReturnFire = 4; // Squad::Rules::ReturnFire
struct SquadWaypoint
{
    float x = 0, z = 0;
    bool suppress = false;
};
bool SquadOrdersAllowed();    // the player's rank allows it, and squads are with the team
int OrderableSquads();        // 0 to 2
const char* OrderableSquadName(int squad);
bool OrderableSquadCentre(int squad, float& x, float& z); // false: none of its men left
std::vector<SquadWaypoint> OrderableSquadRoute(int squad);
int OrderableSquadRules(int squad);
int OrderableSquadPace(int squad);
void OrderSquadWaypoint(int squad, float x, float z, bool append, bool suppress);
void OrderSquadStop(int squad, bool clearRoute);
void OrderSquadRules(int squad, int rules);
void OrderSquadPace(int squad, int pace);
} // namespace Poseidon::Campaign
