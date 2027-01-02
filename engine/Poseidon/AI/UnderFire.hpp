#pragma once

// AI soldiers under fire: they take cover, return fire at where they think the
// fire comes from, and a group that is losing falls back in a fighting retreat
// behind smoke. The rules are in UnderFireModel.hpp; this applies them.
//
// Only AI groups without a player in them react this way (the player's squad
// has its own orders, AI/SquadControl.*). Soldiers in vehicles are left alone.
//
// Hooks:
// - ShotBullet::SupersonicCrack calls NearMiss for each soldier a supersonic
//   round passes close to.
// - Soldier::AIPilot calls Think every frame, steers to Steer's point when it
//   gives one (instead of the formation / command move), and applies
//   WantedStance.
// - AIGroup::Think calls GroupThink before its flee check.

#include <Poseidon/AI/UnderFireModel.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <vector>

namespace Poseidon
{
class AIUnit;
class AIGroup;
class EntityAI;

namespace UnderFire
{
enum class RetreatRole
{
    None,
    Cover, // the half that stays and fires
    Move,  // the half that throws smoke and runs back
};

// Kept on each AIUnit.
struct UnitState
{
    Stress stress;
    Reaction reaction;

    // where he thinks the fire comes from, and when he last had a round past
    Vector3 threat = VZero;
    float threatTime = -1e9f;
    float threatRange = 0;

    // the cover he is using or making for
    Vector3 cover = VZero;
    Cover coverLevel = Cover::None;
    bool hasCover = false;
    float coverSearched = -1e9f;

    bool coveringSet = false; // covering fire switched on by this

    RetreatRole role = RetreatRole::None;
    Vector3 retreatPoint = VZero;
    bool throwsSmoke = false;
    bool smokeThrown = false;
    // laying down fire on the enemy (a covering man in a retreat): his bursts
    float burstUntil = 0;
    float nextBurst = 0;

    float nextThink = 0;

    // where his attention is drawn (AttentionCoef): the way the fire comes
    // from, his own or a man's near him, and how strongly (0..1)
    Vector3 attentionAt = VZero;
    float attention = 0;

    // the squad's contact drill (GroupState::drill): going to drillPos,
    // firing on the enemy, or holding a defensive position looking round
    bool drillMove = false;
    bool drillFire = false;
    bool drillHold = false;
    bool drillThrown = false; // his grenade, launcher round or rocket used this close
    Vector3 drillPos = VZero;

    // scattering from shellfire (ArtilleryBlast): running for scatterTo till
    // scatterUntil, then down where he got to
    Vector3 scatterTo = VZero;
    float scatterUntil = -1e9f;
};

// A squad that has made contact: fire on them, then (stronger) close by
// bounds, grenades and rockets, rush the position, search for survivors,
// go back and hold.
enum class Drill
{
    None,
    Suppress,
    Bound,
    Close,
    Rush,
    Search,
    Return,
    Hold,
};

// Kept on each AIGroup.
struct GroupState
{
    bool retreating = false;
    RetreatMode mode = RetreatMode::Bound; // how (ChooseRetreat)
    int anchor = -1;                       // a peel: the man firing (his ID)
    int leg = 0;
    int movingHalf = 0; // 0 or 1: which half of the men (by order) runs this leg
    float legStart = 0;
    float runAt = 0; // the moving half starts running (after the smoke)
    float cooldownUntil = -1e9f;
    int maxMen = 0;
    Vector3 away = VZero; // flat, unit length: the way back
    Vector3 threat = VZero;
    float nextThink = 0;

    bool noDrill = false;   // left to its own orders (the campaign's saboteurs): no drill, no falling back
    Drill drill = Drill::None;
    float drillSince = 0;   // the phase began
    float drillSeen = -1e9f; // an enemy last made out (or fire taken)
    Vector3 drillEnemy = VZero;
    Vector3 drillHome = VZero; // where the squad was: it goes back there
    int drillHalf = 0;          // bounding: which half moves
    int drillStep = 0;          // searching: the leg it is on
    float drillRest = -1e9f;    // no investigating before then
    float laserRest = -1e9f;    // no going after a laser seen (through night vision) before then
    float flareNext = -1e9f; // a stock mission's group: its next flare (StockGroupThink), and how many it put up
    int flares = 0;
    float smokeNext = -1e9f; // and its next smoke (StockSmoke), and how many
    int smokes = 0;
    // the enemies who fired at it lately (only told apart, never followed) and when
    const void* shooters[8] = {};
    const void* shooterGroups[8] = {};
    float shotAt[8] = {};
};
// How many enemies have fired at the group in the last ShooterMemory s.
constexpr float ShooterMemory = 15.0f;
int RecentShooters(const GroupState& gs, float now);

// RETURN FIRE (the owner 12-29): a man told to hold his fire, but to return it
// (AIUnit::SetReturnFire), fires only once his group has been fired at, only
// at those who did and the men with them, and till ReturnFireMemory s after
// their last round. Seen alone, he still holds.
constexpr float ReturnFireMemory = 30.0f;
// `shooter` (of `shooterGroup`, may be null) fired at the group now.
void NoteShooter(GroupState& gs, const void* shooter, const void* shooterGroup, float now);
// Fired at lately enough to be firing back.
bool InContact(const GroupState& gs, float now);
// `target` (of `targetGroup`) is one of those to fire back at.
bool FiredAtUs(const GroupState& gs, const void* target, const void* targetGroup, float now);
// A round of `shooter`'s hit one of the group's men or its vehicle.
void NoteHit(AIGroup* group, EntityAI* shooter);

// A supersonic round passed `passDistance` metres from `unit`'s soldier, at
// `pass`, flying along `flight`, fired by `shooter` (may be null). False: he
// doesn't react this way (a player's squad, a vehicle crew).
// `caliber` (CaliberScale): how heavy the round is, its stress times it.
bool NearMiss(AIUnit* unit, EntityAI* shooter, Vector3Par pass, Vector3Par flight, float passDistance,
              float caliber = 1.0f);

// A shell from above (artillery, a mortar: Landscape::ExplosionDammage) burst
// at `pos`, its blast `radius` m: the AI soldiers near it scatter in panic,
// running from it (into cover where there is some near), then go to ground.
void ArtilleryBlast(Vector3Par pos, float radius);

// Smoke (SmokeThrowerCount in UnderFireModel.hpp): whether he has a smoke grenade, throw one
// (false: none), and which of `men` throw (those nearest `enemy` that carry
// smoke, SmokeThrowerCount of them at most).
bool CarriesSmoke(const AIUnit* unit);
bool ThrowSmoke(AIUnit* unit);
std::vector<AIUnit*> SmokeThrowers(const std::vector<AIUnit*>& men, Vector3Par enemy);

// Per frame, for each AI soldier.
void Think(AIUnit* unit);

// Where the soldier should go now instead of his orders, the way he should
// face, and how close counts as there. False: follow his orders.
bool Steer(AIUnit* unit, Vector3& pos, Vector3& watch, float& precision);

// Falling back at a run (a retreat's moving man, his smoke thrown): he faces
// and sprints to Steer's point rather than backing off towards it.
bool Sprinting(const AIUnit* unit);

// The stance he should take now, or Stance::Auto.
Stance WantedStance(const AIUnit* unit);

// His aim error times this: wider the more he is suppressed (AimSpread); 1
// for those it does not apply to (the player's squad, crews).
float AimSpreadOf(const AIUnit* unit);

// Alert: his group in combat (COMBAT behaviour) and free to fire. An alert
// soldier engages farther (AlertRangeFactor times the range) and, calm, keeps
// up fire on enemy lately seen where they went to ground (covering fire).
constexpr float AlertRangeFactor = 1.8f;
bool IsAlert(const AIUnit* unit);

// Something overwhelming close by (a helicopter setting men down on top of
// him): at least this suppressed from now.
void Shake(AIUnit* unit, float level);

// How suppressed a soldier is now (0 calm .. 1 pinned): any soldier, the
// player and his squad too (all of them note the rounds past them), so each
// side can tell how far it has won the firefight.
float SuppressionOf(const EntityAI* soldier);

// How much more (or less) readily `unit` makes out something at `target`,
// his attention drawn the way fire comes from (AttentionFactor); 1 calm.
float AttentionCoef(const AIUnit* unit, Vector3Par target);

// Per think of the group. `wouldFlee`: the stock courage check says flee.
// True: a fighting retreat is on (or just ended), so the group must not flee.
bool GroupThink(AIGroup* group, bool wouldFlee);
} // namespace UnderFire
} // namespace Poseidon
