#pragma once

// Weight-driven weapon handling.
//
// Each weapon falls into a handling class by weight. The class sets:
// - the floating zone: how far the aim can move left or right before the body
//   turns (almost none for pistols and SMGs, widest for launchers);
// - the gun's inertia: the cursor always moves at the same speed, but heavier
//   weapons take longer to speed up towards it and to slow down onto it
//   (pistols and SMGs follow instantly);
// - the weight part of weapon sway, which is further scaled by stance, by
//   resting on cover and by a deployed bipod.
// These apply the same with and without aiming down sights.
//
// Sway has two parts: a slow breathing cycle locked to the breathing sound,
// and the engine's random wander. Both grow with weight and fatigue.

namespace Poseidon::WeaponHandling
{
enum class HandlingClass
{
    Light,    // pistols, SMGs
    Rifle,    // rifles, carbines, sniper rifles
    RifleGL,  // rifles with an underslung grenade launcher
    Heavy,    // machine guns
    Launcher, // AT and rocket launchers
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
// Used when the breathing sound's length can't be read.
constexpr float DefaultBreathSeconds = 3.0f;

// Infers the class from the weapon's traits when its config has no explicit
// "handling" entry.
HandlingClass Classify(const WeaponTraits& traits);

// Parses a config "handling" value: "light", "rifle", "rifleGL", "heavy" or
// "launcher" (case-insensitive). Returns false and leaves `out` alone otherwise.
bool ParseHandling(const char* text, HandlingClass& out);

// Machine guns and sniper rifles have a bipod (always deployed for now).
bool HasBipod(const WeaponTraits& traits, HandlingClass handling);

// Half-width of the floating zone, in radians.
float FloatZone(HandlingClass handling);

// Pistols and SMGs track the aim with no lag at all.
bool InstantFollow(HandlingClass handling);

// How fast the gun can speed up or slow down while following the aim, in
// radians per second squared.
float FollowAcceleration(HandlingClass handling);

// Moves one gun axis one step towards `wanted` with limited acceleration.
// The gun brakes in time to stop on the aim instead of overshooting it.
// `speed` is the axis' current angular speed and is updated. Returns the
// rotation change for this step.
float FollowStep(float wanted, float current, float& speed, float gain, float maxAccel, float maxSpeed, float deltaT);

// Multiplier on aiming sway. `braced` means resting on nearby cover. Sway is
// highest standing, lower kneeling, lowest prone or braced; a bipod removes it
// when prone or braced.
float SwayFactor(HandlingClass handling, Stance stance, bool bipod, bool braced);

// Size of the breathing cycle, in radians, for fatigue `tired` (0..1).
float BreathSwayAmplitude(HandlingClass handling, Stance stance, bool bipod, bool braced, float tired);

// Length of one breath, in seconds: the breathing sound's length divided by
// the rate it is played at.
float BreathPeriod(float waveSeconds, float playbackRate);

// Advances the breathing phase (0..1) by `deltaT`.
float AdvanceBreathPhase(float phase, float deltaT, float period);

// Offset of the muzzle at `phase` of a breath: it rises and falls once per
// breath and drifts sideways at twice that rate, tracing a figure eight.
void BreathOffset(float phase, float amplitude, float& up, float& side);
} // namespace Poseidon::WeaponHandling
