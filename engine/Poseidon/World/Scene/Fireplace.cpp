#include <Poseidon/World/Scene/Fireplace.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Random/randomGen.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/Game/UiActions.hpp>
#include <Poseidon/UI/Locale/StringtableExt.hpp>
#include <Poseidon/Network/Network.hpp>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/platform.hpp>

namespace Poseidon
{
DEFINE_CASTING(Fireplace)

Fireplace::Fireplace(VehicleType* type) : VehicleWithAI(type)
{
    _burning = false;

    const ParamEntry& cls = *type->_par;
    _smoke.Load(cls >> "Smoke");
    EffectTuning::TuneSmokeColumn(_smoke, EffectTuning::CampfireSmoke); // (the owner 12-09)

    _light = new LightPointOnVehicle(this, VZero);
    _light->Switch(_burning);
    _light->Load(cls >> "Light");
    _lightColor = _light->GetDiffuse();
    GLOB_SCENE->AddLight(_light);

    RString sound = cls >> "sound";
    _sound = new SoundObject(sound, this, true);
}

void Fireplace::Simulate(float deltaT, SimulationImportance prec)
{
    if (_burning)
    {
        Vector3 position = Position();
        float fade = GRandGen.PlusMinus(0.8, 0.2);
        if (_light)
        {
            _light->Switch(true);
            _light->SetDiffuse(_lightColor * fade);
            position = _light->Transform().Position();
        }
        _smoke.Simulate(position, Speed(), deltaT, prec);
        Flames(deltaT);
        if (_sound)
        {
            _sound->Pause(false);
            _sound->Simulate(deltaT, prec);
        }
    }
    else
    {
        if (_light)
        {
            _light->Switch(false);
        }
        for (float& t : _flameTime)
        {
            t = 0; // (lit again: its flames at once)
        }
        if (_sound)
        {
            _sound->Pause();
            _sound->Simulate(deltaT, prec);
        }
    }

    base::Simulate(deltaT, prec);
}


// A lit fire's flames: a few large ones, each burning on its own spot on the
// logs for as long as the fire does, never wandering or rising. The fire set's
// flame sheet is a seamless loop whose flame keeps its base where it is, so a
// flame plays it round and round by the clock; the puff showing it is
// renewed now and then, the next fading in over the last as it fades out on
// the same frame, so the flame burns on unbroken (the owner 12-02, 12-03)
void Fireplace::Flames(float deltaT)
{
    static CloudletSource* flames = nullptr;
    // (each puff: 1 s in, 3 s, 1 s out; the next 4 s on)
    constexpr float FadeIn = 1.0f, Live = 3.0f, FadeOut = 1.0f;
    if (!flames && GLOB_SCENE && GLOB_SCENE->Preloaded(CloudletFire))
    {
        flames = new CloudletSource(GLOB_SCENE->Preloaded(CloudletFire)); // (never freed, as the others)
        flames->ResetTemperatureTable();
        flames->SetColor(EffectTuning::EmberColor);
        flames->SetTimes(Live, Live);
        flames->SetFades(0.01f, FadeIn, FadeOut);
        flames->SetGrowFrom(1.0f);
        flames->SetClimbRate(0.0f, 0.0f, 0.0f);
    }
    if (!flames)
    {
        return;
    }
    // (a little softer than the fire set's white-hot core, redder; the owner 12-03)
    flames->SetAlpha(EffectTuning::EmberAlpha * 0.8f);
    flames->SetColor(Color(1.0f, 0.5f, 0.18f));
    // this fire's spots: a big flame in the middle, two smaller beside it,
    // turned its own way (by where it is kept, the same every frame)
    const auto id = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this) >> 4);
    const float turn = static_cast<float>((id * 2654435761u) % 6283u) * 0.001f;
    struct Spot
    {
        float r, a, size, period, offset;
    };
    const Spot spots[FlameSlots] = {{0.0f, 0.0f, 0.5f, 4.0f, 0.0f},
                                    {0.15f, turn, 0.42f, 4.6f, 0.37f},
                                    {0.13f, turn + 2.6f, 0.38f, 3.6f, 0.71f}};
    for (int k = 0; k < FlameSlots; k++)
    {
        _flameTime[k] -= deltaT;
        if (_flameTime[k] > 0)
        {
            continue;
        }
        _flameTime[k] = FadeIn + Live;
        const Spot& spot = spots[k];
        flames->SetSize(spot.size);
        const Vector3 at = Position() + Vector3(std::sin(spot.a) * spot.r, 0, std::cos(spot.a) * spot.r);
        // (its base, not its middle, on the fire: drawn `size` either side)
        Cloudlet* flame = flames->Drop(at + VUp * spot.size, VZero);
        flame->SetSideSpeed(0, 0, 0, 0);
        flame->SetClimbRate(0, 0, 0);
        flame->SetSpeed(VZero);
        flame->SetExact(true);
        // (its sheet round and round by the clock: the next puff on its spot
        // showing the same frame as the one it takes over from)
        flame->SetFlipbookLoop(spot.period, spot.offset + static_cast<float>(id % 97u) * 0.01f);
        GLOB_WORLD->AddCloudlet(flame);
    }
}
bool Fireplace::IsAnimated(int level) const
{
    return Object::IsAnimated(level);
}
bool Fireplace::IsAnimatedShadow(int level) const
{
    return Object::IsAnimatedShadow(level);
}
void Fireplace::Animate(int level)
{
    Object::Animate(level);
}
void Fireplace::Deanimate(int level)
{
    Object::Deanimate(level);
}

void Fireplace::Sound(bool inside, float deltaT) {}

void Fireplace::UnloadSound() {}

LSError Fireplace::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("burning", _burning, 1, false))
    return LSOK;
}

NetworkMessageType Fireplace::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCUpdateGeneric:
            return NMTUpdateFireplace;
        default:
            return base::GetNMType(cls);
    }
}

class IndicesUpdateFireplace : public IndicesUpdateVehicleAI
{
    typedef IndicesUpdateVehicleAI base;

  public:
    int burning;

    IndicesUpdateFireplace();
    NetworkMessageIndices* Clone() const override { return new IndicesUpdateFireplace; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesUpdateFireplace::IndicesUpdateFireplace()
{
    burning = -1;
}

void IndicesUpdateFireplace::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(burning)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesUpdateFireplace()
{
    using namespace Poseidon;
    return new IndicesUpdateFireplace();
}
namespace Poseidon
{

NetworkMessageFormat& Fireplace::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    switch (cls)
    {
        case NMCUpdateGeneric:
            base::CreateFormat(cls, format);

            format.Add("burning", NDTBool, NCTNone, DEFVALUE(bool, false), DOC_MSG("Fire is burning"), ET_NOT_EQUAL,
                       ERR_COEF_MODE);

            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

TMError Fireplace::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCUpdateGeneric:
            TMCHECK(base::TransferMsg(ctx))
            {
                PoseidonAssert(dynamic_cast<const IndicesUpdateFireplace*>(ctx.GetIndices()))
                    const IndicesUpdateFireplace* indices =
                        static_cast<const IndicesUpdateFireplace*>(ctx.GetIndices());

                ITRANSF(burning)
            }
            break;
        default:
            return base::TransferMsg(ctx);
    }
    return TMOK;
}

float Fireplace::CalculateError(NetworkMessageContext& ctx)
{
    float error = 0;
    switch (ctx.GetClass())
    {
        case NMCUpdateGeneric:
            error += base::CalculateError(ctx);
            {
                PoseidonAssert(dynamic_cast<const IndicesUpdateFireplace*>(ctx.GetIndices()))
                    const IndicesUpdateFireplace* indices =
                        static_cast<const IndicesUpdateFireplace*>(ctx.GetIndices());

                ICALCERR_NEQ(bool, burning, ERR_COEF_MODE)
            }
            break;
        default:
            error += base::CalculateError(ctx);
            break;
    }
    DoAssert(_finite(error));
    return error;
}

void Fireplace::GetActions(UIActions& actions, AIUnit* unit, bool now)
{
    base::GetActions(actions, unit, now);
    if (!unit)
    {
        return;
    }

    if (unit->IsFreeSoldier())
    {
        Person* person = unit->GetPerson();
        if (person->CheckActionProcessing(ATFireInflame, unit))
        {
            return;
        }
        if (person->CheckActionProcessing(ATFirePutDown, unit))
        {
            return;
        }
        if (now)
        {
            float dist2 = Position().Distance2(person->Position());
            if (dist2 > Square(5))
            {
                return;
            }

            Vector3Val relPos = person->PositionWorldToModel(Position());
            if (relPos.Z() <= 0)
            {
                return;
            }
        }
        if (_burning)
        {
            actions.Add(ATFirePutDown, this, 0.99, 0, true, true);
        }
        else
        {
            actions.Add(ATFireInflame, this, 0.99, 0, true, true);
        }
    }
}

RString Fireplace::GetActionName(const UIAction& action)
{
    switch (action.type)
    {
        case ATFireInflame:
            return LocalizeString(IDS_ACTION_FIRE_INFLAME);
        case ATFirePutDown:
            return LocalizeString(IDS_ACTION_FIRE_PUT_DOWN);
    }
    return base::GetActionName(action);
}

void Fireplace::PerformAction(const UIAction& action, AIUnit* unit)
{
    switch (action.type)
    {
        case ATFireInflame:
            if (IsLocal())
            {
                Inflame(true);
            }
            else
            {
                GetNetworkManager().AskForInflameFire(this, true);
            }
            return;
        case ATFirePutDown:
            if (IsLocal())
            {
                Inflame(false);
            }
            else
            {
                GetNetworkManager().AskForInflameFire(this, false);
            }
            return;
    }
    base::PerformAction(action, unit);
}

} // namespace Poseidon
