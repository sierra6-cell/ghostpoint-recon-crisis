#pragma once

// Weight-driven weapon handling.
//
// Each weapon falls into a handling class by weight. The class sets:
// - the floating zone: how far the aim can move left or right before the body
//   turns (none for pistols and SMGs, widest for machine guns and launchers);
// - the follow speed: how quickly the gun catches up with the aim (instant
//   for pistols and SMGs, slowest for machine guns and launchers);
// - the weight part of weapon sway, which is further scaled by stance and by
//   a deployed bipod.
// These apply the same with and without aiming down sights.

namespace Poseidon::WeaponHandling
{
enum class HandlingClass
{
    Light,   // pistols, SMGs
    Rifle,   // rifles, carbines, sniper rifles
    RifleGL, // rifles with an underslung grenade launcher
    Heavy,   // machine guns, AT launchers
};

enum class Stance
{
    Standing,
    Kneeling,
    Prone,
};

// What the engine knows about a weapon from its CfgWeapons class.
struct WeaponTraits
{
    bool handGun = false;    // weaponType has the hand gun slot
    bool launcher = false;   // weaponType has the secondary (launcher) slot
    int muzzles = 1;         // number of muzzles; a second one is a grenade launcher
    int magazineAmmo = 0;    // rounds in the first muzzle's typical magazine
    float minOpticsZoom = 1; // smallest opticsZoomMin over the muzzles (smaller = more magnification)
};

// Belt-fed weapons carry at least this many rounds per magazine.
constexpr int MachineGunMinAmmo = 75;
// opticsZoomMin at or below this means a magnified (sniper) scope.
constexpr float SniperZoomMax = 0.15f;

// Infers the class from the weapon's traits when its config has no explicit
// "handling" entry.
HandlingClass Classify(const WeaponTraits& traits);

// Parses a config "handling" value: "light", "rifle", "rifleGL" or "heavy"
// (case-insensitive). Returns false and leaves `out` alone otherwise.
bool ParseHandling(const char* text, HandlingClass& out);

// Machine guns and sniper rifles have a bipod (always deployed for now).
bool HasBipod(const WeaponTraits& traits, HandlingClass handling);

// Half-width of the floating zone, in radians.
float FloatZone(HandlingClass handling);

// Pistols and SMGs track the aim with no lag at all.
bool InstantFollow(HandlingClass handling);

// Multiplier on the engine's gun-follow speed and acceleration
// (replaces the old per-weapon "dexterity").
float FollowFactor(HandlingClass handling);

// Multiplier on aiming sway. A deployed bipod steadies the weapon when prone.
float SwayFactor(HandlingClass handling, Stance stance, bool bipod);
} // namespace Poseidon::WeaponHandling
