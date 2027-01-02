#pragma once

// Ghost Recon's weapon select screen: at the start of a single-player mission
// the player picks each of his squad's soldiers' primary weapon from the pool
// of the soldier's kit class (rifleman, support, specialist, sniper: the
// soldier class's grKitClass) for his faction (CfgGRWeaponPools >> West / East
// / Resistance >> kit class >> weapons[]). The mission waits while it is open.
// It is not shown when the player has no primary weapon, or none of the squad
// has a kit class.

#include <string>
#include <vector>

namespace Poseidon
{
class AIGroup;
class EntityAI;
class WeaponType;
class MagazineType;

namespace WeaponSelect
{
// Opens the screen for the player's squad at the start of a mission (unless a
// briefing was shown: its gear section opens it).
void Begin(AIGroup* group);
// A mission (re)loaded: Begin opens the screen once more.
void MissionLoaded();
// The briefing: shown (call when it opens); its gear section opens the screen
// (true when it did); whether picks were made there (its own weapon pool must
// then be taken from the soldiers before it applies it).
void BriefingShown();
bool OpenFromBriefing();
// the same, as the briefing first shows (the gear screen first in every mission)
bool OpenWithBriefing();
bool ChangedInBriefing();
// The briefing is closing (the mission starts): the screen opened from its
// gear section closes with it, the picks kept (left open, it came up again
// in the mission).
void CloseFromBriefing();
// Opens the screen for `group` now (the dynamic campaign, as its mission is
// about to start), offering only the weapons `allowed` passes and the
// attachment options `options` passes (by slot and label: "Optic",
// "AN/PVS-4"; null: all; a soldier keeps what he has whatever they say);
// and with `kits`, each soldier's class may be changed there (the pool of
// another kit class the filter passes; his own always); false when there is
// nothing to pick or it is open.
using WeaponFilter = bool (*)(const char* weaponClass);
using OptionFilter = bool (*)(const char* kit, const char* label, bool pistol); // (the soldier's class; on his sidearm)
using KitFilter = bool (*)(const char* kit);
// Drawn at the top of the squad list (the campaign: the player's rank
// insignia and name); null: nothing.
using HeaderDraw = void (*)();
void SetSquadHeader(HeaderDraw draw);
// The campaign's roster: the squad in fire teams (Alpha-1 to Alpha-3), each
// with its soldiers; soldiers added from the roster to a team and taken back
// (`assign`, called once the screen's frame is drawn: it applies the picks,
// changes the squad and opens the screen again). Null: off.
struct RosterMan
{
    int id = 0;          // the roster's
    std::string name;    // "J. Miller"
    std::string kit;     // "Rifleman"
    float experience = 0; // 0..1
    int team = 0;        // 0: on the roster, 1-3: Alpha-1 to Alpha-3
    bool leader = false;
    int unitId = 0;      // his ID in the squad (0: not in it)
};
using RosterList = std::vector<RosterMan> (*)();
using RosterAssign = void (*)(int id, int team);
void SetRoster(RosterList list, RosterAssign assign, int maxTeam);
void SetRosterNote(const std::string& note); // (shown over the roster list: why not)
void SelectUnit(int unitId);                 // the soldier selected (by squad ID)
void ApplyAndClose();                        // the picks applied, the screen closed (to open it again)
// A line under the team panel (the team's size and how it goes in), asked
// for each frame; null: none.
using SquadNote = std::string (*)();
void SetSquadNote(SquadNote note);
// The main button's words while the screen opened last is up (a string that
// stays; null: "Start mission").
void SetDoneLabel(const char* label);
// Drawn (ImGui) under the team panel: the other squads' kit (null: none).
void SetSupportPanel(void (*draw)());
// The soldier given `weapon` (with `magazines` of it) instead of his own
// primary weapon (or launcher).
void ReplaceWeapon(EntityAI* ai, bool launcher, const std::string& weapon, int magazines);
// (`playerKitOnly`: the class changed is the player's alone)
bool OpenFor(AIGroup* group, WeaponFilter allowed = nullptr, OptionFilter options = nullptr,
             KitFilter kits = nullptr, bool playerKitOnly = false);
// A soldier's picks, by his ID in the group: his class, and for each slot
// (weapon, sidearm, launcher) the weapon ("": none) and its magazines.
struct Loadout
{
    int id = 0;
    std::string kit;
    std::vector<std::string> weapons;
    std::vector<std::vector<int>> counts;
    std::vector<int> markers; // target markers for aircraft: red smoke, IR strobes (the owner 12-02)
};
// The next OpenFor starts each soldier on these (his class, as the kit
// filter allows; each weapon still on offer, with its attachments).
void StartWith(std::vector<Loadout> loadouts);
// What each soldier ended with when the screen last closed with its picks.
const std::vector<Loadout>& LastLoadouts();
// The soldiers' loadouts were changed outside the screen (the campaign's
// binoculars and NVGs): the briefing, when it closes, takes them as they
// are rather than put its own weapon pool back over them.
void LoadoutsChanged();
// The mission's start opens no screen (the campaign opens it itself, once
// its mission is picked).
void SkipStart();
bool IsOpen();

// Ammo crates (the owner 11-30): an ammo crate's guns (and the rounds for them) are
// taken through "Open crate", this screen for the player alone, offering the
// mod's weapons its contents stand for (a stock M4 the M4, a stock M60 the
// M249, M240 and M60, a GR weapon its own family), with their attachments
// but the AN/PVS-4, and only in a special forces crate (one named so, or
// holding suppressed weapons) suppressors and night sights. Whether `crate`
// is such a crate (not a dropped weapon), whether it holds anything the
// screen would offer, whether the screen offers `weapon` (its Take action
// left out), and whether a magazine is still taken one by one (grenades,
// explosives: no weapon of the screen's fires it).
bool IsGearCrate(const EntityAI* crate);
bool CrateHasGear(const EntityAI* crate);
bool CrateOffers(const WeaponType* weapon);
bool CrateTakesOneByOne(const MagazineType* magazine);
// Opens the screen on `crate` for `player`; false when there is nothing to offer or it is open.
bool OpenCrate(EntityAI* player, EntityAI* crate);
// Draws the screen (ImGui, between NewFrame and Render) while it is open.
void Draw();

// Makes and frees the icons' textures (the game's renderer sets them: GL)
using TextureMaker = unsigned int (*)(const unsigned char* rgba, int width, int height);
using TextureFreer = void (*)(unsigned int texture);
void SetTextureFunctions(TextureMaker make, TextureFreer free);
} // namespace WeaponSelect
} // namespace Poseidon
