#pragma once

// Weight-driven weapon handling.
//
// Each weapon falls into a handling class by weight. The class sets:
// - the floating zone: how far the aim can move left or right before the body
//   turns (none for pistols and SMGs, widest for machine guns and launchers);
// - the gun's inertia: the aim (cursor) moves freely, and the gun accelerates
//   towards it and brakes to settle on it. This covers both the gun within the
//   floating zone and the body turning beyond it. Pistols and SMGs follow
//   instantly; heavier classes take longer to get up to speed and to slow down;
// - the weight part of weapon sway. Sway has a breathing part (slow when
//   rested, panting in time with the breathing sound when winded) and a random
//   part. Pistols and SMGs only sway when winded. Both shrink from standing to
//   kneeling to prone or resting on cover, and a bipod removes them when prone
//   or on cover.
// These apply the same with and without aiming down sights.

namespace Poseidon::WeaponHandling
{
enum class HandlingClass
{
    Light,         // pistols, SMGs
    Rifle,         // rifles, carbines
    RifleAttached, // rifles with an underslung grenade launcher or a magnified scope
    LightLauncher, // light disposable-style AT launchers (LAW, RPG)
    MachineGun,    // belt-fed machine guns
    Launcher,      // heavier AT and AA launchers (Carl Gustav, AT4, Stinger, Strela)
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
    bool launcher = false;   // takes only the secondary (launcher) slot; M60/PK take both
    int muzzles = 1;         // number of muzzles; a second one is a grenade launcher
    int magazineAmmo = 0;    // rounds in the first muzzle's typical magazine
    int magazineSlots = 0;   // inventory slots that magazine takes
    float initSpeed = 0;     // muzzle velocity of that magazine, m/s
    float minOpticsZoom = 1; // smallest opticsZoomMin over the muzzles (smaller = more magnification)
};

// Belt-fed weapons carry at least this many rounds per magazine.
constexpr int MachineGunMinAmmo = 75;
// opticsZoomMin at or below this means a magnified (sniper) scope.
constexpr float SniperZoomMax = 0.15f;
// Launcher rounds taking at most this many inventory slots belong to light launchers.
constexpr int LightLauncherMaxSlots = 2;

// Infers the class from the weapon's traits when its config has no explicit
// "handling" entry.
HandlingClass Classify(const WeaponTraits& traits);

// Parses a config "handling" value: "light", "rifle", "rifleAttached" (or
// "rifleGL"), "lightLauncher", "machineGun" (or "heavy") or "launcher",
// case-insensitive. Returns false and leaves `out` alone otherwise.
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

// Random jitter when standing still and rested, before stance and weight
// scaling. None for pistols and SMGs.
float RestingJitter(HandlingClass handling);

// Seconds per breath: slow and calm when rested, speeding up to the tempo of
// the breathing sound (a `soundLength` second loop that plays faster when
// winded) as the soldier gets out of breath.
float BreathPeriod(float soundLength, float soundFreq, float winded);

// How much slower being winded (laboured breathing and the extra sway) wears
// off than the stamina that limits running.
constexpr float WindedRecoveryScale = 0.15f;

// Being winded follows tiredness straight up, then recovers more slowly.
// `recovery` is the per-second rate tiredness is recovering at (>= 0).
float UpdateWinded(float winded, float tired, float recovery, float deltaT);

// Smallest dispersion an infantry weapon of this class fires with: machine
// guns get a wider cone than their config's near rifle accuracy.
float MinDispersion(HandlingClass handling);

// Multiplier on recoil: a bipod resting on the ground or on cover soaks up most of it.
float RecoilFactor(bool bipod, Stance stance, bool cover);
} // namespace Poseidon::WeaponHandling
