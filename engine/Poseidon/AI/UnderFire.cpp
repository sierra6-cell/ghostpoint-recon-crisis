#include <Poseidon/AI/UnderFire.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/VehicleAI.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Time/Time.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/World.hpp>
#include <Random/randomGen.hpp>

#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Poseidon
{
namespace UnderFire
{
namespace
{
constexpr float ThinkEvery = 0.25f;       // s, per soldier
constexpr float GroupThinkEvery = 0.5f;   // s
constexpr float ThreatMemory = 30.0f;     // s an estimate is good for
constexpr float ShooterEyeHeight = 1.5f;  // m above the ground at the estimate
constexpr float KneelHeight = 1.0f;       // m: the chest of a kneeling man
constexpr float ProneHeight = 0.35f;      // m: the head of a man lying down
constexpr float HiddenBelow = 0.3f;       // visibility under this = covered
constexpr float Arrived = 2.0f;           // m from a point counts as there
constexpr float HoldInOpenAt = 0.15f;     // suppression that puts a man with no cover near down where he is
constexpr float ReturnFireRange = 400.0f; // m: beyond this, no fire back at a guess

float Now()
{
    return Glob.time.toFloat();
}

Vec ToVec(Vector3Par v)
{
    return Vec{v.X(), v.Y(), v.Z()};
}

Vector3 Flat(Vector3Par v)
{
    Vector3 f(v.X(), 0, v.Z());
    const float s2 = f.SquareSize();
    return s2 > 1e-6f ? f * InvSqrt(s2) : Vector3(0, 0, 1);
}

Vector3 OnGround(Vector3 p, float above = 0)
{
    p[1] = GLandscape->SurfaceYAboveWater(p.X(), p.Z()) + above;
    return p;
}

// An AI soldier on foot, alive, in an AI group: he reacts.
bool Eligible(const AIUnit* unit)
{
    if (!unit || unit->GetLifeState() != AIUnit::LSAlive || unit->IsAnyPlayer() || !unit->IsFreeSoldier())
    {
        return false;
    }
    const AIGroup* group = unit->GetGroup();
    const EntityAI* veh = unit->GetVehicle();
    return group && !group->IsAnyPlayerGroup() && veh && !veh->IsDammageDestroyed() && veh->IsLocal();
}

bool ThreatFresh(const UnitState& st, float now)
{
    return now - st.threatTime < ThreatMemory;
}

// How well `pos` (on the ground) is hidden from someone at `eye`.
Cover CoverAt(Vector3Par pos, Vector3Par eye, const Object* self)
{
    const Vector3 ground = OnGround(pos);
    const float kneel =
        GLandscape->Visible(eye, ground + Vector3(0, KneelHeight, 0), 0.1f, self, nullptr, ObjIntersectFire);
    if (kneel < HiddenBelow)
    {
        return Cover::Kneel;
    }
    const float prone =
        GLandscape->Visible(eye, ground + Vector3(0, ProneHeight, 0), 0.1f, self, nullptr, ObjIntersectFire);
    return prone < HiddenBelow ? Cover::Prone : Cover::None;
}

// Another man of the group is using or making for a point this close.
bool Taken(const AIUnit* unit, Vector3Par pos)
{
    const AIGroup* group = unit->GetGroup();
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        const AIUnit* other = group->UnitWithID(i + 1);
        if (!other || other == unit)
        {
            continue;
        }
        const UnitState& o = other->UnderFireState();
        if (o.hasCover && o.cover.DistanceXZ2(pos) < Square(2.0f))
        {
            return true;
        }
        if (o.role == RetreatRole::Move && o.retreatPoint.DistanceXZ2(pos) < Square(2.0f))
        {
            return true;
        }
    }
    return false;
}

struct Candidate
{
    Vector3 pos;
    float guess; // the score if it turned out to hide him kneeling
};

// The best cover within `radius` of `around` from someone at `eye`; false if
// none. `from` is where the soldier is now (distance is measured from there).
bool FindCover(AIUnit* unit, Vector3Par around, float radius, Vector3Par eye, Vector3& best, Cover& bestLevel)
{
    const EntityAI* self = unit->GetVehicle();
    const Vector3 from = unit->Position();
    const float fromThreat = from.DistanceXZ(eye);

    std::vector<Candidate> candidates;
    auto consider = [&](Vector3 p)
    {
        p = OnGround(p);
        const float closer = fromThreat - p.DistanceXZ(eye);
        const float guess = CoverScore(Cover::Kneel, p.DistanceXZ(from), closer);
        if (guess >= 0 && p.DistanceXZ2(around) <= Square(radius))
        {
            candidates.push_back({p, guess});
        }
    };

    // where he is now, and the far side of anything solid nearby
    consider(around);
    int xMin, xMax, zMin, zMax;
    ObjRadiusRectangle(xMin, xMax, zMin, zMax, around, around, radius);
    for (int x = xMin; x <= xMax; x++)
    {
        for (int z = zMin; z <= zMax; z++)
        {
            const ObjectList& list = GLandscape->GetObjects(z, x);
            for (int i = 0; i < list.Size(); i++)
            {
                Object* obj = list[i];
                if (!obj || obj == self || !obj->Static() || obj->GetType() == Network || obj->GetType() == Temporary ||
                    obj->GetType() == TypeTempVehicle || obj->CollisionSize() < 0.4f)
                {
                    continue;
                }
                const Vector3 centre = obj->PositionModelToWorld(-obj->GetShape()->BoundingCenter());
                if (centre.DistanceXZ2(around) > Square(radius + obj->CollisionSize()))
                {
                    continue;
                }
                const Vector3 away = Flat(centre - eye);
                consider(centre + away * (obj->CollisionSize() + 0.8f));
            }
        }
    }
    // and folds in the ground
    for (float r : {5.0f, 10.0f, 16.0f})
    {
        if (r > radius)
        {
            break;
        }
        for (int a = 0; a < 8; a++)
        {
            const float ang = a * (H_PI / 4);
            consider(around + Vector3(sin(ang) * r, 0, cos(ang) * r));
        }
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.guess < b.guess; });

    float bestScore = 1e10f;
    int looked = 0;
    for (const Candidate& c : candidates)
    {
        if (c.guess >= bestScore || looked >= 24)
        {
            break; // sorted by the best each could be: nothing later can win
        }
        const bool here = c.pos.DistanceXZ2(from) < Square(Arrived);
        if (!here && (!unit->CheckEmpty(c.pos) || Taken(unit, c.pos)))
        {
            continue;
        }
        looked++;
        const Cover level = CoverAt(c.pos, eye, self);
        const float score = CoverScore(level, c.pos.DistanceXZ(from), fromThreat - c.pos.DistanceXZ(eye));
        if (score >= 0 && score < bestScore)
        {
            bestScore = score;
            best = c.pos;
            bestLevel = level;
        }
    }
    return bestScore < 1e9f;
}

void SetCovering(AIUnit* unit, UnitState& st, bool on)
{
    if (on)
    {
        unit->SetCoveringFireTolerance(ReturnFireTolerance(st.threatRange));
        if (!unit->IsCoveringFire())
        {
            unit->SetCoveringFire(true);
            st.coveringSet = true;
        }
    }
    else if (st.coveringSet)
    {
        unit->SetCoveringFire(false);
        unit->SetCoveringFireTolerance(AIUnit::CoveringFireDefaultTolerance);
        st.coveringSet = false;
    }
}

void EnterPhase(AIUnit* unit, UnitState& st, Phase phase, float now)
{
    const float supp = Suppression(st.stress, now);
    st.reaction.phase = phase;
    switch (phase)
    {
        case Phase::Calm:
            st.hasCover = false;
            SetCovering(unit, st, false);
            break;
        case Phase::ToCover:
            LOG_INFO(AI, "UnderFire: {} to cover {:.0f} m away ({}), suppression {:.2f}",
                     (const char*)unit->GetDebugName(), unit->Position().DistanceXZ(st.cover),
                     st.coverLevel == Cover::Kneel ? "kneeling" : "lying", supp);
            st.reaction.phaseUntil = now + CoverTimeout;
            SetCovering(unit, st, false); // running, not shooting at guesses
            break;
        case Phase::Down:
            st.reaction.phaseUntil = now + DownTime(supp, GRandGen.RandomValue());
            SetCovering(unit, st, false); // ducked: nothing to shoot at
            break;
        case Phase::Up:
            st.reaction.phaseUntil = now + UpTime(supp, GRandGen.RandomValue());
            // fire back at the guess, unless told to hold fire or it is too far
            SetCovering(unit, st, !unit->IsHoldingFire() && st.threatRange < ReturnFireRange);
            break;
    }
}

void Reset(AIUnit* unit, UnitState& st)
{
    if (st.reaction.phase != Phase::Calm || st.role != RetreatRole::None)
    {
        st.role = RetreatRole::None;
        EnterPhase(unit, st, Phase::Calm, Now());
    }
}

// A thrown smoke grenade he carries, or -1.
int SmokeSlot(EntityAI* veh)
{
    for (int i = 0; i < veh->NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = veh->GetMagazineSlot(i);
        const Magazine* mag = slot._magazine;
        const WeaponModeType* mode = veh->GetWeaponMode(i);
        if (mag && mag->_ammo > 0 && mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotSmoke &&
            mag->_type->_initSpeed < 30)
        {
            return i;
        }
    }
    return -1;
}

// His attention drawn the way fire comes from: his own suppression that way,
// or (NearbyAttention of it) the most suppressed man of his group near him,
// his way.
void UpdateAttention(AIUnit* unit, UnitState& st, float now)
{
    float best = ThreatFresh(st, now) ? Suppression(st.stress, now) : 0.0f;
    Vector3 at = st.threat;
    AIGroup* group = unit->GetGroup();
    const Vector3 pos = unit->Position();
    for (int i = 1; group && i <= MAX_UNITS_PER_GROUP; i++)
    {
        const AIUnit* other = group->UnitWithID(i);
        if (!other || other == unit || other->GetLifeState() != AIUnit::LSAlive ||
            other->Position().DistanceXZ2(pos) > Square(NearbyRadius))
        {
            continue;
        }
        const UnitState& os = other->UnderFireState();
        const float s = ThreatFresh(os, now) ? Suppression(os.stress, now) * NearbyAttention : 0.0f;
        if (s > best)
        {
            best = s;
            at = os.threat;
        }
    }
    st.attention = best;
    st.attentionAt = at;
}
} // namespace

bool CarriesSmoke(const AIUnit* unit)
{
    return unit && unit->GetVehicle() && SmokeSlot(unit->GetVehicle()) >= 0;
}

bool ThrowSmoke(AIUnit* unit)
{
    EntityAI* veh = unit ? unit->GetVehicle() : nullptr;
    const int slot = veh ? SmokeSlot(veh) : -1;
    if (slot < 0)
    {
        return false;
    }
    LOG_INFO(AI, "UnderFire: {} throws smoke", (const char*)unit->GetDebugName());
    veh->ForceFire(slot);
    return true;
}

std::vector<AIUnit*> SmokeThrowers(const std::vector<AIUnit*>& men, Vector3Par enemy)
{
    std::vector<AIUnit*> carrying;
    for (AIUnit* u : men)
    {
        if (CarriesSmoke(u))
        {
            carrying.push_back(u);
        }
    }
    std::sort(carrying.begin(), carrying.end(),
              [&](AIUnit* a, AIUnit* b) { return a->Position().Distance2(enemy) < b->Position().Distance2(enemy); });
    carrying.resize(std::min(carrying.size(), size_t(SmokeThrowerCount(int(men.size())))));
    return carrying;
}

bool NearMiss(AIUnit* unit, EntityAI* shooter, Vector3Par pass, Vector3Par flight, float passDistance, float caliber)
{
    AIGroup* group = unit ? unit->GetGroup() : nullptr;
    if (!group || unit->GetLifeState() != AIUnit::LSAlive)
    {
        return false;
    }
    // every soldier's suppression is noted, the player's and his squad's too
    // (SuppressionOf: the enemy can tell how far it has won the firefight);
    // the reactions below are the AI's alone
    UnitState& st = unit->UnderFireState();
    const float now = Now();
    AddStress(st.stress, NearMissAmount(passDistance, unit->GetAbility()) * caliber, now, true);
    const bool reacts = Eligible(unit);

    AICenter* center = group->GetCenter();
    if (!shooter || !center || !center->IsEnemy(shooter->GetTargetSide()))
    {
        return reacts;
    }

    // where he thinks it came from
    const float range = shooter->Position().Distance(pass);
    const Vec e = EstimateOrigin(ToVec(pass), ToVec(flight), range, unit->GetAbility(), GRandGen.RandomValue(),
                                 GRandGen.RandomValue(), GRandGen.RandomValue());
    Vector3 estimate = OnGround(Vector3(e.x, e.y, e.z), ShooterEyeHeight);
    if (ThreatFresh(st, now) && now - st.threatTime < 5 && st.threat.DistanceXZ2(estimate) < Square(range * 0.5f))
    {
        estimate = OnGround((st.threat + estimate) * 0.5f, ShooterEyeHeight); // several rounds: a better idea
    }
    st.threat = estimate;
    st.threatTime = now;
    st.threatRange = range;
    if (!reacts)
    {
        return false; // (the player's squad: the stock reveal)
    }

    // the group knows of the shooter, as far off as the guess is, and that
    // he is the enemy (he is shooting at them): fired back at, seen or not
    Target* target = group->AddTarget(shooter, 0.3f, 1.5f, 0.5f, &estimate);
    if (target)
    {
        const Vector3 error = estimate - target->ExactAimingPosition();
        if (Glob.time - target->lastSeen > 2 || target->posError.SquareSize() > error.SquareSize())
        {
            target->position = estimate;
            target->posError = error;
            target->lastSeen = Glob.time;
        }
    }
    return true;
}

void Think(AIUnit* unit)
{
    if (!unit)
    {
        return;
    }
    UnitState& st = unit->UnderFireState();
    const float now = Now();
    if (!Eligible(unit))
    {
        Reset(unit, st);
        // (the player's soldiers: their eyes drawn to the fire all the same)
        if (now >= st.nextThink && !unit->IsAnyPlayer())
        {
            st.nextThink = now + ThinkEvery;
            UpdateAttention(unit, st, now);
        }
        return;
    }
    if (now < st.nextThink)
    {
        return;
    }
    st.nextThink = now + ThinkEvery;
    UpdateAttention(unit, st, now);

    // a retreat whose group stopped thinking (its leader died, it fled)
    const GroupState& gs = unit->GetGroup()->UnderFireState();
    if (st.role != RetreatRole::None && (!gs.retreating || now - gs.nextThink > 3))
    {
        st.role = RetreatRole::None;
    }

    const float supp = Suppression(st.stress, now);
    const float sinceNearMiss = now - st.stress.lastNearMiss;
    const Vector3 pos = unit->Position();

    if (st.role == RetreatRole::Move)
    {
        // the group runs this; he fires on the move as the engine would
        return;
    }

    // not ducked or running for cover: fire back at where fire comes from,
    // the shooter seen or not (as near as the guess goes); and alert, keep up
    // fire on enemy lately seen where they went to ground (suppressing them)
    if (st.reaction.phase == Phase::Calm)
    {
        const bool shotAt = ThreatFresh(st, now) && st.threatRange < ReturnFireRange;
        if ((IsAlert(unit) || shotAt) && !unit->IsHoldingFire())
        {
            unit->SetCoveringFireTolerance(shotAt ? std::max(AIUnit::CoveringFireDefaultTolerance,
                                                             ReturnFireTolerance(st.threatRange))
                                                  : AIUnit::CoveringFireDefaultTolerance);
            if (!unit->IsCoveringFire())
            {
                unit->SetCoveringFire(true);
                st.coveringSet = true;
            }
        }
        else
        {
            SetCovering(unit, st, false);
        }
    }

    bool arrived = st.hasCover && pos.DistanceXZ2(st.cover) < Square(Arrived);
    bool found = false;
    if (st.reaction.phase == Phase::Calm && supp >= ReactAt && ThreatFresh(st, now) && now - st.coverSearched > 2.0f)
    {
        Vector3 cover;
        Cover level = Cover::None;
        found = FindCover(unit, pos, CoverSearchRadius, st.threat, cover, level);
        st.coverSearched = now;
        if (found)
        {
            st.cover = cover;
            st.coverLevel = level;
            st.hasCover = true;
            arrived = pos.DistanceXZ2(cover) < Square(Arrived);
        }
        else if (supp >= HoldInOpenAt)
        {
            st.cover = pos; // nowhere better: get down where he is and fight from there
            st.coverLevel = Cover::None;
            st.hasCover = true;
            arrived = true;
        }
        else
        {
            return; // light fire and no cover near: carry on, firing back on the move
        }
    }
    else if ((st.reaction.phase == Phase::Down || st.reaction.phase == Phase::Up) && ThreatFresh(st, now) &&
             now - st.coverSearched > CoverRecheck)
    {
        // the fire comes from somewhere else now: is he still covered?
        st.coverSearched = now;
        const Cover level = CoverAt(st.cover, st.threat, unit->GetVehicle());
        if (level == Cover::None || level < st.coverLevel)
        {
            Vector3 cover;
            Cover better = Cover::None;
            if (FindCover(unit, pos, CoverSearchRadius, st.threat, cover, better) && better > level)
            {
                st.cover = cover;
                st.coverLevel = better;
                EnterPhase(unit, st, Phase::ToCover, now);
                return;
            }
        }
        st.coverLevel = level;
    }

    const Phase next = NextPhase(st.reaction, supp, sinceNearMiss, now, arrived, found && !arrived);
    if (next != st.reaction.phase)
    {
        if (st.role == RetreatRole::Cover && next == Phase::Calm)
        {
            EnterPhase(unit, st, Phase::Up, now); // the covering half keeps covering
        }
        else
        {
            EnterPhase(unit, st, next, now);
        }
    }
}

bool Steer(AIUnit* unit, Vector3& pos, Vector3& watch, float& precision)
{
    if (!unit)
    {
        return false;
    }
    const UnitState& st = unit->UnderFireState();
    precision = 1.5f;
    watch = st.threat;
    if (st.role == RetreatRole::Move)
    {
        const GroupState& gs = unit->GetGroup()->UnderFireState();
        // waiting for the smoke (the thrower turns to throw it)
        pos = Now() < gs.runAt ? unit->Position() : st.retreatPoint;
        return true;
    }
    if (st.role == RetreatRole::Cover)
    {
        pos = st.hasCover ? st.cover : st.retreatPoint;
        return true;
    }
    if (st.reaction.phase != Phase::Calm && st.hasCover)
    {
        pos = st.cover;
        return true;
    }
    return false;
}

float AimSpreadOf(const AIUnit* unit)
{
    if (!Eligible(unit))
    {
        return 1.0f;
    }
    return AimSpread(Suppression(unit->UnderFireState().stress, Now()), unit->GetAbility());
}

bool IsAlert(const AIUnit* unit)
{
    return Eligible(unit) && unit->GetCombatMode() == CMCombat && !unit->IsHoldingFire();
}

float SuppressionOf(const EntityAI* soldier)
{
    const Person* person = dyn_cast<const Person>(soldier);
    const AIUnit* unit = person ? person->Brain() : nullptr;
    return unit ? Suppression(unit->UnderFireState().stress, Now()) : 0.0f;
}

float AttentionCoef(const AIUnit* unit, Vector3Par target)
{
    const UnitState* st = unit ? &unit->UnderFireState() : nullptr;
    if (!st || st->attention < 0.02f)
    {
        return 1.0f;
    }
    const Vector3 pos = unit->Position();
    const Vector3 toTarget = Flat(target - pos);
    const Vector3 toFire = Flat(st->attentionAt - pos);
    if (toTarget.SquareSize() < 1e-4f || toFire.SquareSize() < 1e-4f)
    {
        return 1.0f;
    }
    return AttentionFactor(st->attention, toTarget.CosAngle(toFire));
}

Stance WantedStance(const AIUnit* unit)
{
    if (!unit)
    {
        return Stance::Auto;
    }
    const UnitState& st = unit->UnderFireState();
    if (st.role == RetreatRole::Move)
    {
        const GroupState& gs = unit->GetGroup()->UnderFireState();
        return Now() < gs.runAt && !st.throwsSmoke ? Stance::Kneel : Stance::Up;
    }
    switch (st.reaction.phase)
    {
        case Phase::Calm:
            return Stance::Auto;
        case Phase::ToCover:
            return Stance::Up; // run for it
        case Phase::Down:
            return DownStance(st.coverLevel);
        case Phase::Up:
            return UpStance(st.coverLevel);
    }
    return Stance::Auto;
}

namespace
{
std::vector<AIUnit*> Men(AIGroup* group)
{
    std::vector<AIUnit*> men;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        AIUnit* unit = group->UnitWithID(i + 1);
        if (Eligible(unit))
        {
            men.push_back(unit);
        }
    }
    return men;
}

// Where the group thinks the enemy is: the men's guesses, else the nearest
// enemy it knows of.
bool GroupThreat(AIGroup* group, const std::vector<AIUnit*>& men, float now, Vector3& threat)
{
    Vector3 sum = VZero;
    int n = 0;
    for (AIUnit* unit : men)
    {
        const UnitState& st = unit->UnderFireState();
        if (now - st.threatTime < 15)
        {
            sum += st.threat;
            n++;
        }
    }
    if (n > 0)
    {
        threat = sum / n;
        return true;
    }
    AICenter* center = group->GetCenter();
    const AIUnit* leader = group->Leader();
    if (!center || !leader)
    {
        return false;
    }
    float best = 1e10f;
    const TargetList& targets = group->GetTargetList();
    for (int i = 0; i < targets.Size(); i++)
    {
        const Target* t = targets[i];
        if (!t || !t->idExact || t->destroyed || !t->IsKnown() || !center->IsEnemy(t->side) ||
            Glob.time - t->lastSeen > 30)
        {
            continue;
        }
        const float d2 = t->AimingPosition().Distance2(leader->Position());
        if (d2 < best)
        {
            best = d2;
            threat = OnGround(t->AimingPosition(), ShooterEyeHeight);
        }
    }
    return best < 1e9f;
}

Vector3 Centre(const std::vector<AIUnit*>& list)
{
    Vector3 sum = VZero;
    for (AIUnit* u : list)
    {
        sum += u->Position();
    }
    return list.empty() ? sum : sum / float(list.size());
}

void StartLeg(AIGroup* group, GroupState& gs, const std::vector<AIUnit*>& men, float now)
{
    std::vector<AIUnit*> moving, covering;
    for (AIUnit* u : men)
    {
        // halves by the men's numbers, so they stay the same as men fall
        ((u->ID() % 2) == gs.movingHalf ? moving : covering).push_back(u);
    }
    if (moving.empty())
    {
        std::swap(moving, covering);
    }
    const Vector3 coverCentre = covering.empty() ? Centre(moving) : Centre(covering);

    gs.legStart = now;
    gs.runAt = now;

    // half the moving men (the one, if he is alone), those nearest the enemy
    // with smoke grenades, throw them first
    std::vector<AIUnit*> throwers = SmokeThrowers(moving, gs.threat);
    for (AIUnit* u : moving)
    {
        UnitState& st = u->UnderFireState();
        const Vector3 at = u->Position();
        // back past the covering half
        const float behind = std::max(0.0f, (coverCentre - at).DotProduct(gs.away));
        Vector3 dest = OnGround(at + gs.away * (behind + RetreatLeg));
        Vector3 cover;
        Cover level = Cover::None;
        if (FindCover(u, dest, 10.0f, gs.threat, cover, level))
        {
            dest = cover;
        }
        else
        {
            u->FindNearestEmpty(dest);
        }
        st.role = RetreatRole::Move;
        st.retreatPoint = dest;
        st.cover = dest;
        st.coverLevel = level;
        st.hasCover = false; // not until he gets there
        st.throwsSmoke = std::find(throwers.begin(), throwers.end(), u) != throwers.end();
        st.smokeThrown = false;
        SetCovering(u, st, false);
    }
    if (!throwers.empty())
    {
        gs.runAt = now + 1.0f + SmokeBloom; // turn, throw, let it bloom
    }

    for (AIUnit* u : covering)
    {
        UnitState& st = u->UnderFireState();
        st.role = RetreatRole::Cover;
        st.throwsSmoke = false;
        if (!st.hasCover)
        {
            st.cover = u->Position();
            st.coverLevel = CoverAt(st.cover, gs.threat, u->GetVehicle());
            st.hasCover = true;
        }
        st.retreatPoint = st.cover;
        if (st.threatTime < now - ThreatMemory)
        {
            st.threat = gs.threat; // fire where the group thinks they are
            st.threatTime = now;
            st.threatRange = st.cover.Distance(gs.threat);
        }
        EnterPhase(u, st, Phase::Up, now);
    }
}

void EndRetreat(GroupState& gs, const std::vector<AIUnit*>& men, float now)
{
    LOG_INFO(AI, "UnderFire: fell back {} bounds, holding", gs.leg);
    gs.retreating = false;
    gs.cooldownUntil = now + RetreatCooldown;
    for (AIUnit* u : men)
    {
        UnitState& st = u->UnderFireState();
        if (st.role == RetreatRole::Move)
        {
            st.cover = st.retreatPoint;
            st.hasCover = true;
        }
        st.role = RetreatRole::None;
        st.throwsSmoke = false;
        // hold the new line for a while, then carry on as usual
        EnterPhase(u, st, Phase::Down, now);
    }
}
} // namespace

bool GroupThink(AIGroup* group, bool wouldFlee)
{
    if (!group || group->IsAnyPlayerGroup())
    {
        return false;
    }
    GroupState& gs = group->UnderFireState();
    const float now = Now();
    if (now < gs.nextThink)
    {
        return gs.retreating || now < gs.cooldownUntil;
    }
    gs.nextThink = now + GroupThinkEvery;

    const std::vector<AIUnit*> men = Men(group);
    gs.maxMen = std::max(gs.maxMen, int(men.size()));

    if (!gs.retreating)
    {
        if (now < gs.cooldownUntil)
        {
            return true; // just fell back: hold, don't run
        }
        GroupPicture pic;
        pic.men = int(men.size());
        pic.lost = gs.maxMen - pic.men;
        pic.wouldFlee = wouldFlee;
        for (AIUnit* u : men)
        {
            if (Suppression(u->UnderFireState().stress, now) >= PinnedSuppression)
            {
                pic.pinned++;
            }
        }
        Vector3 threat;
        pic.hasThreat = GroupThreat(group, men, now, threat);
        if (!ShouldRetreat(pic))
        {
            return false;
        }
        LOG_INFO(AI, "UnderFire: {} falls back ({} men, {} pinned, {} lost{})", (const char*)group->GetDebugName(),
                 pic.men, pic.pinned, pic.lost, pic.wouldFlee ? ", would flee" : "");
        gs.retreating = true;
        gs.threat = threat;
        gs.away = Flat(Centre(men) - threat);
        gs.leg = 0;
        gs.movingHalf = 0;
        StartLeg(group, gs, men, now);
        return true;
    }

    if (men.size() < 2)
    {
        EndRetreat(gs, men, now);
        return true;
    }
    Vector3 threat;
    if (GroupThreat(group, men, now, threat))
    {
        gs.threat = threat;
    }

    // the smoke, once he has turned to face them
    bool allThere = true;
    float quiet = 1e10f;
    for (AIUnit* u : men)
    {
        UnitState& st = u->UnderFireState();
        quiet = std::min(quiet, now - st.stress.lastNearMiss);
        if (st.role != RetreatRole::Move)
        {
            continue;
        }
        if (st.throwsSmoke && !st.smokeThrown && now >= gs.legStart + 1.0f)
        {
            st.smokeThrown = true;
            ThrowSmoke(u);
        }
        if (u->Position().DistanceXZ2(st.retreatPoint) > Square(3.0f))
        {
            allThere = false;
        }
    }

    if ((allThere && now > gs.runAt) || now > gs.legStart + RetreatLegTimeout)
    {
        gs.leg++;
        if (gs.leg >= RetreatLegs || quiet > RetreatQuiet)
        {
            EndRetreat(gs, men, now);
            return true;
        }
        // the half that ran now covers from where it got to
        for (AIUnit* u : men)
        {
            UnitState& st = u->UnderFireState();
            if (st.role == RetreatRole::Move)
            {
                st.cover = st.retreatPoint;
                st.hasCover = true;
            }
        }
        gs.movingHalf ^= 1;
        StartLeg(group, gs, men, now);
    }
    return true;
}
} // namespace UnderFire
} // namespace Poseidon
