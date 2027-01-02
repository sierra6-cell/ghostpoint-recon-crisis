#include <Poseidon/AI/GhostReconVoice.hpp>
#include <Poseidon/AI/UnderFire.hpp>
#include <Poseidon/AI/SquadControl.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/VehicleAI.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Time/Time.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>
#include <Poseidon/Audio/SoundScene.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/World.hpp>
#include <Random/randomGen.hpp>
#include <map>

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

// (in a stock mission only in COMBAT: out of it its AI groups are the stock
// game's, Squad::StockAI; in it they suppress, return fire and take the fire
// to heart, but go nowhere their scripts did not send them: Steer, and the
// group's retreat and contact drill, stay off; the owner 12-06)
// An AI soldier on foot, alive, in an AI group: he reacts.
bool Eligible(const AIUnit* unit)
{
    if (Squad::StockSenses() && !(unit && unit->GetCombatMode() == CMCombat))
    {
        return false;
    }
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

int RecentShooters(const GroupState& gs, float now)
{
    int n = 0;
    for (int i = 0; i < 8; i++)
    {
        n += gs.shooters[i] && now - gs.shotAt[i] < ShooterMemory ? 1 : 0;
    }
    return n;
}

// `shooter` fired at the group now: noted (one entry each, the oldest given up)
void NoteShooter(GroupState& gs, const void* shooter, const void* shooterGroup, float now)
{
    int slot = 0;
    for (int i = 0; i < 8; i++)
    {
        if (gs.shooters[i] == shooter)
        {
            slot = i;
            break;
        }
        slot = !gs.shooters[slot] ? slot : !gs.shooters[i] || gs.shotAt[i] < gs.shotAt[slot] ? i : slot;
    }
    gs.shooters[slot] = shooter;
    gs.shooterGroups[slot] = shooterGroup;
    gs.shotAt[slot] = now;
}

bool InContact(const GroupState& gs, float now)
{
    for (int i = 0; i < 8; i++)
    {
        if (gs.shooters[i] && now - gs.shotAt[i] < ReturnFireMemory)
        {
            return true;
        }
    }
    return false;
}

bool FiredAtUs(const GroupState& gs, const void* target, const void* targetGroup, float now)
{
    for (int i = 0; i < 8 && target; i++)
    {
        if (gs.shooters[i] && now - gs.shotAt[i] < ReturnFireMemory &&
            (gs.shooters[i] == target || (targetGroup && gs.shooterGroups[i] == targetGroup)))
        {
            return true;
        }
    }
    return false;
}

void NoteHit(AIGroup* group, EntityAI* shooter)
{
    if (group && shooter)
    {
        NoteShooter(group->UnderFireState(), shooter, shooter->GetGroup(), Now());
    }
}

void Shake(AIUnit* unit, float level)
{
    if (!unit || unit->GetLifeState() != AIUnit::LSAlive)
    {
        return;
    }
    Stress& s = unit->UnderFireState().stress;
    const float now = Now(), before = Suppression(s, now);
    if (before < level)
    {
        AddStress(s, level - before, now, true);
    }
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
    const float before = Suppression(st.stress, now);
    AddStress(st.stress, NearMissAmount(passDistance, unit->GetAbility()) * caliber, now, true);
    const bool reacts = Eligible(unit);
    // he calls it (his squad's AI and the player's alike; never the player):
    // taking fire, then pinned
    {
        const float after = Suppression(st.stress, now);
        const Vector3 head = unit->Position() + VUp * 1.6f;
        if (before < PinnedSuppression && after >= PinnedSuppression)
        {
            GhostReconVoice::Say(unit, head, GhostReconVoice::Bark::Pinned);
        }
        else if (before < ReactAt * 2 && after >= ReactAt * 2)
        {
            GhostReconVoice::Say(unit, head, GhostReconVoice::Bark::UnderFire);
        }
    }

    AICenter* center = group->GetCenter();
    if (!shooter || !center || !center->IsEnemy(shooter->GetTargetSide()))
    {
        return reacts;
    }
    NoteShooter(group->UnderFireState(), shooter, shooter->GetGroup(), now);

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


namespace
{
std::vector<AIUnit*> Men(AIGroup* group);
} // namespace

void ArtilleryBlast(Vector3Par pos, float radius)
{
    if (!GWorld)
    {
        return;
    }
    // (within about eight times the blast's lethal radius: 40 m for a mortar
    // bomb, more for a heavy shell; the nearer, the harder it hits him)
    const float reach = std::clamp(radius * 8.0f, 35.0f, 90.0f);
    const float now = Now();
    for (AICenter* center : {GWorld->GetWestCenter(), GWorld->GetEastCenter(), GWorld->GetGuerrilaCenter()})
    {
        if (!center)
        {
            continue;
        }
        for (int g = 0; g < center->NGroups(); g++)
        {
            AIGroup* group = center->GetGroup(g);
            if (!group)
            {
                continue;
            }
            for (AIUnit* unit : Men(group))
            {
                const Vector3 at = unit->Position();
                const float d = at.DistanceXZ(pos);
                if (d > reach)
                {
                    continue;
                }
                UnitState& st = unit->UnderFireState();
                const float near = 1.0f - d / reach;
                AddStress(st.stress, 0.5f + 0.8f * near, now, true);
                if (now < st.scatterUntil && GRandGen.RandomValue() < 0.6f)
                {
                    continue; // running already: most keep on as they were going
                }
                // away from the burst (anywhere, at the burst itself), wildly
                Vector3 away = Flat(at - pos);
                if (away.SquareSize() < 0.25f)
                {
                    const float a = GRandGen.RandomValue() * 6.2831853f;
                    away = Vector3(std::sin(a), 0, std::cos(a));
                }
                away.Normalize();
                const float turn = (GRandGen.RandomValue() - 0.5f) * 1.4f;
                const Vector3 dir(away.X() * std::cos(turn) + away.Z() * std::sin(turn), 0,
                                  away.Z() * std::cos(turn) - away.X() * std::sin(turn));
                const float run = 20.0f + GRandGen.RandomValue() * 30.0f;
                Vector3 to = OnGround(at + dir * run);
                // cover near where he runs to, against the next burst (from above,
                // as near as any: the burst's point for the threat)
                Vector3 cover;
                Cover level = Cover::None;
                if (FindCover(unit, to, 15.0f, OnGround(pos, 1.5f), cover, level))
                {
                    to = cover;
                }
                st.scatterTo = to;
                st.scatterUntil = now + 4.0f + run / 4.0f;
                EnterPhase(unit, st, Phase::Calm, now);
                // (the burst his threat, to take cover from; nothing there to
                // fire back at: as far as never to)
                st.threat = OnGround(pos, 1.5f);
                st.threatTime = now;
                st.threatRange = 1e4f;
                if (d < reach * 0.6f)
                {
                    GhostReconVoice::Say(unit, at + VUp * 1.6f, GhostReconVoice::Bark::UnderFire);
                }
            }
        }
    }
}

namespace
{
// A stock mission's AI soldier (Squad::StockAI): the stock game's own, but in
// COMBAT and free to fire he keeps up fire on enemy lately seen where they
// went to ground (covering fire: suppressing them), as ours do (the owner 12-06).
void StockThink(AIUnit* unit, UnitState& st)
{
    const float now = Now();
    if (now < st.nextThink)
    {
        return;
    }
    st.nextThink = now + ThinkEvery;
    st.attention = 0;
    const EntityAI* veh = unit->GetVehicle();
    const bool on = unit->GetLifeState() == AIUnit::LSAlive && unit->IsFreeSoldier() && veh &&
                    !veh->IsDammageDestroyed() && veh->IsLocal() && unit->GetCombatMode() == CMCombat &&
                    !unit->IsHoldingFire();
    if (on)
    {
        unit->SetCoveringFireTolerance(AIUnit::CoveringFireDefaultTolerance);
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

// A stock mission's flares: at night an AI group in COMBAT with a grenadier
// free to fire puts one up over enemy it knows of near him (made out in the
// last StockFlareSeen s), StockFlareEvery s apart, StockFlaresMax a group.
constexpr float StockFlareRange = 350;  // m from the grenadier
constexpr float StockFlareHeight = 200; // m it bursts at
constexpr float StockFlareEvery = 60;   // s (one burns about half a minute)
constexpr float StockFlareSeen = 15;    // s
constexpr int StockFlaresMax = 4;

bool HasGrenadeLauncher(const EntityAI* ai)
{
    for (int i = 0; ai && i < ai->NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = ai->GetMagazineSlot(i);
        const WeaponModeType* mode = ai->GetWeaponMode(i);
        if (slot._magazine && mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotShell &&
            slot._magazine->_type->_initSpeed >= 30)
        {
            return true;
        }
    }
    return false;
}

void PutUpFlare(EntityAI* owner, Vector3Par from, Vector3Par over)
{
    Ref<MagazineType> flare = MagazineTypes.New("Flare");
    const AmmoType* ammo = flare && flare->_modes.Size() > 0 ? flare->_modes[0]->_ammo.GetRef() : nullptr;
    if (!ammo)
    {
        return;
    }
    const float up = std::sqrt(2 * 9.8f * StockFlareHeight), rise = up / 9.8f;
    const Vector3 speed((over.X() - from.X()) / rise, up, (over.Z() - from.Z()) / rise);
    const Vector3 dir = speed.Normalized();
    Entity* shot = NewShot(owner, ammo, nullptr);
    shot->SetOrient(dir, std::fabs(dir.Y()) > 0.95f ? VForward : VUp);
    shot->SetSpeed(speed);
    shot->SetPosition(from);
    GLOB_WORLD->AddFastVehicle(shot);
    if (GSoundScene)
    {
        GSoundScene->OpenAndPlayOnce("weapons\\M16GrenadeLaunch", from, VZero, 0.1f, 1.0f);
    }
}

// A stock mission's smoke: an AI group in COMBAT whose men are pinned by fire
// (one of them at PinnedSuppression, someone firing on it lately) has its
// smoke throwers pop a screen, StockSmokeEvery s apart, StockSmokesMax times.
constexpr float StockSmokeEvery = 90; // s
constexpr int StockSmokesMax = 3;

void StockSmoke(AIGroup* group, GroupState& gs, float now)
{
    if (now < gs.smokeNext || gs.smokes >= StockSmokesMax || RecentShooters(gs, now) == 0)
    {
        return;
    }
    const std::vector<AIUnit*> men = Men(group); // (in COMBAT: Eligible)
    const AIUnit* pinned = nullptr;
    for (const AIUnit* u : men)
    {
        if (Suppression(u->UnderFireState().stress, now) >= PinnedSuppression && ThreatFresh(u->UnderFireState(), now))
        {
            pinned = u;
        }
    }
    if (!pinned)
    {
        return;
    }
    int thrown = 0;
    for (AIUnit* u : SmokeThrowers(men, pinned->UnderFireState().threat))
    {
        thrown += ThrowSmoke(u) ? 1 : 0;
    }
    if (thrown > 0)
    {
        gs.smokes++;
        gs.smokeNext = now + StockSmokeEvery;
        LOG_INFO(AI, "UnderFire: a stock mission's group pinned down pops smoke ({} of {})", gs.smokes, StockSmokesMax);
    }
}

void StockGroupThink(AIGroup* group)
{
    GroupState& gs = group->UnderFireState();
    const float now = Now();
    if (now < gs.nextThink)
    {
        return;
    }
    gs.nextThink = now + 2.0f;
    StockSmoke(group, gs, now);
    if (now < gs.flareNext || gs.flares >= StockFlaresMax || !GScene || !GScene->MainLight() ||
        GScene->MainLight()->NightEffect() < 0.5f)
    {
        return;
    }
    AICenter* center = group->GetCenter();
    const TargetList& list = group->GetTargetList();
    if (!center)
    {
        return;
    }
    for (int u = 0; u < MAX_UNITS_PER_GROUP; u++)
    {
        AIUnit* unit = group->UnitWithID(u + 1);
        EntityAI* man = unit ? unit->GetVehicle() : nullptr;
        if (!unit || !man || unit->GetLifeState() != AIUnit::LSAlive || !unit->IsFreeSoldier() || !man->IsLocal() ||
            unit->GetCombatMode() != CMCombat || unit->IsHoldingFire() || !HasGrenadeLauncher(man))
        {
            continue;
        }
        for (int i = 0; i < list.Size(); i++)
        {
            const Target* t = list[i];
            EntityAI* contact = t ? t->idExact.GetLink() : nullptr;
            if (contact && t->IsKnown() && !t->destroyed && Glob.time - t->lastSeen < StockFlareSeen &&
                center->IsEnemy(contact->GetTargetSide()) && man->Position().Distance(t->position) < StockFlareRange)
            {
                PutUpFlare(man, man->Position() + VUp * 1.6f, t->position);
                gs.flares++;
                gs.flareNext = now + StockFlareEvery;
                LOG_INFO(AI, "UnderFire: a stock mission's grenadier puts up a flare ({} of {} for his group)", gs.flares,
                         StockFlaresMax);
                return;
            }
        }
    }
}
} // namespace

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
        if (Squad::StockAI(unit))
        {
            StockThink(unit, st);
            return;
        }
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

    // scattering from shellfire: running till he gets there (or gives up),
    // then flat on the ground there
    if (st.scatterUntil > -1e8f)
    {
        if (now < st.scatterUntil && pos.DistanceXZ2(st.scatterTo) > Square(Arrived))
        {
            return;
        }
        st.scatterUntil = -1e9f;
        st.cover = pos;
        st.coverLevel = Cover::None;
        st.hasCover = true;
        EnterPhase(unit, st, Phase::Down, now);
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
    if (Squad::StockSenses())
    {
        return false; // (a stock mission's soldiers go where its scripts send them; the owner 12-05)
    }
    if (!unit)
    {
        return false;
    }
    const UnitState& st = unit->UnderFireState();
    precision = 1.5f;
    watch = st.threat;
    // scattering from shellfire: flat out away from it
    if (Now() < st.scatterUntil)
    {
        pos = st.scatterTo;
        watch = st.scatterTo + (st.scatterTo - unit->Position());
        precision = 2.0f;
        return true;
    }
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
        // laying down fire on the enemy while the others go back: bursts at
        // where the group thinks they are (a peel's man as fast as he can)
        const GroupState& gs = unit->GetGroup()->UnderFireState();
        Man* man = dyn_cast<Man>(unit->GetPerson());
        if (man && gs.retreating && !unit->IsHoldingFire())
        {
            UnitState& fire = unit->UnderFireState();
            const float now = Now();
            const bool peel = gs.mode == RetreatMode::Peel;
            if (now >= fire.nextBurst)
            {
                fire.burstUntil = now + (peel ? 3.0f : 1.5f + GRandGen.RandomValue());
                fire.nextBurst = fire.burstUntil + (peel ? 0.5f : 1.0f + GRandGen.RandomValue());
            }
            const Vector3 at = gs.threat + VUp * 0.5f;
            man->SetAreaFire(at, now + 0.5f);
            const int slot = man->PrimaryFireSlot();
            if (now < fire.burstUntil && slot >= 0)
            {
                man->ForceFire(slot);
            }
        }
        return true;
    }
    const GroupState& drill = unit->GetGroup()->UnderFireState();
    if (st.drillFire || st.drillMove || st.drillHold)
    {
        watch = drill.drillEnemy;
        if (st.drillFire && !unit->IsHoldingFire())
        {
            if (Man* man = dyn_cast<Man>(unit->GetPerson()))
            {
                UnitState& fire = unit->UnderFireState();
                const float now = Now();
                if (now >= fire.nextBurst)
                {
                    fire.burstUntil = now + 1.0f + GRandGen.RandomValue();
                    fire.nextBurst = fire.burstUntil + 1.5f + GRandGen.RandomValue() * 2;
                }
                man->SetAreaFire(drill.drillEnemy + VUp * 0.5f, now + 0.5f);
                const int slot = man->PrimaryFireSlot();
                if (now < fire.burstUntil && slot >= 0)
                {
                    man->ForceFire(slot);
                }
            }
        }
        if (st.drillHold)
        {
            // holding: looking round in turn, a quarter every few seconds
            const float turn = std::floor(Now() / 6.0f) * 1.5707963f + unit->ID();
            watch = st.drillPos + Vector3(std::sin(turn), 0, std::cos(turn)) * 50;
        }
        // pinned, he stays down where he is
        if (st.drillMove && Suppression(st.stress, Now()) < PinnedSuppression)
        {
            pos = st.drillPos;
            precision = 2.0f;
            return true;
        }
        if (st.drillHold)
        {
            pos = st.drillPos;
            return true;
        }
    }
    if (st.reaction.phase != Phase::Calm && st.hasCover)
    {
        pos = st.cover;
        return true;
    }
    return false;
}

bool Sprinting(const AIUnit* unit)
{
    if (!unit || !unit->GetGroup())
    {
        return false;
    }
    if (Now() < unit->UnderFireState().scatterUntil)
    {
        return true; // scattering from shellfire
    }
    const UnitState& st = unit->UnderFireState();
    const GroupState& gs = unit->GetGroup()->UnderFireState();
    // falling back, or bounding forward and rushing in (the drill's movers)
    return (st.role == RetreatRole::Move && gs.retreating && Now() >= gs.runAt) ||
           (st.drillMove && (gs.drill == Drill::Bound || gs.drill == Drill::Rush));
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
    if (Squad::StockAI(unit))
    {
        return 1.0f; // (a stock mission's AI: its eyes as they were)
    }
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
    if (!unit || Squad::StockAI(unit))
    {
        return Stance::Auto;
    }
    if (Now() < unit->UnderFireState().scatterUntil)
    {
        return Stance::Up; // running from shellfire
    }
    const UnitState& st = unit->UnderFireState();
    if (st.role == RetreatRole::Move)
    {
        const GroupState& gs = unit->GetGroup()->UnderFireState();
        return Now() < gs.runAt && !st.throwsSmoke ? Stance::Kneel : Stance::Up;
    }
    // holding after the drill: down, kneeling or lying by turns
    if (st.drillHold)
    {
        return unit->ID() % 2 ? Stance::Kneel : Stance::Prone;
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

// A man of a retreat sent back to `dest` (cover near it, if any), throwing
// his smoke first if `smoke`.
void SendBack(AIUnit* u, const GroupState& gs, Vector3 dest, bool smoke)
{
    UnitState& st = u->UnderFireState();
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
    st.throwsSmoke = smoke;
    st.smokeThrown = false;
    SetCovering(u, st, false);
}

// A man of a retreat staying to lay down fire on the enemy (Steer: bursts
// at where the group thinks they are) while the others go back.
void KeepCovering(AIUnit* u, const GroupState& gs, float now)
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
    st.nextBurst = now;
    EnterPhase(u, st, Phase::Up, now);
}

void StartLeg(AIGroup* group, GroupState& gs, const std::vector<AIUnit*>& men, float now)
{
    gs.legStart = now;
    gs.runAt = now;
    // the way back, sideways: men going back the same way keep apart
    const Vector3 side(gs.away.Z(), 0, -gs.away.X());

    if (gs.mode == RetreatMode::Panic)
    {
        // all at once: their smoke, then a sprint away together
        const std::vector<AIUnit*> throwers = SmokeThrowers(men, gs.threat);
        const Vector3 centre = Centre(men);
        for (size_t k = 0; k < men.size(); k++)
        {
            const float across = (float(k) - 0.5f * float(men.size() - 1)) * 5.0f;
            SendBack(men[k], gs, OnGround(centre + gs.away * PanicDistance + side * across),
                     std::find(throwers.begin(), throwers.end(), men[k]) != throwers.end());
        }
        if (!throwers.empty())
        {
            gs.runAt = now + 1.0f + SmokeBloom;
        }
        return;
    }

    if (gs.mode == RetreatMode::Peel)
    {
        // the man furthest back fires; the rest run past him, PeelGap behind
        // him, side by side
        AIUnit* anchor = nullptr;
        float back = -1e10f;
        for (AIUnit* u : men)
        {
            const float d = (u->Position() - gs.threat).DotProduct(gs.away);
            if (d > back)
            {
                back = d;
                anchor = u;
            }
        }
        gs.anchor = anchor ? anchor->ID() : -1;
        if (anchor)
        {
            KeepCovering(anchor, gs, now);
        }
        const Vector3 behind = anchor ? anchor->Position() + gs.away * PeelGap : Centre(men) + gs.away * PeelGap;
        int k = 0;
        const int runners = int(men.size()) - 1;
        for (AIUnit* u : men)
        {
            if (u == anchor)
            {
                continue;
            }
            const float across = (float(k++) - 0.5f * float(runners - 1)) * 4.0f;
            // (the first leg behind smoke, from the man nearest the enemy)
            const bool smoke = gs.leg == 0 && k == 1 && CarriesSmoke(u);
            SendBack(u, gs, OnGround(behind + side * across), smoke);
            if (smoke)
            {
                gs.runAt = now + 1.0f + SmokeBloom;
            }
        }
        return;
    }

    // bounding back in halves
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

    // half the moving men (the one, if he is alone), those nearest the enemy
    // with smoke grenades, throw them first
    std::vector<AIUnit*> throwers = SmokeThrowers(moving, gs.threat);
    for (AIUnit* u : moving)
    {
        const Vector3 at = u->Position();
        // back past the covering half
        const float behind = std::max(0.0f, (coverCentre - at).DotProduct(gs.away));
        SendBack(u, gs, OnGround(at + gs.away * (behind + RetreatLeg)),
                 std::find(throwers.begin(), throwers.end(), u) != throwers.end());
    }
    if (!throwers.empty())
    {
        gs.runAt = now + 1.0f + SmokeBloom; // turn, throw, let it bloom
    }
    for (AIUnit* u : covering)
    {
        KeepCovering(u, gs, now);
    }
}

// --- the contact drill -----------------------------------------------------

constexpr float DrillRange = 350.0f;     // m: an enemy made out this close starts it
constexpr float DrillSuppress = 8.0f;    // s of fire before deciding
constexpr float DrillSuppressOvermatch = 4.0f; // ... when far more of us than of those firing
constexpr float DrillOdds = 1.5f;        // men to the enemy's to close in
constexpr float DrillLeg = 25.0f;        // m a bound goes
constexpr float DrillCloseAt = 45.0f;    // m: grenades from here
constexpr float DrillSpacing = 7.0f;     // m between men abreast
constexpr float DrillSearchFor = 150.0f; // s
constexpr float DrillHoldFor = 240.0f;   // s

// The enemy the group knows of near it: how many, about where the nearest
// knot of them is, and how long since one was last seen.
int KnownEnemies(AIGroup* group, Vector3Par from, Vector3& at, float& lastSeen)
{
    AICenter* center = group->GetCenter();
    if (!center)
    {
        return 0;
    }
    const TargetList& targets = group->GetTargetList();
    float best = 1e10f;
    for (int i = 0; i < targets.Size(); i++)
    {
        const Target* t = targets[i];
        if (!t || !t->idExact || t->destroyed || !t->IsKnown() || !center->IsEnemy(t->side) ||
            Glob.time - t->lastSeen > 30)
        {
            continue;
        }
        const float d2 = t->AimingPosition().DistanceXZ2(from);
        if (d2 < best && d2 < Square(DrillRange))
        {
            best = d2;
            at = OnGround(t->AimingPosition(), 0);
        }
    }
    if (best >= 1e9f)
    {
        return 0;
    }
    int n = 0;
    lastSeen = 1e10f;
    for (int i = 0; i < targets.Size(); i++)
    {
        const Target* t = targets[i];
        if (t && t->idExact && !t->destroyed && t->IsKnown() && center->IsEnemy(t->side) &&
            Glob.time - t->lastSeen <= 30 && t->AimingPosition().DistanceXZ2(at) < Square(80.0f))
        {
            n++;
            lastSeen = std::min(lastSeen, float(Glob.time - t->lastSeen));
        }
    }
    return n;
}

// Something seen but not made out (no side known) near the group: where.
bool UnknownNear(AIGroup* group, Vector3Par from, Vector3& at)
{
    AICenter* center = group->GetCenter();
    if (!center)
    {
        return false;
    }
    const TargetList& targets = group->GetTargetList();
    for (int i = 0; i < targets.Size(); i++)
    {
        const Target* t = targets[i];
        if (t && t->idExact && !t->destroyed && Glob.time - t->lastSeen < 20 && t->FadingSideAccuracy() < 1.5f &&
            !center->IsFriendly(t->side) && t->AimingPosition().DistanceXZ2(from) < Square(250.0f))
        {
            at = OnGround(t->AimingPosition(), 0);
            return true;
        }
    }
    return false;
}

// An enemy's IR laser seen by one of `men` wearing his night vision goggles
// (the beam's first stretch in his sight, within EffectTuning::LaserSeenRange),
// or his light (Man::ShownLight; an infrared one only through goggles):
// about where it came from (off by up to LaserSeenGuess).
bool LaserSeen(AIGroup* group, const std::vector<AIUnit*>& men, Vector3& at)
{
    using namespace EffectTuning;
    AICenter* center = group->GetCenter();
    if (!center || GScene->MainLight()->NightEffect() < 0.3f)
    {
        return false;
    }
    for (AIUnit* u : men)
    {
        Man* watcher = dyn_cast<Man>(u->GetPerson());
        if (!watcher)
        {
            continue;
        }
        const bool goggles = watcher->IsNVWanted();
        const Vector3 eye = watcher->Position() + VUp * 1.6f;
        for (int i = 0; i < GWorld->NVehicles(); i++)
        {
            const Man* other = dyn_cast<Man>(GWorld->GetVehicle(i));
            if (!other || other == watcher || !center->IsEnemy(other->GetTargetSide()) ||
                other->Position().Distance2(eye) > Square(LaserSeenRange))
            {
                continue;
            }
            // his laser (through goggles), or his light (the owner 12-08): a white or
            // red one seen by anyone, an infrared one through goggles; each as
            // far as it shows
            Vector3 from, to;
            if (!(goggles && other->LaserBeam(from, to)))
            {
                Vector3 pos, dir;
                const Man::GearLight light = other->ShownLight(pos, dir);
                const float range = light == Man::GearLight::White ? FlashlightSeenRange
                                    : light == Man::GearLight::Red ? RedLightSeenRange
                                    : Man::Infrared(light) && goggles ? IRLightSeenRange
                                                                      : 0.0f;
                if (range <= 0 || other->Position().Distance2(eye) > Square(range))
                {
                    continue;
                }
                from = other->PositionModelToWorld(pos);
                to = from + other->DirectionModelToWorld(dir) * 16.0f;
            }
            // a point a few metres down the beam, in sight
            const Vector3 along = from + (to - from).Normalized() * std::min(8.0f, from.Distance(to) * 0.5f);
            if (GLandscape->Visible(eye, along, 0.1f, watcher, nullptr, ObjIntersectFire) < 0.5f)
            {
                continue;
            }
            const float a = GRandGen.RandomValue() * 6.2831853f, r = GRandGen.RandomValue() * LaserSeenGuess;
            at = OnGround(from + Vector3(std::sin(a) * r, 0, std::cos(a) * r), 0);
            return true;
        }
    }
    return false;
}

// The i-th of n men in a line abreast across `toward` (flat, unit) at `centre`.
Vector3 Abreast(Vector3Par centre, Vector3Par toward, int i, int n)
{
    const Vector3 across(toward.Z(), 0, -toward.X());
    return OnGround(centre + across * ((i - (n - 1) * 0.5f) * DrillSpacing), 0);
}

// A building, sandbags or other structure the enemy may be in or behind.
bool StructureNear(Vector3Par at)
{
    if (!GLandscape)
    {
        return false;
    }
    const float grid = LandGrid, radius = 12.0f;
    for (int cz = std::max(0, int((at.Z() - radius) / grid)); cz <= std::min(LandRange - 1, int((at.Z() + radius) / grid)); cz++)
    {
        for (int cx = std::max(0, int((at.X() - radius) / grid)); cx <= std::min(LandRange - 1, int((at.X() + radius) / grid)); cx++)
        {
            const ObjectList& list = GLandscape->GetObjects(cz, cx);
            for (int o = 0; o < list.Size(); o++)
            {
                const Object* obj = list[o];
                if (obj && obj->GetType() == Primary && obj->Position().DistanceXZ2(at) < Square(radius))
                {
                    return true;
                }
            }
        }
    }
    for (int i = 0; i < GWorld->NVehicles(); i++)
    {
        const Entity* veh = GWorld->GetVehicle(i);
        if (veh && veh->Position().DistanceXZ2(at) < Square(radius) &&
            !strnicmp(veh->GetNonAIType()->GetName(), "Fortress", 8))
        {
            return true;
        }
    }
    return false;
}

// His grenade, launcher round or rocket at `at`: true when he has one and uses it.
bool DrillThrow(AIUnit* u, Vector3Par at, bool structure)
{
    Man* man = dyn_cast<Man>(u->GetPerson());
    EntityAI* veh = u->GetVehicle();
    if (!man || !veh || u->IsHoldingFire())
    {
        return false;
    }
    const float range = u->Position().DistanceXZ(at);
    int pick = -1;
    for (int i = 0; i < veh->NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = veh->GetMagazineSlot(i);
        const Magazine* mag = slot._magazine;
        const WeaponModeType* mode = veh->GetWeaponMode(i);
        if (!mag || mag->_ammo <= 0 || !mode || !mode->_ammo)
        {
            continue;
        }
        const AmmoSimulation sim = mode->_ammo->_simulation;
        const float speed = mag->_type->_initSpeed;
        // a launcher's rocket: only at a structure
        if (structure && (sim == AmmoShotMissile) && slot._weapon && (slot._weapon->_weaponType & MaskSlotSecondary))
        {
            pick = i;
            break;
        }
        // the under-barrel launcher
        if (sim == AmmoShotShell && speed >= 30 && speed < 150 && range < 300)
        {
            pick = i;
        }
        // a hand grenade, close enough to throw
        if (pick < 0 && sim == AmmoShotShell && speed < 30 && range < 40)
        {
            pick = i;
        }
    }
    if (pick < 0)
    {
        return false;
    }
    man->SetAreaFire(at + VUp * 0.5f, Now() + 3.0f);
    veh->ForceFire(pick);
    LOG_INFO(AI, "UnderFire: {} {} at {:.0f} m", (const char*)u->GetDebugName(),
             structure ? "fires on the position" : "throws a grenade", range);
    return true;
}

// A grenadier suppressing: a round from his under-barrel launcher at `at`
// when it is in its range (LauncherSuppressMin to LauncherSuppressMax), one
// every LauncherSuppressEvery s or so (from where he is: he does not go
// forward for it).
constexpr float LauncherSuppressMin = 40, LauncherSuppressMax = 350, LauncherSuppressEvery = 8;
std::map<const AIUnit*, float> s_nextLauncher;

void DrillLauncher(AIUnit* u, Vector3Par at, float now)
{
    float& next = s_nextLauncher[u];
    if (now < next || u->IsHoldingFire())
    {
        return;
    }
    Man* man = dyn_cast<Man>(u->GetPerson());
    EntityAI* veh = u->GetVehicle();
    const float range = u->Position().DistanceXZ(at);
    if (!man || !veh || range < LauncherSuppressMin || range > LauncherSuppressMax)
    {
        return;
    }
    for (int i = 0; i < veh->NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = veh->GetMagazineSlot(i);
        const Magazine* mag = slot._magazine;
        const WeaponModeType* mode = veh->GetWeaponMode(i);
        if (!mag || mag->_ammo <= 0 || !mode || !mode->_ammo || mode->_ammo->_simulation != AmmoShotShell ||
            mag->_type->_initSpeed < 30 || mag->_type->_initSpeed >= 150 || !mode->_ammo->explosive)
        {
            continue;
        }
        man->SetAreaFire(at + VUp * 0.5f, now + 3.0f);
        veh->ForceFire(i);
        next = now + LauncherSuppressEvery + GRandGen.RandomValue() * 6;
        LOG_INFO(AI, "UnderFire: {} suppresses with his launcher at {:.0f} m", (const char*)u->GetDebugName(), range);
        return;
    }
    next = now + 30; // (none: looked at again later)
}

void ClearDrill(const std::vector<AIUnit*>& men)
{
    for (AIUnit* u : men)
    {
        UnitState& st = u->UnderFireState();
        st.drillMove = st.drillFire = st.drillHold = st.drillThrown = false;
    }
}

void EnterDrill(AIGroup* group, GroupState& gs, Drill phase, const std::vector<AIUnit*>& men, float now)
{
    static const char* const names[] = {"done", "suppresses", "bounds forward", "closes in", "rushes the position",
                                        "searches", "goes back", "holds"};
    LOG_INFO(AI, "UnderFire: {} {}", (const char*)group->GetDebugName(), names[int(phase)]);
    gs.drill = phase;
    gs.drillSince = now;
    gs.drillStep = 0;
    ClearDrill(men);
}

// Each think of a group not falling back: the contact drill.
void DrillThink(AIGroup* group, GroupState& gs, const std::vector<AIUnit*>& men, int pinned, float now)
{
    if (men.empty())
    {
        return;
    }
    const Vector3 centre = Centre(men);
    Vector3 enemy = gs.drillEnemy;
    float lastSeen = 1e10f;
    const int enemies = KnownEnemies(group, centre, enemy, lastSeen);
    Vector3 threat;
    const bool firedOn = GroupThreat(group, men, now, threat) && men.front()->UnderFireState().threatTime > now - 10;
    if (enemies > 0 && lastSeen < 10)
    {
        gs.drillSeen = now;
        gs.drillEnemy = enemy;
    }
    else if (firedOn)
    {
        gs.drillSeen = now;
        gs.drillEnemy = OnGround(threat, 0);
    }
    const bool contact = now - gs.drillSeen < 10;
    const float inPhase = now - gs.drillSince;
    const float toEnemy = centre.DistanceXZ(gs.drillEnemy);
    const Vector3 toward = Flat(gs.drillEnemy - centre);
    const int n = int(men.size());

    switch (gs.drill)
    {
        case Drill::None:
        case Drill::Hold:
            if (contact && toEnemy < DrillRange)
            {
                if (gs.drill == Drill::None)
                {
                    gs.drillHome = centre;
                }
                EnterDrill(group, gs, Drill::Suppress, men, now);
            }
            else if (gs.drill == Drill::Hold && inPhase > DrillHoldFor)
            {
                EnterDrill(group, gs, Drill::None, men, now);
                gs.drillRest = now + 120;
            }
            else if (Vector3 laser; gs.drill == Drill::None && now > gs.laserRest && LaserSeen(group, men, laser))
            {
                // a laser through their goggles, or a light: on alert, and go and look where it was
                gs.drillHome = centre;
                gs.drillEnemy = laser;
                gs.laserRest = now + EffectTuning::LaserSeenRest;
                gs.drillRest = now + 300;
                group->SetCombatModeMajor(CMAware);
                LOG_INFO(AI, "UnderFire: {} saw a laser or light {:.0f} m off: on alert, searching", (const char*)group->GetDebugName(),
                         centre.DistanceXZ(laser));
                EnterDrill(group, gs, Drill::Search, men, now);
            }
            else if (Vector3 unknown; gs.drill == Drill::None && now > gs.drillRest &&
                     !Squad::StockSenses() && UnknownNear(group, centre, unknown))
            {
                // something seen, not made out: go and look
                gs.drillHome = centre;
                gs.drillEnemy = unknown;
                gs.drillRest = now + 300;
                LOG_INFO(AI, "UnderFire: {} investigates something {:.0f} m off", (const char*)group->GetDebugName(),
                         centre.DistanceXZ(unknown));
                EnterDrill(group, gs, Drill::Search, men, now);
            }
            else if (gs.drill == Drill::Hold)
            {
                for (AIUnit* u : men)
                {
                    u->UnderFireState().drillHold = true;
                }
            }
            return;

        case Drill::Suppress:
        {
            for (AIUnit* u : men)
            {
                u->UnderFireState().drillFire = true;
                DrillLauncher(u, gs.drillEnemy, now);
            }
            // far more of us than of those firing on us: a short burst of fire,
            // smoke in front, and in by bounds (pinned men or not)
            const int shooters = RecentShooters(gs, now);
            const bool overmatch = n >= 2 * std::max({1, shooters, enemies});
            if (inPhase < (overmatch ? DrillSuppressOvermatch : DrillSuppress))
            {
                return;
            }
            if (!contact && now - gs.drillSeen > 20)
            {
                EnterDrill(group, gs, Drill::Search, men, now);
            }
            else if (overmatch || (n - pinned >= DrillOdds * std::max(1, enemies) && pinned * 2 < n))
            {
                if (overmatch && toEnemy > DrillCloseAt)
                {
                    std::vector<AIUnit*> smoke = SmokeThrowers(men, gs.drillEnemy);
                    smoke.resize(std::min(smoke.size(), size_t(n >= 6 ? 2 : 1)));
                    for (AIUnit* u : smoke)
                    {
                        ThrowSmoke(u);
                    }
                    LOG_INFO(AI, "UnderFire: {} ({} men) against {} firing: smoke, and in", (const char*)group->GetDebugName(),
                             n, std::max(shooters, enemies));
                }
                EnterDrill(group, gs, toEnemy > DrillCloseAt ? Drill::Bound : Drill::Close, men, now);
            }
            else
            {
                gs.drillSince = now; // weaker: keep firing, look again soon
            }
            return;
        }

        case Drill::Bound:
        {
            if (toEnemy <= DrillCloseAt)
            {
                EnterDrill(group, gs, Drill::Close, men, now);
                return;
            }
            // half goes forward abreast, half fires; then the other way about
            bool arrived = true;
            int moving = 0;
            for (int i = 0; i < n; i++)
            {
                UnitState& st = men[i]->UnderFireState();
                const bool moves = (i % 2) == gs.drillHalf;
                st.drillFire = !moves;
                if (!moves)
                {
                    DrillLauncher(men[i], gs.drillEnemy, now); // (the half covering the move)
                }
                if (moves && !st.drillMove)
                {
                    const float leg = std::min(DrillLeg, toEnemy - DrillCloseAt + 5);
                    st.drillPos = Abreast(centre + toward * leg, toward, moving, (n + 1) / 2);
                    st.drillMove = true;
                }
                if (moves)
                {
                    moving++;
                    arrived = arrived && men[i]->Position().DistanceXZ(st.drillPos) < 3;
                }
                else
                {
                    st.drillMove = false;
                }
            }
            if (arrived || inPhase > 20)
            {
                gs.drillHalf ^= 1;
                gs.drillSince = now;
                for (AIUnit* u : men)
                {
                    u->UnderFireState().drillMove = false;
                }
            }
            return;
        }

        case Drill::Close:
        {
            // grenades and launchers; rockets at a structure they are in
            const bool structure = StructureNear(gs.drillEnemy);
            for (AIUnit* u : men)
            {
                UnitState& st = u->UnderFireState();
                st.drillFire = true;
                if (!st.drillThrown && inPhase > 1 + u->ID() * 0.4f)
                {
                    st.drillThrown = true;
                    DrillThrow(u, gs.drillEnemy, structure);
                }
            }
            if (inPhase > 6)
            {
                EnterDrill(group, gs, Drill::Rush, men, now);
            }
            return;
        }

        case Drill::Rush:
        {
            bool arrived = true;
            for (int i = 0; i < n; i++)
            {
                UnitState& st = men[i]->UnderFireState();
                if (!st.drillMove)
                {
                    st.drillPos = Abreast(gs.drillEnemy, toward, i, n);
                    st.drillMove = true;
                }
                arrived = arrived && men[i]->Position().DistanceXZ(st.drillPos) < 4;
            }
            if (arrived || inPhase > 25)
            {
                // still there: at them again; gone or dead: search
                EnterDrill(group, gs, contact && lastSeen < 5 ? Drill::Suppress : Drill::Search, men, now);
            }
            return;
        }

        case Drill::Search:
        {
            if (contact && lastSeen < 5)
            {
                EnterDrill(group, gs, Drill::Suppress, men, now);
                return;
            }
            if (inPhase > DrillSearchFor)
            {
                EnterDrill(group, gs, Drill::Return, men, now);
                return;
            }
            // enough men: spread out round where they were; few: together, a
            // box round it corner by corner
            const int leg = int(inPhase / 30.0f);
            if (leg != gs.drillStep || !men.front()->UnderFireState().drillMove)
            {
                gs.drillStep = leg;
                for (int i = 0; i < n; i++)
                {
                    UnitState& st = men[i]->UnderFireState();
                    if (n >= 6)
                    {
                        const float a = (i + 0.5f * leg) * 6.2831853f / n;
                        const float r = 20.0f + 15.0f * ((i + leg) % 3);
                        st.drillPos = OnGround(gs.drillEnemy + Vector3(std::sin(a), 0, std::cos(a)) * r, 0);
                    }
                    else
                    {
                        static const float cx[] = {1, 1, -1, -1}, cz[] = {1, -1, -1, 1};
                        const Vector3 corner = gs.drillEnemy + Vector3(cx[leg % 4], 0, cz[leg % 4]) * 25.0f;
                        st.drillPos = Abreast(corner, Flat(corner - gs.drillEnemy), i, n);
                    }
                    st.drillMove = true;
                }
            }
            return;
        }

        case Drill::Return:
        {
            bool arrived = true;
            const Vector3 back = Flat(gs.drillHome - gs.drillEnemy);
            for (int i = 0; i < n; i++)
            {
                UnitState& st = men[i]->UnderFireState();
                if (!st.drillMove)
                {
                    st.drillPos = Abreast(gs.drillHome, back, i, n);
                    st.drillMove = true;
                }
                arrived = arrived && men[i]->Position().DistanceXZ(st.drillPos) < 4;
            }
            if (arrived || inPhase > 90)
            {
                EnterDrill(group, gs, Drill::Hold, men, now);
                for (AIUnit* u : men)
                {
                    UnitState& st = u->UnderFireState();
                    st.drillPos = u->Position();
                    st.drillHold = true;
                }
            }
            return;
        }
    }
}

// What the group is up against and what it has to answer with (GroupPicture):
// enemy soldiers near and how many of them it has seen dead; an aircraft or
// armour it cannot fight, and where (for the way back).
void SizeUp(AIGroup* group, const std::vector<AIUnit*>& men, GroupPicture& pic, Vector3& vehicleThreat)
{
    AICenter* center = group->GetCenter();
    if (!center || men.empty())
    {
        return;
    }
    const Vector3 centre = Centre(men);
    const EntityType* air = GWorld->Preloaded(VTypeAir);
    const EntityType* armour = GWorld->Preloaded(VTypeTank);
    const EntityType* staticGun = VehicleTypes.New("M2StaticMG");
    bool airNear = false, armourNear = false;
    const TargetList& targets = group->GetTargetList();
    for (int i = 0; i < targets.Size(); i++)
    {
        const Target* t = targets[i];
        EntityAI* who = t && t->idExact ? t->idExact.GetLink() : nullptr;
        if (!who || !t->IsKnown() || !center->IsEnemy(t->side) || Glob.time - t->lastSeen > 30)
        {
            continue;
        }
        const float d2 = t->AimingPosition().DistanceXZ2(centre);
        if (t->destroyed)
        {
            pic.enemyLost += d2 < Square(400.0f) ? 1 : 0;
            continue;
        }
        const EntityType* type = who->GetType();
        if (air && type->IsKindOf(air) && d2 < Square(800.0f) && who->Position().Y() > GLandscape->SurfaceY(who->Position().X(), who->Position().Z()) + 5)
        {
            airNear = true;
            vehicleThreat = t->AimingPosition();
        }
        else if (armour && type->IsKindOf(armour) && !(staticGun && type->IsKindOf(staticGun)) && d2 < Square(500.0f))
        {
            armourNear = true;
            vehicleThreat = t->AimingPosition();
        }
        else if (d2 < Square(400.0f))
        {
            pic.enemies++;
        }
    }
    if (!airNear && !armourNear)
    {
        return;
    }
    // what it has: machine guns, anti-air missiles, rockets
    bool machineGun = false, antiAir = false;
    int rockets = 0;
    for (AIUnit* u : men)
    {
        EntityAI* veh = u->GetVehicle();
        for (int i = 0; veh && i < veh->NMagazineSlots(); i++)
        {
            const MagazineSlot& slot = veh->GetMagazineSlot(i);
            const WeaponModeType* mode = veh->GetWeaponMode(i);
            if (!slot._weapon || !slot._magazine || slot._magazine->_ammo <= 0 || !mode || !mode->_ammo)
            {
                continue;
            }
            if (slot._weapon->_handling == WeaponHandling::HandlingClass::MachineGun)
            {
                machineGun = true;
            }
            if (mode->_ammo->airLock)
            {
                antiAir = true;
            }
            else if (mode->_ammo->_simulation == AmmoShotMissile)
            {
                rockets += slot._magazine->_ammo;
            }
        }
        for (int m = 0; veh && m < veh->NMagazines(); m++)
        {
            const Magazine* mag = veh->GetMagazine(m);
            if (mag && mag->_ammo > 0 && mag->_type && mag->_type->_modes.Size() > 0 && mag->_type->_modes[0]->_ammo &&
                mag->_type->_modes[0]->_ammo->_simulation == AmmoShotMissile && !mag->_type->_modes[0]->_ammo->airLock)
            {
                rockets++;
            }
        }
    }
    // friendly armour (its machine guns) or a static gun near: something to answer with
    bool support = false;
    for (int i = 0; i < GWorld->NVehicles() && !support; i++)
    {
        EntityAI* veh = dyn_cast<EntityAI>(GWorld->GetVehicle(i));
        if (!veh || veh->IsDammageDestroyed() || !center->IsFriendly(veh->GetTargetSide()))
        {
            continue;
        }
        const float d2 = veh->Position().DistanceXZ2(centre);
        const EntityType* type = veh->GetType();
        support = (armour && type->IsKindOf(armour) && d2 < Square(800.0f)) || (staticGun && type->IsKindOf(staticGun) && d2 < Square(100.0f));
    }
    pic.helplessVsAir = airNear && !machineGun && !antiAir && !support;
    pic.helplessVsArmour = armourNear && rockets <= 2 && !support;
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
    if (Squad::StockAI(group))
    {
        StockGroupThink(group); // (the stock game's, with its flares at night in COMBAT; the owner 12-06)
        return false;
    }
    if (!group || group->IsAnyPlayerGroup() || Squad::StockSenses()) // (a stock mission's groups: their scripts' moves only; the owner 12-05)
    {
        return false;
    }
    GroupState& gs = group->UnderFireState();
    if (gs.noDrill)
    {
        return false;
    }
    // (only returning fire: no going in after them. Each man still takes cover)
    if (const AIUnit* leader = group->Leader(); leader && leader->IsReturningFireOnly())
    {
        return false;
    }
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
        Vector3 vehicleThreat = VZero;
        SizeUp(group, men, pic, vehicleThreat);
        pic.shooters = RecentShooters(gs, now);
        if (pic.helplessVsAir || pic.helplessVsArmour)
        {
            threat = OnGround(vehicleThreat, 0);
            pic.hasThreat = true;
        }
        if (!ShouldRetreat(pic))
        {
            DrillThink(group, gs, men, pic.pinned, now);
            return false;
        }
        if (gs.drill != Drill::None)
        {
            gs.drill = Drill::None;
            ClearDrill(men);
        }
        gs.mode = ChooseRetreat(pic, Centre(men).DistanceXZ(threat));
        LOG_INFO(AI, "UnderFire: {} falls back{} ({} men, {} pinned, {} lost{})", (const char*)group->GetDebugName(),
                 gs.mode == RetreatMode::Panic  ? " in a panic, behind smoke"
                 : gs.mode == RetreatMode::Peel ? " peeling"
                                                : " by bounds",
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
        const int legs = gs.mode == RetreatMode::Panic ? 1 : gs.mode == RetreatMode::Peel ? PeelLegs : RetreatLegs;
        if (gs.leg >= legs || quiet > RetreatQuiet)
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
