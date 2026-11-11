#pragma once

// Rules for how a soldier reacts to being shot at. Pure arithmetic, no engine
// types, so it can be unit tested; AI/UnderFire.cpp applies it to the AI.
//
// - Suppression: each round passing close adds stress (more the closer it
//   passes); it wears off with a half-life of a few seconds. 0 = calm,
//   1 = pinned.
// - The shooter's position is estimated from the round itself: back along its
//   flight line, at the true range scaled by an error that shrinks with skill,
//   plus some side error. Good enough to fire back at, not to snipe with.
// - Reaction: a soldier under fire who is not covered from the shooter moves
//   to cover nearby. In cover he alternates between ducking (below the cover)
//   and returning fire (one stance up), staying down longer the harder he is
//   suppressed. Once the fire stops for a while he carries on.
// - Fighting retreat: a group that is losing (as the stock flee check says),
//   or pinned with a man down, falls back in two halves: one half covers
//   while the other throws smoke and runs back to cover; then they swap.

namespace Poseidon::UnderFire
{
struct Vec
{
    float x = 0, y = 0, z = 0;
};

// --- suppression -----------------------------------------------------------

constexpr float StressHalfLife = 4.0f;    // seconds
constexpr float NearMissRadius = 12.0f;    // a pass within this counts (m)
constexpr float NearMissStress = 0.35f;   // a round right past the head
constexpr float HitNearbyStress = 0.5f;   // a man hit within HitNearbyRadius
constexpr float HitNearbyRadius = 10.0f;  // m
constexpr float PinnedSuppression = 0.7f; // at or above: pinned

struct Stress
{
    float level = 0;    // at `time`
    float time = -1e9f; // when `level` was last set
    float lastNearMiss = -1e9f;
};

// The suppression now, worn off since it was last set.
float Suppression(const Stress& s, float now);
// Stress from one round passing `passDistance` metres away (0 beyond
// NearMissRadius). Courage (0..1, the unit's ability) takes the edge off.
float NearMissAmount(float passDistance, float courage);
// Add stress (capped at 1) at `now`.
void AddStress(Stress& s, float amount, float now, bool nearMiss);

// How much wider his aim wanders under `suppression` (his aim error times
// this): 1 calm, up to 1 + SuppressedSpread pinned, less for the skilled
// (`ability` 0..1: half as much at full skill).
constexpr float SuppressedSpread = 3.0f;

// How heavy a round is, as its suppression, flinch and crack go: its hit
// (CfgAmmo) against a 5.56 mm round's, sqrt, within 0.7 (pistols) .. 2.2 (.50).
float CaliberScale(float hit);
// A man flinching from a round past him within FlinchRadius: how hard (0 .. 1
// for a rifle round past the ear, more for heavier ones).
constexpr float FlinchRadius = 3.0f; // m
float FlinchStrength(float passDistance, float caliber);
// Suppression makes a man breathe hard: his sway as if this winded at full.
constexpr float SuppressedSway = 0.8f;
float AimSpread(float suppression, float ability);

// --- attention ---------------------------------------------------------------
// Fire from one way draws a soldier's eyes that way: what he makes out there
// he makes out more readily, the rest less, as much as `attention` (his own
// suppression, or a man near him's at NearbyAttention of it). `cosToFire`: the
// cosine of the angle between where he looks for a target and where the fire
// comes from; within AttentionCone it counts as that way.
constexpr float NearbyAttention = 0.5f;  // a man near him suppressed: this much of it
constexpr float NearbyRadius = 40.0f;    // m
constexpr float AttentionCone = 0.82f;   // cos 35 degrees
constexpr float AttentionToward = 1.0f;  // that way: up to 1 + this
constexpr float AttentionAway = 0.6f;    // elsewhere: down to 1 - this
float AttentionFactor(float attention, float cosToFire);

// The enemy he faces suppressed (the mean suppression of those known to be
// there): at or above WonFirefight, the firefight is won and a team may close.
constexpr float WonFirefight = 0.35f;

// --- the shooter -----------------------------------------------------------

// Where a soldier thinks a round came from. `pass` is where it passed him,
// `flight` its direction of flight (any length), `range` the true distance
// back to the shooter. `skill` 0..1. r1..r3 are random numbers in [0, 1).
// Range error: up to +-50% at no skill, +-15% at full skill. Side error: up
// to 10 degrees at no skill, 3 at full skill.
Vec EstimateOrigin(Vec pass, Vec flight, float range, float skill, float r1, float r2, float r3);
// How far off an estimate may be and still be fired back at (m).
float ReturnFireTolerance(float range);

// --- cover -----------------------------------------------------------------

enum class Cover
{
    None,  // seen standing, kneeling and prone
    Prone, // hidden only lying down
    Kneel, // hidden kneeling (and lying)
};

enum class Stance
{
    Auto, // no override
    Prone,
    Kneel,
    Up,
};

// Ducking and firing stances behind a given cover.
Stance DownStance(Cover c);
Stance UpStance(Cover c);

// Score of a candidate cover point (lower is better), or a negative number if
// it is no good. `distance` from the soldier, `closer` how much nearer the
// shooter it is than he is now (negative = further away).
float CoverScore(Cover c, float distance, float closer);

constexpr float CoverSearchRadius = 15.0f; // m (near enough to stay with the squad: never more than 20 m apart)
constexpr float CoverRecheck = 8.0f;       // s between cover searches

// --- the reaction ----------------------------------------------------------

enum class Phase
{
    Calm,
    ToCover, // running to a cover point
    Down,    // ducked behind cover
    Up,      // returning fire from cover
};

constexpr float ReactAt = 0.08f;      // suppression that starts a reaction (a round a few metres off)
constexpr float CalmAfter = 20.0f;    // s without a near miss to carry on
constexpr float CoverTimeout = 15.0f; // s to reach cover before giving up

struct Reaction
{
    Phase phase = Phase::Calm;
    float phaseUntil = 0; // Down/Up: when to switch; ToCover: give up
};

// How long to stay ducked / up, given suppression and a random r in [0, 1).
float DownTime(float suppression, float r);
float UpTime(float suppression, float r);

// The next phase. `arrived`: at the cover point (ToCover). `hasCover`: a cover
// point was found (Calm -> ToCover, otherwise go straight to Down/Up where he
// is).
Phase NextPhase(const Reaction& r, float suppression, float sinceNearMiss, float now, bool arrived, bool hasCover);

// --- fighting retreat ------------------------------------------------------

constexpr float RetreatLeg = 35.0f;        // m a bound goes back past the covering half (sprinted)
constexpr int RetreatLegs = 4;             // bounds before it ends
constexpr float RetreatLegTimeout = 25.0f; // s for the moving half to get there
constexpr float SmokeBloom = 2.5f;         // s from the throw to running
constexpr float RetreatQuiet = 15.0f;      // s without near misses ends it
constexpr float RetreatCooldown = 90.0f;   // s after one before another / a flee

struct GroupPicture
{
    int men = 0;            // alive, on foot, AI
    int pinned = 0;         // of them, at PinnedSuppression or above
    int lost = 0;           // dead or out since the group was formed
    bool wouldFlee = false; // the stock courage check says flee
    bool hasThreat = false; // some idea where the enemy is
    int enemies = 0;        // enemy soldiers it knows of near it
    int enemyLost = 0;      // ... and of them seen dead
    int shooters = 0;       // enemies firing at it lately (told apart)
    bool helplessVsAir = false;    // an aircraft at it, and no machine gun or air defence to answer
    bool helplessVsArmour = false; // armour coming, and no armour of its own, a couple of rockets at most
};

bool ShouldRetreat(const GroupPicture& g);
// How many of `men` soldiers moving back throw smoke: half, rounded up (a
// man alone throws his).
int SmokeThrowerCount(int men);

// How a group falls back:
// - Bound: in two halves, one sprinting RetreatLeg back while the other lays
//   down fire on the enemy, then they swap (RetreatLegs bounds).
// - Peel: an Australian peel, for a few men close to the enemy: the man
//   furthest back fires on them as fast as he can while the rest run PeelGap
//   past him; then the man now furthest back does the same (PeelLegs).
// - Panic: pinned and badly hurt, they throw their smoke and sprint
//   PanicDistance away together, once.
enum class RetreatMode
{
    Bound,
    Peel,
    Panic,
};
constexpr int PeelMaxMen = 5;            // a peel with this many men at most
constexpr float PeelMaxRange = 200.0f;   // m: ... and the enemy this close
constexpr float PeelGap = 15.0f;         // m each runs past the man firing
constexpr int PeelLegs = 6;
constexpr float PanicDistance = 80.0f;   // m
// Panic: most of them pinned and half the group lost (or the stock courage
// check says flee and they have lost a man). `threatDistance`: to where the
// enemy is thought to be.
RetreatMode ChooseRetreat(const GroupPicture& g, float threatDistance);
} // namespace Poseidon::UnderFire
