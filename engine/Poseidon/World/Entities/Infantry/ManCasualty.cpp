// A man of ours badly hit goes down instead of dying at once (the medic system,
// docs/MEDIC-PLAN.md; its rules: Casualty.hpp). What keeps him from being dead
// is IsDammageDestroyed alone: all else (no geometry, no moves, the fall) is
// the dead man's, until he is.
#include <Poseidon/World/Entities/Infantry/SoldierOldCommon.hpp>

#include <Poseidon/AI/GhostReconVoice.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/Graphics/Textures/PAADecoder.hpp>
#include <Poseidon/Graphics/Textures/TextureBank.hpp>
#include <Poseidon/IO/FileServer.hpp>
#include <Poseidon/UI/SoldierPicture.hpp>
#include <Random/randomGen.hpp>

#include <algorithm>
#include <cstring>
#include <map>

namespace Poseidon
{
namespace
{
struct GameRolls : Casualty::Rolls
{
    float Next() override { return std::min(GRandGen.RandomValue(), 0.9999f); }
};

// A texture's picture, from the game's files; empty: it can't be read.
SoldierPicture::Skin SkinOf(const char* name)
{
    SoldierPicture::Skin skin;
    const size_t length = name ? std::strlen(name) : 0;
    if (length < 5 || name[0] == '#')
    {
        return skin;
    }
    QIFStream in;
    GFileServer->Open(in, name);
    const int size = in.fail() ? 0 : in.rest();
    if (size <= 0)
    {
        return skin;
    }
    std::vector<char> data(size);
    in.read(data.data(), size);
    DecodedImage image = DecodePAABuffer(data.data(), data.size(), name[length - 1] == 'a' || name[length - 1] == 'A');
    if (!image.valid())
    {
        return skin;
    }
    skin.width = image.width, skin.height = image.height;
    skin.rgba = std::move(image.rgba);
    // (the large ones halved: he is drawn no finer)
    while (skin.width > 1024 && skin.height > 1 && skin.width % 2 == 0 && skin.height % 2 == 0)
    {
        const int w = skin.width / 2, h = skin.height / 2;
        for (int y = 0; y < h; y++)
        {
            for (int x = 0; x < w; x++)
            {
                for (int c = 0; c < 4; c++)
                {
                    const size_t a = (size_t(y) * 2 * skin.width + x * 2) * 4 + c, b = a + size_t(skin.width) * 4;
                    skin.rgba[(size_t(y) * w + x) * 4 + c] =
                        uint8_t((skin.rgba[a] + skin.rgba[a + 4] + skin.rgba[b] + skin.rgba[b + 4]) / 4);
                }
            }
        }
        skin.width = w, skin.height = h;
        skin.rgba.resize(size_t(w) * h * 4);
    }
    return skin;
}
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

bool Man::BodyMesh(SoldierPicture::Mesh& mesh)
{
    mesh = {};
    Shape* body = _shape ? _shape->Level(0) : nullptr;
    const Skeleton* skeleton = Type()->_moveType ? Type()->_moveType->GetSkeleton() : nullptr;
    if (!body || !skeleton || body->NPos() < 50)
    {
        return false;
    }
    const AnimationRTWeights& weights = Type()->GetWeights()[0];
    if (!weights.Data())
    {
        return false;
    }
    // (animated only for his face, his wounds and what is hidden; the points are
    // the model's own, standing straight)
    Animate(0);
    const int n = body->NPos();
    mesh.vertices.resize(n);
    Vector3 left = VZero, right = VZero;
    int lefts = 0, rights = 0;
    for (int i = 0; i < n; i++)
    {
        SoldierPicture::Vertex& v = mesh.vertices[i];
        v.u = body->U(i), v.v = body->V(i);
        const AnimationRTWeight& w = weights[i];
        float most = 0;
        for (int k = 0; k < w.Size(); k++)
        {
            Casualty::Place place;
            if (!Casualty::RegionOfBone(skeleton->GetBone(w[k].GetSel()), place))
            {
                continue;
            }
            const float part = w[k].GetWeight();
            if (part > most)
            {
                most = part;
                v.known = true;
                v.place = place;
            }
            v.arm += Casualty::IsArm(place.region) ? part : 0;
        }
        v.arm = std::min(v.arm, 1.0f);
        if (v.known && v.place.side == Casualty::Side::Left)
        {
            left += body->OrigPos(i);
            lefts++;
        }
        else if (v.known && v.place.side == Casualty::Side::Right)
        {
            right += body->OrigPos(i);
            rights++;
        }
    }
    // which way he faces: from his own left and right, never from the model's axes
    Vector3 across = lefts && rights ? right * (1.0f / rights) - left * (1.0f / lefts) : VZero;
    across[1] = 0;
    const bool whole = across.SquareSize() > 1e-6f;
    if (whole)
    {
        across.Normalize();
        const Vector3 front = across.CrossProduct(VUp);
        const auto seen = [&](Vector3Val p) { return SoldierPicture::Vec{-(p * across), -p.Y(), p * front}; };
        for (int i = 0; i < n; i++)
        {
            mesh.vertices[i].at = seen(body->OrigPos(i));
            mesh.vertices[i].normal = seen(body->OrigNorm(i));
        }
        std::map<const Texture*, int> skins;
        for (Offset o = body->BeginFaces(); o < body->EndFaces(); body->NextFace(o))
        {
            const Poly& face = body->Face(o);
            const Texture* texture = face.GetTexture();
            if (!texture || (face.Special() & (IsHidden | IsHiddenProxy)) || face.N() < 3)
            {
                continue;
            }
            bool his = false; // (a weapon on his back moves with no part of him)
            for (int k = 0; k < face.N(); k++)
            {
                his = his || mesh.vertices[face.GetVertex(k)].known;
            }
            if (!his)
            {
                continue;
            }
            const auto [it, fresh] = skins.try_emplace(texture, int(mesh.skins.size()));
            if (fresh)
            {
                mesh.skins.push_back(SkinOf(texture->Name()));
            }
            for (int k = 1; k + 1 < face.N(); k++)
            {
                mesh.triangles.push_back({{face.GetVertex(0), face.GetVertex(k), face.GetVertex(k + 1)}, it->second});
            }
        }
    }
    Deanimate(0);
    if (!whole || mesh.triangles.size() < 50 || !SoldierPicture::Normalize(mesh))
    {
        LOG_WARN(AI, "Casualty: no picture of {} ({} faces)", (const char*)GetDebugName(), mesh.triangles.size());
        return false;
    }
    SoldierPicture::LayArms(mesh);
    return true;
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

bool Man::IsEngineer() const
{
    if (_trainedEngineer)
    {
        return true;
    }
    const char* name = GetType()->GetName();
    const size_t n = name ? strlen(name) : 0;
    return n >= 5 && stricmp(name + n - 5, "Miner") == 0;
}

void Man::MakeMedic()
{
    _trainedMedic = true;
    _aidKitIssued = false; // (the bag in place of a soldier's own kit)
}

bool Man::Wound(const std::vector<Casualty::Strike>& strikes)
{
    if (strikes.empty() || !CanBeCasualty())
    {
        return false;
    }
    GameRolls rolls;
    _casualty = Casualty::State();
    for (const Casualty::Strike& strike : strikes)
    {
        Casualty::AddInjuries(_casualty, strike, rolls);
    }
    KeepAlive();
    GoDown(nullptr);
    LOG_INFO(AI, "Casualty: {} down with {} wounds (set up); {:.0f} min left", (const char*)GetDebugName(),
             _casualty.injuries.size(), Casualty::MinutesLeft(_casualty));
    return true;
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
