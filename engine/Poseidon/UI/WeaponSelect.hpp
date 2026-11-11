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

namespace WeaponSelect
{
// Opens the screen for the player's squad at the start of a mission (unless a
// briefing was shown: its gear section opens it).
void Begin(AIGroup* group);
// The briefing: shown (call when it opens); its gear section opens the screen
// (true when it did); whether picks were made there (its own weapon pool must
// then be taken from the soldiers before it applies it).
void BriefingShown();
bool OpenFromBriefing();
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
using OptionFilter = bool (*)(const char* kit, const char* label); // (the soldier's class)
using KitFilter = bool (*)(const char* kit);
// Drawn at the top of the squad list (the campaign: the player's rank
// insignia and name); null: nothing.
using HeaderDraw = void (*)();
void SetSquadHeader(HeaderDraw draw);
bool OpenFor(AIGroup* group, WeaponFilter allowed = nullptr, OptionFilter options = nullptr,
             KitFilter kits = nullptr);
// A soldier's picks, by his ID in the group: his class, and for each slot
// (weapon, sidearm, launcher) the weapon ("": none) and its magazines.
struct Loadout
{
    int id = 0;
    std::string kit;
    std::vector<std::string> weapons;
    std::vector<std::vector<int>> counts;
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
// Draws the screen (ImGui, between NewFrame and Render) while it is open.
void Draw();

// Makes and frees the icons' textures (the game's renderer sets them: GL)
using TextureMaker = unsigned int (*)(const unsigned char* rgba, int width, int height);
using TextureFreer = void (*)(unsigned int texture);
void SetTextureFunctions(TextureMaker make, TextureFreer free);
} // namespace WeaponSelect
} // namespace Poseidon
