// How a soldier falls, as Ghost Recon has it: by his stance when he is killed,
// where the bullet struck him and the side it came from. The mod lists Ghost
// Recon's deaths for each (CfgGRDeaths); without it, the stock deaths.
#include <Poseidon/World/Entities/Infantry/SoldierOldCommon.hpp>
#include <Random/randomGen.hpp>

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
