#pragma once

// Weight-driven weapon handling.
//
// Each weapon falls into a handling class by weight. The class sets:
// - the floating zone: how far the aim can move left or right before the body
//   turns (none for pistols and SMGs, widest for machine guns and launchers);
// - the gun's inertia: the aim (cursor) moves freely, and the gun accelerates
//   towards it and brakes to settle on it. Pistols and SMGs follow instantly;
//   heavier classes take longer to get up to speed and to slow down;
// - the weight part of weapon sway. Sway has a breathing part, a slow cycle
//   timed to the soldier's breathing sound, and a random part. Both shrink
//   from standing to kneeling to prone or resting on cover, and a bipod removes
//   them when prone or on cover.
// These apply the same with and without aiming down sights.

namespace Poseidon::WeaponHandling
{
enum class HandlingClass
{
    Light,         // pistols, SMGs
    Rifle,         // rifles, carbines
    RifleAttached, // rifles with an underslung grenade launcher or a magnified scope
    LightLauncher, // light AT launchers: LAW, RPG
    MachineGun,    // belt-fed machine guns
    Launcher,      // heavier AT launchers (Carl Gustav and the like), AA launchers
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
    bool handGun = false;       // weaponType has the hand gun slot
    bool launcher = false;      // weaponType has the secondary (launcher) slot
    int muzzles = 1;            // number of muzzles; a second one is a grenade launcher
    int magazineAmmo = 0;       // rounds in the first muzzle's typical magazine
    float minOpticsZoom = 1;    // smallest opticsZoomMin over the muzzles (smaller = more magnification)
    bool lightLauncher = false; // a light AT launcher (see IsLightLauncherName)
};

// Light AT launchers by CfgWeapons class name: LAW and RPG.
bool IsLightLauncherName(const char* className);

// Belt-fed weapons carry at least this many rounds per magazine.
constexpr int MachineGunMinAmmo = 75;
// opticsZoomMin at or below this means a magnified (sniper) scope.
constexpr float SniperZoomMax = 0.15f;

// Infers the class from the weapon's traits when its config has no explicit
// "handling" entry.
HandlingClass Classify(const WeaponTraits& traits);

// Parses a config "handling" value: "light", "rifle", "rifleAttached" (or
// "rifleGL"), "lightLauncher", "machineGun" (or "heavy") or "launcher",
// case-insensitive.
// Returns false and leaves `out` alone otherwise.
bool ParseHandling(const char* text, HandlingClass& out);

// Machine guns and sniper rifles have a bipod (always deployed for now).
bool HasBipod(const WeaponTraits& traits, HandlingClass handling);

// Half-width of the floating zone, in radians.
float FloatZone(HandlingClass handling);

// Pistols and SMGs track the aim with no lag at all.
bool InstantFollow(HandlingClass handling);

// How the gun chases the aim on one axis (elevation or turn).
struct FollowLimits
{
    float accel;    // rad/s^2, both speeding up and braking
    float maxSpeed; // rad/s
};

FollowLimits Follow(HandlingClass handling);

// Advances one gun axis towards `target`, which itself moves at `targetSpeed`.
// The gun speeds up and brakes within `limits.accel`, so it lags the aim and
// settles on it without overshooting much.
void StepFollow(float& pos, float& speed, float target, float targetSpeed, const FollowLimits& limits, float deltaT);

// Multiplier on the random part of aiming sway. Resting on a bipod (prone or
// on cover) removes it; cover without a bipod steadies like prone.
float SwayFactor(HandlingClass handling, Stance stance, bool bipod, bool cover = false);

// Breathing sway, in radians, for a breathing cycle at `phase` (0..1).
// `winded` is 0 when rested and 1 after a full sprint. Returns false (and zero
// offsets) when the weapon rests on a bipod.
struct SwayOffset
{
    float elevation; // added to the gun's elevation
    float turn;      // added to the gun's turn
};

SwayOffset BreathingSway(HandlingClass handling, Stance stance, bool bipod, bool cover, float winded, float phase);

// Seconds per breath. The breathing sound loops `soundLength` seconds of audio
// and plays faster when winded, so sway keeps time with it.
float BreathPeriod(float soundLength, float soundFreq, float winded);

// How much slower being winded (laboured breathing and the extra sway) wears
// off than the stamina that limits running.
constexpr float WindedRecoveryScale = 0.3f;
// Being winded builds up this many times faster than tiredness, so even a
// short sprint leaves you out of breath.
constexpr float WindedGain = 2.5f;

// Being winded follows tiredness straight up, then recovers more slowly.
// `recovery` is the per-second rate tiredness is recovering at (>= 0).
float UpdateWinded(float winded, float tired, float recovery, float deltaT);

// Multiplier on recoil: much softer on a bipod when prone.
float RecoilFactor(Stance stance, bool bipod);
} // namespace Poseidon::WeaponHandling
