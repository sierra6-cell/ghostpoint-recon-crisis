#pragma once

#include <cmath>

// Weight-driven weapon handling.
//
// Each weapon falls into a handling class by weight, and its own weight in
// kilograms (WeaponType::_weight, its attachments' with it) sets its inertia and
// its breathing sway between the classes' (ForWeapon). The class sets:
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
// opticsZoomMin below this means magnified optics of any power (iron sights are
// 0.3-0.35): shown picture-in-picture, round, with the unmagnified view around.
constexpr float ScopeZoomMax = 0.29f;
// An unmagnified sight (iron sights, a red dot) zoomed in with the right mouse
// button held: as far as ArmA's iron sights go (their opticsZoomMin), no further.
constexpr float IronSightZoomCap = 0.25f;
// How far off the view's middle the aim may be down the sights, as a view this wide
// has it: whatever the sight's own field. The gun lies a degree or so off its aim in
// the pose, and breathes; held to a 10x scope's own narrow view the aim was pushed
// back into it with every breath, and crept up for good.
constexpr float SightAimFov = IronSightZoomCap;
inline float SightAimRoom(float fov)
{
    return fov > 0 && fov < SightAimFov ? SightAimFov / fov : 1.0f;
}
// Launcher rounds taking at most this many inventory slots belong to light launchers.
constexpr int LightLauncherMaxSlots = 2;

// How a weapon's weight (kg, loaded, with its attachments) sets how it turns and
// how much his breath moves it: between the class rows below, which are what they
// are for a weapon of these weights. Up to LightKg as the pistol's and SMG's row.
constexpr float LightKg = 2;
constexpr float RifleKg = 4;
constexpr float MachineGunKg = 11;
constexpr float LauncherKg = 17;
// A pistol or SMG, short and held close, counts for this much of its weight; a
// launcher, long and on the shoulder, for this at least.
constexpr float CompactPart = 0.6f;
constexpr float LauncherLeastKg = 4;

// How much quicker than the rows have it every weapon turns: the rows' inertia
// left it behind the aim for twice as long as it should be.
constexpr float QuickerAccel = 2.5f, QuickerSpeed = 1.5f;

// The middle of a weapon's weight, metres ahead of its pistol grip, and the arms'
// and shoulder's behind it that it turns about: the further out, the harder it is
// to turn and to stop (as the square). A foregrip gives the left hand more of a hold.
constexpr float UsualBalance = 0.15f, TurnedAbout = 0.35f;
constexpr float ForegripQuicker = 1.25f;
float Quickness(float balance, bool foregrip);

// What a shot's kick does with a weapon of `weight` kg: how much of it goes up (a
// rifle's: all of it), the rest to either side at random; a foregrip keeps some
// more of it down, none of that to the sides. `seen`, `back`: how far the weapon is
// seen to jump and to be pushed back.
struct Kick
{
    float up = 1, aside = 0, seen = 1, back = 1;
};
constexpr float KickLeast = 0.4f, KickMost = 1.1f, ForegripKick = 0.85f;
Kick KickOf(float weight, bool foregrip);

// What a weapon like it weighs, for one with no weight in its config.
float TypicalWeight(const WeaponTraits& traits, HandlingClass handling);

// Infers the class from the weapon's traits when its config has no explicit
// "handling" entry.
HandlingClass Classify(const WeaponTraits& traits);

// Parses a config "handling" value: "light", "rifle", "rifleAttached" (or
// "rifleGL"), "lightLauncher", "machineGun" (or "heavy") or "launcher",
// case-insensitive. Returns false and leaves `out` alone otherwise.
bool ParseHandling(const char* text, HandlingClass& out);

// Machine guns and sniper rifles have a bipod (always deployed for now).
bool HasBipod(const WeaponTraits& traits, HandlingClass handling);

// ---------------------------------------------------------------------------
// Tuning: every number the functions below use, adjustable while the game runs
// (dev panel, Weapons tab) and saved to a text file of `key = value` lines.
// Each class has a row; a weapon can override its class with a row of its own.
// ---------------------------------------------------------------------------

constexpr int HandlingClassCount = 6;

struct ClassTuning
{
    float floatZoneDeg; // free aim either side before the body turns
    float accel;        // gun inertia, rad/s^2, speeding up and braking (0 = follows the aim instantly)
    float maxSpeed;     // fastest the gun turns, rad/s
    float sway;         // random sway multiplier
    float jitter;       // random jitter standing still and rested
    float breathRested; // breathing sway, in units of Tuning::breathAmplitude, when rested
    float breathWinded; // the same after a full sprint
    float recoil[3];    // recoil multiplier standing, kneeling, prone
    float bipodRecoil;  // recoil multiplier left on a resting bipod (prone or on cover)
    float spread;       // multiplier on the config's dispersion
    float minGroupMoa;  // tightest group the weapon shoots, MOA (0 = none)
    float accelRampDeg; // how far from the aim the gun gets its full acceleration, degrees; closer in
                        // it has less (down to a quarter on the aim), so it eases onto it (0 = always full)
    float quickness = 1; // what its balance makes of its acceleration (Quickness; not saved)
};

struct WeaponTuning
{
    char name[64]; // CfgWeapons class
    ClassTuning params;
    // whether its inertia (accel, maxSpeed, accelRamp) and breathing are its own, or
    // its weight's (a row saved before weapons had weights)
    bool ownMotion;
};

constexpr int MaxWeaponOverrides = 64;

struct Tuning
{
    ClassTuning classes[HandlingClassCount];
    float swayStance[3];      // random sway standing, kneeling, prone/cover
    float breathStance[3];    // breathing sway standing, kneeling, prone/cover
    float breathAmplitude;    // radians: a rested rifleman standing
    float breathTurnRatio;    // side-to-side part of the breathing figure of eight
    float restedBreathPeriod; // seconds per breath at rest
    float windedRecovery;     // winded wears off at this fraction of the stamina recovery rate
    float recoilMoving;       // recoil multiplier at a run (1 = moving does not matter)
    float recoilShiftUp;      // aim left higher after each shot, degrees per unit of recoil
    float recoilShiftSide;    // and to one side, up to this many degrees
    float cameraOffset[3];    // first-person camera shift, metres: right, up, forward
                              // (added to the soldier type's cameraOffset[])
    float stopBothAxes;       // 1: the gun crossing the aim's vertical or horizontal line stops it on
                              // both (each axis always stops on its own line)
    WeaponTuning weapons[MaxWeaponOverrides];
    int weaponCount;
};

// Built-in values.
const Tuning& DefaultTuning();
// The live values every function below reads.
Tuning& CurrentTuning();

const char* HandlingClassName(HandlingClass handling);  // "rifle", "machineGun"...
const char* HandlingClassLabel(HandlingClass handling); // "Rifle", "Machine gun"...

// The row a weapon uses: its own override if it has one, else its class's.
const ClassTuning& Params(HandlingClass handling, const char* weapon = nullptr);
// The weapon's override row, or null.
ClassTuning* FindOverride(const char* weapon);
// Adds an override row for the weapon, starting from its class's values (of a
// weapon of `weight` kg, if given). Returns null when the table is full.
ClassTuning* AddOverride(const char* weapon, HandlingClass handling, float weight = 0);
// The weapon's override row to edit, added if it has none; one from before
// weapons had weights takes its weight's inertia and breathing first.
ClassTuning* EditOverride(const char* weapon, HandlingClass handling, float weight);
void RemoveOverride(const char* weapon);

// `row` with the inertia and breathing of a weapon of `weight` kg.
ClassTuning MotionByWeight(const ClassTuning& row, HandlingClass handling, float weight);
// What the weapon handles with: its class's row (or its own), moved by its weight.
// `quickness`: Quickness's.
ClassTuning ForWeapon(HandlingClass handling, const char* weapon, float weight, float quickness = 1);

// Writes / reads the tuning file. Reading starts from the built-in values, so
// a file may list only what it changes; unknown keys are ignored.
bool SaveTuning(const char* path, const Tuning& tuning);
bool LoadTuning(const char* path, Tuning& tuning);

// Group size per unit of dispersion: dispersion is the largest per-axis
// deviation (rad) with shots bunched towards the middle; 0.00125 gives groups
// of about 5 MOA.
constexpr float DispersionPerGroupMoa = 0.00025f;

// ---------------------------------------------------------------------------
// Each function comes in two forms: with a tuning row (a weapon's Params), and
// with a class (its class row).
// ---------------------------------------------------------------------------

// Half-width of the floating zone, in radians.
float FloatZone(const ClassTuning& params);
float FloatZone(HandlingClass handling);

// Guns with no inertia (pistols and SMGs) track the aim with no lag at all.
bool InstantFollow(const ClassTuning& params);
bool InstantFollow(HandlingClass handling);

// How the gun chases the aim on one axis (elevation or turn).
struct FollowLimits
{
    float accel;    // rad/s^2, both speeding up and braking
    float maxSpeed; // rad/s
    float rampRange; // rad: the distance from the aim with full acceleration (0 = everywhere)
};

FollowLimits Follow(const ClassTuning& params);
FollowLimits Follow(HandlingClass handling);

// What to move the aim by this frame: the mouse's `moved` joins `left`, let out
// over MouseEase seconds; nothing is lost. `deltaT` below 0: all of it at once.
constexpr float MouseEase = 0.03f;
inline float EaseMouse(float& left, float moved, float deltaT)
{
    left += moved;
    const float out = deltaT < 0 || std::fabs(left) < 1e-5f ? left : left * (1 - std::exp(-deltaT / MouseEase));
    left -= out;
    return out;
}

// Advances one gun axis towards `target`, which itself moves at `targetSpeed`.
// The gun speeds up and brakes within `limits.accel`, so it lags the aim and
// settles on it, braking to a stop on it: it never swings past the aim.
void StepFollow(float& pos, float& speed, float target, float targetSpeed, const FollowLimits& limits, float deltaT);

// Multiplier on the random part of aiming sway. Resting on a bipod (prone or
// on cover) removes it; cover without a bipod steadies like prone.
float SwayFactor(const ClassTuning& params, Stance stance, bool bipod, bool cover = false);
float SwayFactor(HandlingClass handling, Stance stance, bool bipod, bool cover = false);
// Heavy weapons (the machine guns, the M82: WeaponType::_heavySway) keep
// their standing sway at HeavyStandingSway (what swayStanding was) when the
// others' was lowered: the factor to put on SwayFactor for them standing.
constexpr float HeavyStandingSway = 1.0f;
float HeavyStandingFactor();
// A double magazine's weight on the weapon (WeaponType::_doubleMagazine): more
// random sway standing (its inertia and breathing sway by its weight).
constexpr float DoubleMagazineSway = 1.2f;

// Breathing sway, in radians, for a breathing cycle at `phase` (0..1).
// `winded` is 0 when rested and 1 after a full sprint. Zero when the weapon
// rests on a bipod.
struct SwayOffset
{
    float elevation; // added to the gun's elevation
    float turn;      // added to the gun's turn
};

SwayOffset BreathingSway(const ClassTuning& params, Stance stance, bool bipod, bool cover, float winded, float phase);
SwayOffset BreathingSway(HandlingClass handling, Stance stance, bool bipod, bool cover, float winded, float phase);

// Random jitter when standing still and rested, before stance and weight
// scaling. None for pistols and SMGs.
float RestingJitter(const ClassTuning& params);
float RestingJitter(HandlingClass handling);

// Seconds per breath: slow and calm when rested, speeding up to the tempo of
// the breathing sound (a `soundLength` second loop that plays faster when
// winded) as the soldier gets out of breath.
float BreathPeriod(float soundLength, float soundFreq, float winded);

// Being winded follows tiredness straight up, then recovers more slowly
// (Tuning::windedRecovery times the stamina rate).
// `recovery` is the per-second rate tiredness is recovering at (>= 0).
float UpdateWinded(float winded, float tired, float recovery, float deltaT);

// Battle zero of a hand-held weapon, from its muzzle velocity (m/s): the range
// (m) at which the round, fired from under the sights, meets the line of sight
// again on its way down. Rifles and machine guns 300 m, submachine guns 100 m,
// pistols 25 m.
float ZeroRange(float muzzleVelocity);

// The direction (unit, world) to fire a round from `muzzle` so it meets the
// line of sight from `eye` along `sight` (unit) at `range`, under the engine's
// bullet flight: gravity times `coefGravity` (G 9.81) and drag
// `airFriction` * v * |v| (negative). Arrays are x, y (up), z.
void ZeroedDirection(const float muzzle[3], const float eye[3], const float sight[3], float range,
                     float muzzleVelocity, float airFriction, float coefGravity, float out[3]);

// The direction (unit, world) to fire a round from `muzzle` to meet a target
// now at `target` moving at `targetVelocity`, the round leaving at
// `muzzleVelocity` on top of the shooter's own `shooterVelocity` (a vehicle's
// rounds carry its speed), under the same flight as ZeroedDirection. Returns
// the round's time of flight (s) to the meeting point.
float LeadDirection(const float muzzle[3], const float target[3], const float targetVelocity[3],
                    const float shooterVelocity[3], float muzzleVelocity, float airFriction, float coefGravity,
                    float out[3]);

// Dispersion a hand-held weapon fires with, from its config dispersion:
// scaled by the spread and no tighter than the minimum group (machine guns get
// a wider cone than their config's rifle-like accuracy).
float Dispersion(const ClassTuning& params, float configDispersion);
float Dispersion(HandlingClass handling, float configDispersion);

// Recoil multiplier for a shooter moving at `speed` (m/s): 1 standing still,
// growing to Tuning::recoilMoving at a run (4.5 m/s) and beyond.
float MovingRecoil(float speed);

// The part of a shot's kick that stays: after the recoil wears off the aim is
// left this much higher and to one side (radians; elevation up, turn either
// way). `recoilFactor` is the shot's recoil multiplier, `random` a number in
// [0, 1) that picks the side and varies the size.
struct AimShift
{
    float elevation;
    float turn;
};
AimShift RecoilShift(float recoilFactor, float random, const Kick& kick = {});

// Multiplier on recoil: the stance's factor, or the bipod's when one rests on
// the ground or on cover.
float RecoilFactor(const ClassTuning& params, bool bipod, Stance stance, bool cover);
float RecoilFactor(HandlingClass handling, bool bipod, Stance stance, bool cover);
} // namespace Poseidon::WeaponHandling
