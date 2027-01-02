// A man of ours badly hit goes down instead of dying at once (the medic system,
// docs/MEDIC-PLAN.md; its rules: Casualty.hpp). What keeps him from being dead
// is IsDammageDestroyed alone: all else (no geometry, no moves, the fall) is
// the dead man's, until he is.
#include <Poseidon/World/Entities/Infantry/SoldierOldCommon.hpp>

#include <Poseidon/AI/GhostReconVoice.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Random/randomGen.hpp>

#include <algorithm>

namespace Poseidon
{
namespace
{
struct GameRolls : Casualty::Rolls
{
    float Next() override { return std::min(GRandGen.RandomValue(), 0.9999f); }
};
} // namespace

bool Man::CanBeCasualty() const
{
    const AIUnit* unit = _brain;
    if (_casualty.down || _isDead || !GWorld || GWorld->GetMode() != GModeArcade || Squad::IsStockMission() || !unit ||
        unit->GetLifeState() != AIUnit::LSAlive || unit->GetVehicleIn() || (_ladderBuilding && _ladderIndex >= 0))
    {
        return false; // (in a vehicle he dies as before)
    }
    const Person* player = GWorld->GetRealPlayer();
    const AIUnit* me = player ? player->Brain() : nullptr;
    const AIGroup* mine = me ? me->GetGroup() : nullptr;
    const AIGroup* his = unit->GetGroup();
    if (!mine || !his || !mine->GetCenter() || !his->GetCenter() ||
        !mine->GetCenter()->IsFriendly(his->GetCenter()->GetSide()) || his->GetCenter()->GetSide() == TCivilian)
    {
        return false; // (the enemy dies as before, the owner 12-12)
    }
    // (the player's last man: the mission is lost with him, as before)
    return player != this || Squad::FightsOn();
}

bool Man::StrikeOf(const RString& ammo, Casualty::Strike& strike)
{
    if (ammo.GetLength() == 0)
    {
        return false;
    }
    Ref<VehicleNonAIType> type = VehicleTypes.New(ammo);
    const AmmoType* round = dynamic_cast<const AmmoType*>(type.GetRef());
    if (!round)
    {
        return false;
    }
    strike.hit = round->hit;
    if (round->_simulation != AmmoShotBullet)
    {
        // (a shell or a rocket that struck him: as near as can be)
        strike.cause = Casualty::Cause::Blast;
        strike.nearness = _strikeRange <= 0 ? 1.0f : std::clamp(1.0f - _strikeAt.Size() / _strikeRange, 0.0f, 1.0f);
        return true;
    }
    strike.cause = Casualty::Cause::Bullet;
    strike.round = Casualty::CalibreOf(static_cast<const char*>(ammo), round->hit);
    // where: the bone that moves the point of his body nearest the hit
    bool found = false;
    Shape* body = _shape->Level(0);
    const Skeleton* skeleton = Type()->_moveType ? Type()->_moveType->GetSkeleton() : nullptr;
    if (body && skeleton)
    {
        const AnimationRTWeights& weights = Type()->GetWeights()[0];
        if (weights.Data())
        {
            Animate(0);
            int nearest = -1;
            float best = Square(0.6f);
            for (int i = 0; i < body->NPos(); i++)
            {
                const float d = body->Pos(i).Distance2(_strikeAt);
                if (d < best && weights[i].Size() > 0)
                {
                    best = d;
                    nearest = i;
                }
            }
            Deanimate(0);
            if (nearest >= 0)
            {
                const AnimationRTWeight& w = weights[nearest];
                int most = 0;
                for (int k = 1; k < w.Size(); k++)
                {
                    most = w[k].GetWeight() > w[most].GetWeight() ? k : most;
                }
                found = Casualty::RegionOfBone(skeleton->GetBone(w[most].GetSel()), strike.place);
            }
        }
    }
    const float roll = GRandGen.RandomValue();
    if (!found)
    {
        // (the hit zone it struck, no finer)
        const Casualty::Side side = _lastHitRight ? Casualty::Side::Right : Casualty::Side::Left;
        switch (_lastHitZone)
        {
            case 0:
                strike.place = {Casualty::Region::Head, Casualty::Side::Middle};
                break;
            case 2:
                strike.place = {roll < 0.5f ? Casualty::Region::UpperArm : Casualty::Region::Forearm, side};
                break;
            case 3:
                strike.place = {roll < 0.5f ? Casualty::Region::Thigh : Casualty::Region::Calf, side};
                break;
            default:
                strike.place = {roll < 0.6f ? Casualty::Region::Chest : Casualty::Region::Abdomen, Casualty::Side::Middle};
                break;
        }
    }
    strike.place = Casualty::Refine(strike.place, _lastHitFrom == 'f', GRandGen.RandomValue());
    if (strike.place.region == Casualty::Region::Chest)
    {
        strike.place.side = _lastHitRight ? Casualty::Side::Right : Casualty::Side::Left;
    }
    return true;
}

void Man::KeepAlive()
{
    SetTotalDammageValue(floatMin(GetTotalDammage(), 0.85f));
    for (const HitPoint* point : {&Type()->_headHit, &Type()->_bodyHit})
    {
        if (const int i = point->GetIndex(); i >= 0 && i < _hit.Size())
        {
            saturateMin(_hit[i], 0.85f);
        }
    }
}

bool Man::TakeHitAsCasualty(EntityAI* owner, float howMuch, const RString& ammo)
{
    const bool down = _casualty.down;
    const bool lethal =
        GetRawTotalDammage() >= 1 || GetHit(Type()->_headHit) > 0.9f || GetHit(Type()->_bodyHit) > 0.9f;
    if (down ? howMuch < 0.02f && !lethal : !lethal || !CanBeCasualty())
    {
        return down;
    }
    Casualty::Strike strike;
    const bool known = StrikeOf(ammo, strike);
    if (!known || Casualty::KillsOutright(strike))
    {
        if (down)
        {
            _casualty.down = false; // (and the hit kills him: Object::DoDammage goes on to Destroy)
            SetTotalDammageValue(floatMax(1, GetTotalDammage()));
        }
        return false;
    }
    GameRolls rolls;
    Casualty::State& state = _casualty;
    if (!down)
    {
        state = Casualty::State();
    }
    else
    {
        state.condition -= 15; // (hit again as he lies)
    }
    Casualty::AddInjuries(state, strike, rolls);
    if (state.condition <= 0)
    {
        state.down = false;
        SetTotalDammageValue(floatMax(1, GetTotalDammage()));
        return false;
    }
    KeepAlive();
    if (owner)
    {
        _casualtyBy = owner;
    }
    if (!down)
    {
        GoDown(owner);
    }
    const Casualty::Injury& last = state.injuries.back();
    LOG_INFO(AI, "Casualty: {} {}: {}, {}; {:.0f} min left", (const char*)GetDebugName(), down ? "hit again" : "down",
             Casualty::CauseText(last), Casualty::PlaceText(last), Casualty::MinutesLeft(state));
    return true;
}

void Man::GoDown(EntityAI* owner)
{
    _casualty.down = true;
    _casualtyBy = owner;
    _casualtyAt = Glob.time;
    _isDead = true;
    _turnWanted = 0;
    AIUnit* unit = _brain;
    unit->SetLifeState(AIUnit::LSUnconscious);
    GWorld->RemoveSensor(this); // (he sees and reports nothing more)
    AIGroup* group = unit->GetGroup();
    if (!group)
    {
        return;
    }
    // his section goes on without him: he is taken out of the formation, and
    // the command goes to the next man (the player's: as he goes on in him)
    if (AISubgroup* with = unit->GetSubgroup(); with && with->NUnits() > 1)
    {
        AISubgroup* alone = new AISubgroup();
        group->AddSubgroup(alone);
        alone->AddUnit(unit);
        alone->SelectLeader(unit);
    }
    if (group->Leader() == unit && GWorld->GetRealPlayer() != this)
    {
        AIUnit* next = group->LeaderCandidate(unit);
        if (next && next->GetLifeState() == AIUnit::LSAlive)
        {
            group->SelectLeader(next);
            next->SendAnswer(AI::IsLeader);
        }
    }
    // (reported injured in a few seconds: AIGroup::CheckAlive)
    group->SetReportBeforeTime(unit, Glob.time + 2.0f + 3.0f * GRandGen.RandomValue());
}

Casualty::Kit& Man::GetAidKit()
{
    if (!_aidKitIssued)
    {
        _aidKitIssued = true;
        _aidKit = IsMedic() ? Casualty::MedicKit() : Casualty::SoldierKit();
    }
    return _aidKit;
}

void Man::DieOfWounds()
{
    if (!_casualty.down)
    {
        return;
    }
    LOG_INFO(AI, "Casualty: {} died of his wounds", (const char*)GetDebugName());
    _casualty.down = false;
    _casualty.condition = 0;
    SetTotalDammageValue(1);
    EntityAI* killer = _casualtyBy;
    Destroy(killer ? killer : this, 1, 0.05f, 0.1f);
}

void Man::SimulateCasualty()
{
    if (!_casualty.down || !IsLocal())
    {
        return;
    }
    const float passed = Glob.time - _casualtyAt;
    if (passed < 0.5f && passed >= 0)
    {
        return;
    }
    _casualtyAt = Glob.time;
    if (!Casualty::Tick(_casualty, floatMax(0, passed)))
    {
        DieOfWounds();
    }
}
} // namespace Poseidon
