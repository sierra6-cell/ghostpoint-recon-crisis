#pragma once

// Ghost Recon's inventory (the mod's CfgGRInventory, when it has one): a
// soldier carries magazines by kind, not by the stock item slots: so many for
// his rifle (fewer with an under-barrel grenade launcher or shotgun, whose
// rounds have their own count), so many frag and smoke grenades, so many
// rockets. Pistol magazines and the rest (explosives, rounds for weapons he
// hasn't got) keep the stock slots. Single-shot launchers (CfgWeapons
// disposable=1) come loaded with their one rocket and are thrown away fired.

namespace Poseidon
{
class EntityAI;
class MagazineType;
class WeaponType;

namespace InventoryRules
{
enum class Kind
{
    Other,       // the stock item slots
    Primary,     // magazines for his rifle (or another's)
    UnderBarrel, // his rifle's grenade launcher or shotgun rounds
    Frag,        // hand grenades
    Smoke,       // smoke grenades
    Rocket,      // a reloadable launcher's rockets
    Disposable,  // a single-shot launcher's one rocket
};

enum class UnderBarrel
{
    None,
    GrenadeLauncher, // M203, GP-25
    Shotgun,         // MasterKey
};

// Whether the mod's inventory rules are on.
bool Active();
// Single-shot weapons (and their rockets, which are the same class).
bool IsDisposable(const WeaponType* weapon);
bool IsDisposable(const MagazineType* magazine);
UnderBarrel UnderBarrelOf(const WeaponType* primary);
// A soldier's primary weapon (null: none).
const WeaponType* PrimaryOf(const EntityAI* ai);
// `magazine`'s kind for a soldier carrying `primary`, and `launcher` (null:
// none; it decides whether a rocket is reloadable or single-shot).
Kind KindOf(const MagazineType* magazine, const WeaponType* primary, const WeaponType* launcher);
// How many magazines of `kind` he may carry with `primary` and `launcher` (-1: no limit).
int Limit(Kind kind, const WeaponType* primary, const WeaponType* launcher);
// Whether `ai` may take one more `magazine`.
bool MayCarry(const EntityAI* ai, const MagazineType* magazine);
// A launcher of `ai`'s that loads `magazine` (null: none).
const WeaponType* LauncherFor(const EntityAI* ai, const MagazineType* magazine);
} // namespace InventoryRules
} // namespace Poseidon
