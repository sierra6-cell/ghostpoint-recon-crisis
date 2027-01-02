#pragma once

#include <Poseidon/Game/Campaign/CampaignModel.hpp>

#include <string>
#include <vector>

// What can be done between turns (the owner 12-29): extra moves before the enemy
// reacts. The turn's missions stay on offer, and his turn comes only once the
// player's own mission is over too.
// - Operations points, a pool of their own: the special teams and the upgrades
//   of our sites are paid from it. Artillery keeps to requisition.
// - The special forces team and the sniper pair, each out once a turn, played
//   by the player, with their own men and gear.
// - Artillery on any area the battery reaches.
// - Saboteurs: one of the fire teams after them, decided by strength.
namespace Poseidon::Campaign
{

// --- operations points ---
constexpr int OpsPerTurn = 2;          // each turn
constexpr int OpsForSite = 4;          // each site taken
constexpr int OpsForStrategic = 2;     // ... more for a strategic one
constexpr int OpsForRecon = 2;         // a recon done
constexpr int OpsForReport = 1;        // ... and its report right in three lines or more
constexpr int OpsForDocuments = 2;     // a command post's or the ship's papers
constexpr int OpsForCaptives = 1;      // men taken who talk, or a patrol camp's papers
// What the intel a mission brought in is worth, and the sites it took.
int OpsForIntel(const MissionOffer& offer, const MissionResult& result);

// --- upgrades of a site held ---
constexpr int UpgradeLevels = 3;
const char* UpgradeName(int level);  // "Sandbag positions and more men"
int UpgradeCost(int level);          // operations points, for that level
int UpgradeMen(int level);           // the men it puts there, in all
int UpgradeOf(const CampaignState& state, int siteId);
std::string CannotUpgrade(const CampaignState& state, int siteId); // "" when it can (one level a turn)
bool UpgradeSite(CampaignState& state, int siteId);
// A defence won hard (this many of ours lost) costs it a level.
constexpr int HardFoughtLosses = 6;
void UpgradeDamaged(CampaignState& state, int siteId, std::vector<std::string>& lines);
// Mortars for whoever defends `at` (a site's id, or -1): its own at level 3, or
// those of a mortar pit of ours near it. Free, whatever his rank.
constexpr float PitHelps = 2500;
struct DefenceMortars
{
    bool there = false;
    bool own = false; // the site's own, else the pit's
    Pos at;           // ... where that is
    int pitId = -1;
};
DefenceMortars MortarsFor(const CampaignState& state, int siteId, Pos at);

// --- the special teams ---
enum SpecialKind
{
    SpecialNone = 0,
    SpecialForces = 1,
    SniperPair = 2,
};
constexpr int SpecialRank[3] = {0, 3, 2}; // a Sergeant's; a Corporal's
constexpr int SpecialMen[3] = {0, 4, 2};
constexpr int SpecialCost[3] = {0, 6, 3}; // operations points each time out
constexpr int SpecialRebuild = 2;         // turns to make up losses, and one more for each man
const char* SpecialName(int kind);        // "Special Forces"
// Why it cannot go out now ("" when it can).
std::string SpecialBlocked(const CampaignState& state, int kind);
// What there is for both of them this turn, from what the turn offers.
void SpecialOffers(const CampaignState& state, std::vector<MissionOffer>& offers);
// The roster the mission goes out with: the special team's own men put in
// CampaignState::roster (made up to strength first), or the regulars back.
void UseRoster(CampaignState& state, int kind);
// (a save: all of them read into CampaignState::roster, put back where they were)
void SortRosters(CampaignState& state);
// Its weapons: no machine guns, no crew-served weapons; no sniper rifles for the
// special forces, and no launchers for the pair.
bool SpecialWeapon(int kind, const std::string& weaponClass);
// After its mission: its losses, its men back on their roster.
void SpecialBack(CampaignState& state, const MissionOffer& offer, const MissionResult& result,
                 std::vector<std::string>& lines);

// --- shaken garrisons and alarms ---
// Shelled, or without its officer: it sends no one to attack us, and breaks at
// half its strength.
constexpr int ShakenTurns = 2, OfficerShakenTurns = 4;
bool Shaken(const CampaignState& state, int unitId);
void Shake(CampaignState& state, int unitId, int turns);
void Alarm(CampaignState& state, Pos at, int turns);
bool Alarmed(const CampaignState& state, Pos at);

// --- artillery on an area ---
constexpr float AreaFireReach = 250;   // m round where it falls
constexpr float AreaFireSafety = 400;  // ... and none of ours within this
constexpr int AreaFireCost = 100;      // requisition
constexpr float ShipFireSinks = 0.5f, ShipFireHurts = 0.3f; // on his missile ship
constexpr float TownReach = 300;       // a town this near what is shelled: its people
constexpr int ShelledRank = 25, ShelledRequisition = 75;
// The town whose people fire on `at` would hit (null: none): not a military
// base, an airfield or an outpost.
const Site* TownShelled(const CampaignState& state, Pos at);
// What that costs, taken off; nothing where there is none.
void PayForTown(CampaignState& state, Pos at, std::vector<std::string>& lines);
std::string TownWarning(const CampaignState& state, Pos at); // "" or what it will cost
bool AreaFireAvailable(const CampaignState& state, Pos at, std::string* why);
// What we know of there.
std::vector<std::string> AreaFireTargets(const CampaignState& state, Pos at);
std::vector<std::string> AreaFireMission(CampaignState& state, Pos at);
// The ship shelled: sunk, hurt or missed.
std::vector<std::string> ShellShip(CampaignState& state);

// --- a fire team after the saboteurs ---
constexpr int HuntTeam = 1; // Charlie: Bravo is still there for the turn's mission
// The chance that it stops them; -1: it cannot go (`why`).
float HuntChance(const CampaignState& state, int unitId, std::string* why = nullptr);
std::vector<std::string> SendHunters(CampaignState& state, int unitId);
bool TeamAway(const CampaignState& state); // Charlie out on that this turn

} // namespace Poseidon::Campaign
