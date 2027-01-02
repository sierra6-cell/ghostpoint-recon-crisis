// How a soldier falls, as Ghost Recon has it: by his stance when he is killed,
// where the bullet struck him and the side it came from. The mod lists Ghost
// Recon's deaths for each (CfgGRDeaths); without it, the stock deaths.
#include <Poseidon/World/Entities/Infantry/SoldierOldCommon.hpp>
#include <Random/randomGen.hpp>
#include <Poseidon/World/Entities/Infantry/Ragdoll.hpp>
#include <cstdlib>

#include <cmath>
#include <cstring>
#include <string>

namespace Poseidon
{
void Man::NoteBulletHit(int component, Vector3Par modelPos, Vector3Par modelDir)
{
    const ManType* type = Type();
    int zone = -1;
    if (type->_headHit.IsConnectedCC(component))
    {
        zone = 0;
    }
    else if (type->_bodyHit.IsConnectedCC(component))
    {
        zone = 1;
    }
    else if (type->_handsHit.IsConnectedCC(component))
    {
        zone = 2;
    }
    else if (type->_legsHit.IsConnectedCC(component))
    {
        zone = 3;
    }
    if (zone < 0)
    {
        // a component of no hit zone: by height, as a man stands
        zone = modelPos.Y() > 1.45f ? 0 : modelPos.Y() < 0.8f ? 3 : 1;
    }
    _lastHitZone = zone;
    _lastHitRight = modelPos.X() > 0;
    if (type->_legsHit.IsConnectedCC(component))
    {
        _legs.Settle(_lastHitRight);
    }
    // where it came from, in his own frame (forward +Z, right +X)
    const float fz = -modelDir.Z(), fx = -modelDir.X();
    _lastHitFrom = std::fabs(fz) >= std::fabs(fx) ? (fz >= 0 ? 'f' : 'b') : (fx >= 0 ? 'r' : 'l');
    _lastHitTime = Glob.time;
    _lastHitModelPos = modelPos;
    _lastHitModelDir = modelDir;
    // a body shot where it lies: the round finds it, and nudges it
    if (_isDead)
    {
        static const bool log = std::getenv("GPDBG_RAGDOLL") != nullptr;
        if (log)
        {
            const Vector3 at = PositionModelToWorld(modelPos);
            LOG_INFO(Physics, "Ragdoll: {} body hit, component {}, zone {}, at [{:.2f},{:.2f},{:.2f}]",
                     (const char*)GetType()->GetName(), component, zone, at.X(), at.Y(), at.Z());
        }
        if (_ragdoll)
        {
            _ragdoll->Kick(PositionModelToWorld(modelPos), DirectionModelToWorld(modelDir) * 1.2f, 0.4f, 0.1f);
        }
    }
}

// The legs' hit zone takes no more once it is full, so each leg's own share is
// added up here (what the base class adds to the zone).
float Man::DirectLocalHit(int component, float val)
{
    const HitPoint& legs = Type()->_legsHit;
    if (_allowDammage && component >= 0 && legs.GetIndex() >= 0 && legs.IsConnectedCC(component))
    {
        _legs.Before(GetHitCont(legs));
        _legs.pending = val * legs.GetInvArmor(); // (its side: NoteBulletHit)
    }
    return base::DirectLocalHit(component, val);
}

float Man::LocalHit(Vector3Par pos, float val, float valRange)
{
    const HitPoint& legs = Type()->_legsHit;
    if (!_allowDammage || legs.GetIndex() < 0)
    {
        return base::LocalHit(pos, val, valRange);
    }
    const float before = GetHitCont(legs);
    const float pending = _legs.pending;
    _legs.Before(before);
    _legs.pending = pending;
    const float result = base::LocalHit(pos, val, valRange);
    const float more = GetHitCont(legs) - before;
    if (valRange > 0)
    {
        // a blast: both legs, what the zone took; a full zone takes nothing
        // more, so there its strength at his distance (the base class's falloff)
        const float fall = floatMin(1, Square(Square(valRange)) / floatMax(Square(pos.SquareSize()), 1e-6f));
        _legs.HitBoth(before >= LegWounds::Broken ? val * legs.GetInvArmor() * fall : more);
    }
    else if (more > 0)
    {
        _legs.Hit(pos.X() > 0, more);
    }
    return result;
}

void Man::AddBlastWound(Vector3Par worldPos, float strength)
{
    const Vector3 modelBlast = PositionWorldToModel(worldPos);
    _hitDecals.AddBlast(*this, modelBlast, strength);
    // the side it came from, in his own frame (forward +Z, right +X)
    const float fz = modelBlast.Z(), fx = modelBlast.X();
    _lastBlastFrom = std::fabs(fz) >= std::fabs(fx) ? (fz >= 0 ? 'f' : 'b') : (fx >= 0 ? 'r' : 'l');
    _lastBlastTime = Glob.time;
    _blasted = true;
    _lastBlastWorld = worldPos;
    _lastBlastStrength = strength;
    // (already lying limp: the blast throws the body)
    if (_ragdoll)
    {
        const Vector3 c = _ragdoll->Centre();
        Vector3 away = c - worldPos + Vector3(0, 0.6f, 0);
        if (away.SquareSize() > 1e-6f)
        {
            _ragdoll->Kick(c, away.Normalized() * floatMin(strength * 4.0f, 7.0f), 0, 1);
        }
    }
}

// His body once he is dead: the ragdoll made from the pose he died in, pushed
// by the bullet that killed him or the blast, pulled along his death animation
// for its first half second, then limp till it settles.
void Man::SimulateRagdoll(float deltaT, SimulationImportance prec)
{
    static const bool off = std::getenv("GHOSTPOINT_NO_RAGDOLL") != nullptr;
    static const bool log = std::getenv("GPDBG_RAGDOLL") != nullptr;
    (void)prec;
    if (off || !IsInLandscape())
    {
        if (log && !_ragdollTried)
        {
            _ragdollTried = true;
            LOG_INFO(Physics, "Ragdoll: {} none: {}", (const char*)GetType()->GetName(),
                     off ? "switched off" : "not in the landscape (in a vehicle?)");
        }
        return;
    }
    if (!_ragdoll && !_ragdollTried)
    {
        _ragdollTried = true;
        MATRIX_4_ARRAY(pose, 128);
        PrepareMoveMatrices(pose);
        _ragdoll = Ragdoll::Create(Type()->GetSkeleton(), _shape, Type()->GetWeights(), pose, Transform(), Speed());
        if (log)
        {
            LOG_INFO(Physics, "Ragdoll: {} at [{:.1f},{:.1f},{:.1f}] {} {}", (const char*)GetType()->GetName(),
                     Position().X(), Position().Y(), Position().Z(), _ragdoll ? "made" : "NOT made:", _ragdoll ? "" : Ragdoll::LastFailure());
        }
        if (!_ragdoll)
        {
            return;
        }
        // the rifle's barrel as it is drawn now (the ragdoll's first pose: its
        // proxy's own forward), for the rifle the ragdoll lets fall
        if (Type()->_priWeaponIndex >= 0 && _shape->MemoryLevel() &&
            Type()->_priWeaponIndex < _shape->MemoryLevel()->NProxies())
        {
            const ProxyObject& proxy = _shape->MemoryLevel()->Proxy(Type()->_priWeaponIndex);
            const Matrix4 m = AnimateProxyMatrix(_shape->FindMemoryLevel(), proxy);
            // (the barrel as the weapon's own muzzle points give it, not the
            // proxy's forward: models made from stock ones may lie across it,
            // and their rifles fell standing on end, the owner 12-10)
            Vector3 barrel = VForward;
            for (int i = 0; i < NMagazineSlots(); i++)
            {
                const MagazineSlot& slot = GetMagazineSlot(i);
                if (slot._weapon && (slot._weapon->_weaponType & MaskSlotPrimary) && slot._muzzle &&
                    slot._muzzle->_muzzleDir.SquareSize() > 1e-6f)
                {
                    barrel = slot._muzzle->_muzzleDir.Normalized();
                    break;
                }
            }
            const Vector3 dir = DirectionModelToWorld(m.Rotate(barrel));
            // (the rifle slung on his back, a pistol or nothing in his hand:
            // it stays on his back; let fall from his hand it floated where his
            // back had been, the owner 12-12)
            {
                Vector3 g, mz;
                bool held = false;
                const Vector3 drawn = PositionModelToWorld(m.Position());
                if (_ragdoll->Rifle(g, mz, held) && drawn.Distance(g) > 0.45f)
                {
                    _ragdoll->RifleOnBack();
                    if (log)
                    {
                        LOG_INFO(Physics, "Ragdoll: rifle on his back ({:.2f} m from his hand), kept with his chest",
                                 drawn.Distance(g));
                    }
                }
            }
            Vector3 upM = VUp - barrel * barrel.DotProduct(VUp);
            if (upM.SquareSize() < 1e-4f)
            {
                upM = VForward - barrel * barrel.DotProduct(VForward);
            }
            const Vector3 up = DirectionModelToWorld(m.Rotate(upM.Normalized()));
            if (log)
            {
                LOG_INFO(Physics, "Ragdoll: rifle muzzle dir in its model [{:.2f},{:.2f},{:.2f}]", barrel.X(), barrel.Y(),
                         barrel.Z());
            }
            if (dir.SquareSize() > 1e-8f)
            {
                _ragdoll->SetRifleAxis(dir.Normalized(), up);
                if (log)
                {
                    LOG_INFO(Physics, "Ragdoll: rifle barrel [{:.2f},{:.2f},{:.2f}], he faced [{:.2f},{:.2f},{:.2f}]",
                             dir.X(), dir.Y(), dir.Z(), Direction().X(), Direction().Y(), Direction().Z());
                }
            }
        }
        if (Glob.time - _lastHitTime < 0.5f && _lastHitModelDir.SquareSize() > 0)
        {
            const Vector3 at = PositionModelToWorld(_lastHitModelPos);
            const Vector3 dir = DirectionModelToWorld(_lastHitModelDir);
            _ragdoll->Kick(at, dir * 2.2f, 0.45f, 0.25f);
        }
        if (_blasted && Glob.time - _lastBlastTime < 0.5f)
        {
            const Vector3 c = _ragdoll->Centre();
            Vector3 away = c - _lastBlastWorld + Vector3(0, 0.6f, 0);
            if (away.SquareSize() > 1e-6f)
            {
                _ragdoll->Kick(c, away.Normalized() * floatMin(_lastBlastStrength * 4.0f, 7.0f), 0, 1);
            }
        }
    }
    if (!_ragdoll || _ragdoll->Settled())
    {
        return;
    }
    // (the animation's pose: followed at first, from 0.25 s letting go of
    // where it puts him by 0.6 s, its shape kept throughout as muscle tone.
    // GHOSTPOINT_RAGDOLL_TONE=0..2 scales the tone, 0 limp)
    static const float toneScale = std::getenv("GHOSTPOINT_RAGDOLL_TONE") ? float(atof(std::getenv("GHOSTPOINT_RAGDOLL_TONE"))) : 1.0f;
    const float age = _ragdoll->Age();
    // (the death animation plays before he goes limp for as long as it is,
    // The owner 12-06: followed fully for 70% of its length (0.3 to 1.6 s), let go
    // over 0.4 s after; GHOSTPOINT_RAGDOLL_HOLD=<fraction> sets the 70%)
    static const float holdK = std::getenv("GHOSTPOINT_RAGDOLL_HOLD") ? float(atof(std::getenv("GHOSTPOINT_RAGDOLL_HOLD"))) : 0.7f;
    float animLen = 0.9f;
    {
        const MoveInfo* info = Type()->GetMoveInfo(_deathMove >= 0 ? MoveId(_deathMove) : _primaryMove.id);
        if (info && info->GetSpeed() > 1e-3f && info->GetSpeed() < 1e5f)
        {
            animLen = 1.0f / info->GetSpeed();
        }
    }
    const float hold = floatMin(floatMax(animLen * holdK, 0.3f), 1.6f);
    const float release = hold + 0.4f;
    const float drive = age < hold ? 1.0f : 1 - (age - hold) / (release - hold);
    // (held through the fall, then let go between 1.0 and 1.6 s: kept on, it
    // pulled a lying body on towards a shape the ground wouldn't allow, and it
    // crept)
    const float toneAt = release + 0.4f;
    const float tone = 1.4f * toneScale * (age < toneAt ? 1.0f : floatMax(0.0f, 1 - (age - toneAt) / 0.6f));
    MATRIX_4_ARRAY(target, 128);
    _ragdollBypass = true;
    PrepareMoveMatrices(target);
    _ragdollBypass = false;
    const bool wasDriven = age < release;
    _ragdoll->Step(deltaT, Transform(), &target, floatMax(drive, 0.0f), tone);
    _bodyCentre = _ragdoll->Centre(), _bodyCentreOk = true;
    // (let go of the animation: not flung on with all its speed, a thrown
    // death's leap ends where it lands)
    // (while it is held, no more than a man's own falling speed, unless a
    // blast threw him)
    if (!_blasted && _ragdoll->Age() < release)
    {
        _ragdoll->LimitSpeed(4.0f);
    }
    if (wasDriven && _ragdoll->Age() >= release)
    {
        _ragdoll->LimitSpeed(3.0f);
    }
    // (once down it calms: after the fall no part flails faster than 2.5 m/s,
    // easing to 0.8 over a second and a half; some bodies tumbled for seconds,
    // The owner 12-10; a blast's throw first runs its course)
    {
        const float calmAt = _blasted ? release + 2.5f : release + 0.6f;
        const float a = _ragdoll->Age() - calmAt;
        if (a > 0)
        {
            _ragdoll->LimitSpeed(2.5f - 1.7f * floatMin(a / 1.5f, 1.0f));
        }
    }
    if (log && _ragdoll->Age() < 10.0f)
    {
        // (a trace every half second: who flails, how high the body goes)
        const float a = _ragdoll->Age();
        if (std::floor(a * 2) != std::floor((a - deltaT) * 2))
        {
            int fj;
            float lo, hi;
            const float v = _ragdoll->Trace(fj, lo, hi);
            const Vector3 c = _ragdoll->Centre();
            const float gy = GLandscape->SurfaceYAboveWater(c.X(), c.Z());
            LOG_INFO(Physics, "Ragdoll: {} t {:.1f} drive {:.2f} fastest joint {} {:.1f} m/s, joints {:.2f}..{:.2f} m above ground, centre {:.2f}",
                     (const char*)GetType()->GetName(), a, floatMax(drive, 0.0f), fj, v, lo - gy, hi - gy, c.Y() - gy);
        }
    }
    if (log && _ragdoll->Settled())
    {
        const Vector3 c = _ragdoll->Centre();
        LOG_INFO(Physics, "Ragdoll: {} settled after {:.1f} s, body at [{:.1f},{:.1f},{:.1f}], {:.1f} m from him",
                 (const char*)GetType()->GetName(), _ragdoll->Age(), c.X(), c.Y(), c.Z(), c.Distance(Position()));
        // (the rifle: where the ragdoll has it, and where its model is drawn)
        Vector3 g, m;
        bool held = false;
        if (_ragdoll->Rifle(g, m, held))
        {
            LOG_INFO(Physics, "Ragdoll: rifle sim grip [{:.2f},{:.2f},{:.2f}] muzzle [{:.2f},{:.2f},{:.2f}] {}", g.X(), g.Y(),
                     g.Z(), m.X(), m.Y(), m.Z(), held ? "held" : "loose");
        }
        else
        {
            LOG_INFO(Physics, "Ragdoll: no rifle body (gun bone or hand frame missing)");
        }
        if (Type()->_priWeaponIndex >= 0 && _shape->MemoryLevel() &&
            Type()->_priWeaponIndex < _shape->MemoryLevel()->NProxies())
        {
            const ProxyObject& proxy = _shape->MemoryLevel()->Proxy(Type()->_priWeaponIndex);
            const Matrix4 pm = AnimateProxyMatrix(_shape->FindMemoryLevel(), proxy);
            const Vector3 at = PositionModelToWorld(pm.Position());
            const Vector3 dir = DirectionModelToWorld(pm.Rotate(VForward));
            LOG_INFO(Physics, "Ragdoll: rifle drawn at [{:.2f},{:.2f},{:.2f}] barrel [{:.2f},{:.2f},{:.2f}]", at.X(), at.Y(),
                     at.Z(), dir.X(), dir.Y(), dir.Z());
        }
    }
}

bool Man::RagdollSettled() const
{
    return !_ragdoll || _ragdoll->Settled();
}

// a dead man is supplied from (his weapons taken off) where his body lies
Vector3 Man::SupplyWorldPosition() const
{
    if (_isDead && _bodyCentreOk)
    {
        return _bodyCentre;
    }
    return base::SupplyWorldPosition();
}

Vector3 Man::RestingBodyPosition()
{
    Shape* body = _shape->Level(0);
    if (!body || body->NPos() <= 0)
    {
        return Position();
    }
    Animate(0);
    Vector3 sum = VZero;
    for (int i = 0; i < body->NPos(); i++)
    {
        sum += body->Pos(i);
    }
    const Vector3 centre = PositionModelToWorld(sum / float(body->NPos()));
    Deanimate(0);
    return centre;
}

// His stance for the way he falls: the one he is in; if he is changing stance,
// the one he is going to once he is halfway through the move, else the one he
// is leaving.
int Man::DeathUpDegree() const
{
    const ActionMap* map = Type()->GetActionMap(_primaryMove.id);
    const int now = map ? map->GetUpDegree() : ManPosStand;
    if (_queueMove.Size() == 0 || _settledUpDegree < 0)
    {
        return now;
    }
    const ActionMap* last = Type()->GetActionMap(_queueMove[_queueMove.Size() - 1].id);
    const int going = last ? last->GetUpDegree() : now;
    if (going == _settledUpDegree)
    {
        return going;
    }
    return _primaryTime >= 0.5f ? going : _settledUpDegree;
}

MoveId Man::ChooseDeathMove(MoveId& dying) const
{
    dying = MoveIdNone;
    const ParamEntry* cfg = Pars.FindEntry("CfgGRDeaths");
    const ActionMap* map = Type()->GetActionMap(_primaryMove.id);
    if (!cfg || !map)
    {
        return MoveIdNone;
    }
    const char* stance = nullptr;
    switch (DeathUpDegree())
    {
        case ManPosCombat:
        case ManPosHandGunStand:
        case ManPosBinoc:
            stance = "Upright";
            break;
        case ManPosCrouch:
        case ManPosHandGunCrouch:
        case ManPosWeapon:
            stance = "Crouch";
            break;
        case ManPosLying:
        case ManPosHandGunLying:
        case ManPosBinocLying:
            stance = "Prone";
            break;
        default:
            return MoveIdNone; // the rifle on his back, no weapon, a seat: the stock deaths
    }
    if (std::strcmp(stance, "Upright") == 0 && Speed().SquareSize() > Square(3.0f))
    {
        stance = "Run";
    }
    const ParamEntry* list = cfg->FindEntry(stance);
    if (!list)
    {
        return MoveIdNone;
    }

    // what killed him: the bullet that struck him last, or else a blast
    // (the more recent of the last bullet and the last blast)
    const bool blast = _blasted && Glob.time - _lastBlastTime < 2;
    const bool bullet = _lastHitZone >= 0 && Glob.time - _lastHitTime < 2 && (!blast || _lastHitTime > _lastBlastTime);
    std::string zone = "explosion";
    if (bullet)
    {
        switch (_lastHitZone)
        {
            case 0:
                zone = "head";
                break;
            case 2:
                zone = _lastHitRight ? "rarm" : "larm";
                break;
            case 3:
                zone = _lastHitRight ? "rleg" : "lleg";
                break;
            default:
                zone = "torso";
                break;
        }
    }
    // a blast's side is its own; nothing known, any
    const char from = bullet ? _lastHitFrom
                      : blast ? _lastBlastFrom
                              : "fblr"[toIntFloor(GRandGen.RandomValue() * 3.999f)];
    const std::string side(1, from);

    // the closest Ghost Recon has: that zone from that side, that zone, the
    // torso or the head from that side, any
    for (const std::string& key : {zone + "_" + side, zone, "torso_" + side, "head_" + side, std::string("any")})
    {
        const ParamEntry* entry = list->FindEntry(key.c_str());
        if (!entry || !entry->IsArray() || entry->GetSize() <= 0)
        {
            continue;
        }
        const int n = entry->GetSize();
        const int pick = toIntFloor(GRandGen.RandomValue() * n) % n;
        RStringB name = (*entry)[pick];
        const MoveId move = Type()->GetMoveId(name);
        if (move != MoveIdNone)
        {
            LOG_INFO(AI, "Death: {} ({}, {} from {})", (const char*)name, stance, zone, from);
            // the listed move is his last pose; the fall that leads to it
            // is its GRDie_ partner
            const std::string dead = static_cast<const char*>(name);
            if (dead.rfind("GRDead_", 0) == 0)
            {
                dying = Type()->GetMoveId(RStringB(("GRDie_" + dead.substr(7)).c_str()));
            }
            return move;
        }
    }
    return MoveIdNone;
}
} // namespace Poseidon
