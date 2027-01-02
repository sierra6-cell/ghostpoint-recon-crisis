#include <algorithm>
#include <Poseidon/Core/Application.hpp>
#include <Poseidon/Core/Config/EngineConfig.hpp>
#include <Poseidon/Core/Config/UserConfig.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Graphics/Rendering/Effects/HeatHaze.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Random/randomGen.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/AI/VehicleAI.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/World/Entities/Vehicles/Transport.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/Helicopter.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/Foundation/Containers/StaticArray.hpp>
#include <Poseidon/Network/Network.hpp>
#include <Poseidon/Graphics/Textures/TexturePreload.hpp>
#include <Poseidon/Graphics/Rendering/Draw/SpecLods.hpp>
#include <Poseidon/World/Scene/ObjLine.hpp>

#include <Poseidon/Foundation/Enums/EnumNames.hpp>

#include <Poseidon/IO/Streams/QBStream.hpp>
#include <Poseidon/Game/Commands/GameStateExt.hpp>
#include <float.h>
#include <stdint.h>
#include <cmath>
#include <map>
#include <vector>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Containers/StreamArray.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Math/MathOpt.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <cstring>

using namespace Poseidon;
namespace Poseidon
{
RString GetMissionDirectory();
}

using Poseidon::Foundation::EnumName;

#if _ENABLE_CHEATS
#define ARROWS 1
#else
#define ARROWS 0
#endif

DEFINE_FAST_ALLOCATOR(Shot)
DEFINE_CASTING(Shot)

Shot::Shot(EntityAI* parent, const AmmoType* type) : base(type->GetShape(), type, -1), _parent(parent)
{
    if (type->GetShape() == nullptr)
    {
        Fail("No shape");
        LOG_DEBUG(Physics, "Type {}", (const char*)type->GetName());
    }
    _timeToLive = 10.0;
    // (a missile flying longer than that: its ammunition's timeToLive, the TOW's
    // 25 s, the Malyutka's 30)
    if (const ParamEntry* life = type->GetParamEntry().FindEntry("timeToLive"))
    {
        _timeToLive = std::max(static_cast<float>(*life), 1.0f);
    }
    SetSimulationPrecision(type->simulationStep);
    // (the player's own heavy weapon: the view shakes)
    if (parent && GWorld)
    {
        GWorld->ShakeFromShot(parent, type);
    }
    // (a guided missile kept by its vehicle while it flies: the AH-1F's display)
    if (Transport* vehicle = dyn_cast<Transport>(parent))
    {
        vehicle->NoteShot(this, type);
    }
}

void Shot::SetParent(EntityAI* parent)
{
    _parent = parent;
}

#ifdef NDEBUG
bool Shot::Invisible() const
{
    return _speed.Distance2(GLOB_SCENE->GetCamera()->Speed()) > Square(400);
}
#endif

void Shot::Sound(bool inside, float deltaT)
{
    const SoundPars& sound = Type()->_soundFly;
    if (!_sound && sound.name.GetLength() > 0)
    {
        _sound = GSoundScene->OpenAndPlay(sound.name, Position(), Speed());
    }
    if (_sound)
    {
        const Camera& camera = *GLOB_SCENE->GetCamera();
        Vector3 posToCamera = camera.Position() - Position();
        float speedCoef = 1;
        _sound->SetVolume(sound.vol * speedCoef, sound.freq);
        _sound->SetPosition(Position(), Speed());
    }
}

void Shot::UnloadSound()
{
    _sound.Free();
}

LSError Shot::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.SerializeRef("Parent", _parent, 1))
    return LSOK;
}

NetworkMessageType Shot::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCCreate:
            return NMTCreateShot;
        case NMCUpdateGeneric:
        case NMCUpdateDammage:
        case NMCUpdatePosition:
            return NMTNone;
        default:
            return base::GetNMType(cls);
    }
}

class IndicesCreateShot : public IndicesCreateVehicle
{
    typedef IndicesCreateVehicle base;

  public:
    int parent;
    int timeToLive;
    int createPos;
    int createSpeed;
    int createOrient;

    IndicesCreateShot();
    NetworkMessageIndices* Clone() const override { return new IndicesCreateShot; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesCreateShot::IndicesCreateShot()
{
    parent = -1;
    timeToLive = -1;
    createPos = -1;
    createSpeed = -1;
    createOrient = -1;
}

void IndicesCreateShot::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(parent)
    SCAN(timeToLive)
    SCAN(createPos)
    SCAN(createSpeed)
    SCAN(createOrient)
}

NetworkMessageIndices* GetIndicesCreateShot()
{
    return new IndicesCreateShot();
}

class IndicesUpdateShot : public IndicesUpdateVehicle
{
    typedef IndicesUpdateVehicle base;

  public:
    IndicesUpdateShot();
    NetworkMessageIndices* Clone() const override { return new IndicesUpdateShot; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesUpdateShot::IndicesUpdateShot() = default;

void IndicesUpdateShot::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);
}

NetworkMessageIndices* GetIndicesUpdateShot()
{
    return new IndicesUpdateShot();
}

NetworkMessageFormat& Shot::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    Vector3 temp = VZero;
    Matrix3 tempM = M3Identity;
    switch (cls)
    {
        case NMCCreate:
            base::CreateFormat(cls, format);
            format.Add("parent", NDTRef, NCTNone, DEFVALUENULL, DOC_MSG("Owner of shot"));
            format.Add("timeToLive", NDTFloat, NCTNone, DEFVALUE(float, 10), DOC_MSG("Time to live (in seconds)"));
            format.Add("createPos", NDTVector, NCTNone, DEFVALUE(Vector3, temp), DOC_MSG("Initial position"));
            format.Add("createSpeed", NDTVector, NCTNone, DEFVALUE(Vector3, temp), DOC_MSG("Initial speed"));
            format.Add("createOrient", NDTMatrix, NCTMatrixOrientation, DEFVALUE(Matrix3, tempM),
                       DOC_MSG("Initial orientation"));
            break;
        case NMCUpdateGeneric:
            base::CreateFormat(cls, format);
            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

Shot* Shot::CreateObject(NetworkMessageContext& ctx)
{
    base* veh = base::CreateObject(ctx);
    Shot* shot = dyn_cast<Shot>(veh);
    if (!shot)
    {
        return nullptr;
    }

    if (shot->TransferMsg(ctx) != TMOK)
    {
        return nullptr;
    }
    return shot;
}

TMError Shot::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCCreate:
            if (ctx.IsSending())
            {
                TMCHECK(base::TransferMsg(ctx))
            }
            {
                PoseidonAssert(dynamic_cast<const IndicesCreateShot*>(ctx.GetIndices()))
                    const IndicesCreateShot* indices = static_cast<const IndicesCreateShot*>(ctx.GetIndices());

                ITRANSF_REF(parent)
                ITRANSF(timeToLive)
                TMCHECK(ctx.IdxTransfer(indices->createSpeed, _speed))
                if (ctx.IsSending())
                {
                    Vector3 pos = Position();
                    Matrix3 orient = Orientation();
                    TMCHECK(ctx.IdxTransfer(indices->createPos, pos))
                    TMCHECK(ctx.IdxTransfer(indices->createOrient, orient))
                }
                else
                {
                    Vector3 pos;
                    Matrix3 orient;
                    pos.Init();
                    TMCHECK(ctx.IdxTransfer(indices->createPos, pos))
                    TMCHECK(ctx.IdxTransfer(indices->createOrient, orient))
                    SetPosition(pos);
                    SetOrientation(orient);
                }
            }
            break;
        case NMCUpdateGeneric:
            TMCHECK(base::TransferMsg(ctx))
            break;
        default:
            TMCHECK(base::TransferMsg(ctx))
            break;
    }
    return TMOK;
}

float Shot::CalculateError(NetworkMessageContext& ctx)
{
    return base::CalculateError(ctx);
}

float Shot::GetMaxPredictionTime(NetworkMessageContext& ctx) const
{
    // no position updates are sent for shots, so long prediction is necessary
    return 100;
}

template <>
const EnumName* Poseidon::Foundation::GetEnumNames(Missile::EngineState dummy)
{
    static const EnumName EngineStateNames[] = {EnumName(Missile::Init, "INIT"), EnumName(Missile::Thrust, "THRUST"),
                                                EnumName(Missile::Fly, "FLY"), EnumName()};
    return EngineStateNames;
}

template <>
const EnumName* Poseidon::Foundation::GetEnumNames(Missile::LockState dummy)
{
    static const EnumName LockStateNames[] = {EnumName(Missile::Locked, "LOCKED"), EnumName(Missile::Lost, "LOST"),
                                              EnumName()};
    return LockStateNames;
}

LSError Missile::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.SerializeRef("Target", _target, 1))
    PARAM_CHECK(ar.Serialize("thrust", _thrust, 1))
    PARAM_CHECK(ar.SerializeEnum("engine", _engine, 1))
    PARAM_CHECK(ar.SerializeEnum("lock", _lock, 1))
    return LSOK;
}

NetworkMessageType Missile::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCCreate:
            return NMTCreateShot;
        case NMCUpdateGeneric:
        case NMCUpdateDammage:
            return base::GetNMType(cls);
        case NMCUpdatePosition:
            return Entity::GetNMType(cls);
        default:
            return base::GetNMType(cls);
    }
}

float Missile::CalculateError(NetworkMessageContext& ctx)
{
    return base::CalculateError(ctx);
}

float Missile::GetMaxPredictionTime(NetworkMessageContext& ctx) const
{
    return 100;
}

const float MinExplosion = 0.25;
// A round's dust and smoke thrown up where it bursts (config burstDust: a
// smoke round's class, put down there for its smokeTime): a mortar bomb's,
// seen from afar.
static void SpawnBurstDust(EntityAI* parent, const AmmoType* type, Vector3Par pos)
{
    const ParamEntry* dust = type ? type->GetParamEntry().FindEntry("burstDust") : nullptr;
    if (!dust || !GLandscape)
    {
        return;
    }
    Ref<VehicleNonAIType> t = VehicleTypes.New(RStringB(*dust));
    const AmmoType* cloud = dynamic_cast<AmmoType*>(t.GetRef());
    Shot* puff = cloud ? NewShot(parent, cloud, nullptr) : nullptr;
    if (std::getenv("GPDBG_SHOT"))
    {
        LOG_INFO(AI, "GPDBG burst dust {} ({})", static_cast<const char*>(RStringB(*dust)), puff ? "made" : "failed");
    }
    if (!puff)
    {
        return;
    }
    Matrix4 at(MIdentity);
    at.SetPosition(Vector3(pos.X(), GLandscape->SurfaceYAboveWater(pos.X(), pos.Z()) + 0.2f, pos.Z()));
    puff->SetTransform(at);
    puff->SetSpeed(VZero);
    GLOB_WORLD->AddFastVehicle(puff);
    // (a shell's burst kicking dust up all round it, not at its middle alone:
    // burstDustRing, its count and radius; the owner 11-22, the artillery's)
    const ParamEntry& par = type->GetParamEntry();
    const ParamEntry* ring = par.FindEntry("burstDustRing");
    if (!ring)
    {
        return;
    }
    Ref<VehicleNonAIType> rt = VehicleTypes.New(RStringB(*ring));
    const AmmoType* ringCloud = dynamic_cast<AmmoType*>(rt.GetRef());
    const int count = par.FindEntry("burstDustRingCount") ? static_cast<int>(par >> "burstDustRingCount") : 8;
    const float radius = par.FindEntry("burstDustRingRadius") ? static_cast<float>(par >> "burstDustRingRadius") : 6.0f;
    if (std::getenv("GPDBG_SHOT"))
    {
        LOG_INFO(AI, "GPDBG burst dust ring {} x{} r{:.0f} ({})", static_cast<const char*>(RStringB(*ring)), count, radius,
                 ringCloud ? "made" : "failed");
    }
    for (int i = 0; ringCloud && i < count; i++)
    {
        const float a = 6.2831853f * (i + GRandGen.RandomValue() * 0.6f) / count;
        const float r = radius * (0.6f + 0.5f * GRandGen.RandomValue());
        const float x = pos.X() + std::cos(a) * r, z = pos.Z() + std::sin(a) * r;
        Shot* side = NewShot(parent, ringCloud, nullptr);
        if (!side)
        {
            continue;
        }
        Matrix4 where(MIdentity);
        where.SetPosition(Vector3(x, GLandscape->SurfaceYAboveWater(x, z) + 0.2f, z));
        side->SetTransform(where);
        side->SetSpeed(VZero);
        GLOB_WORLD->AddFastVehicle(side);
    }
}
const float MaxExplosion = 1;

DEFINE_FAST_ALLOCATOR(PipeBomb)
DEFINE_CASTING(PipeBomb)

PipeBomb::PipeBomb(EntityAI* parent, const AmmoType* type) : Shot(parent, type)
{
    _explosion = false;
    _timeToLive = FLT_MAX;
}

void PipeBomb::Simulate(float deltaT, SimulationImportance prec)
{
    _timeToLive -= deltaT;
    if (IsLocal() && (_explosion || _timeToLive < 0))
    {
        if (Type()->explosive)
        {
            float size = Type()->hit * 0.003;
            saturate(size, MinExplosion, MaxExplosion);
            Explosion* explosion = new Explosion(nullptr, _parent, size);
            explosion->SetPosition(Position());
            GLOB_WORLD->AddAnimal(explosion);
            GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
        }
        GLandscape->ExplosionDammage(_parent, this, nullptr, Position(), VUp, Type());
        _delete = true;
    }
}

DEFINE_FAST_ALLOCATOR(TimeBomb)
DEFINE_CASTING(TimeBomb)

TimeBomb::TimeBomb(EntityAI* parent, const AmmoType* type) : Shot(parent, type)
{
    _timeToLive = 20;
}

void TimeBomb::Simulate(float deltaT, SimulationImportance prec)
{
    _timeToLive -= deltaT;
    if (IsLocal() && _timeToLive < 0)
    {
        if (Type()->explosive)
        {
            float size = Type()->hit * 0.003;
            saturate(size, MinExplosion, MaxExplosion);
            Explosion* explosion = new Explosion(nullptr, _parent, size);
            explosion->SetPosition(Position());
            GLOB_WORLD->AddAnimal(explosion);
            GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
        }
        GLandscape->ExplosionDammage(_parent, this, nullptr, Position(), VUp, Type());
        _delete = true;
    }
}

DEFINE_FAST_ALLOCATOR(Mine)
DEFINE_CASTING(Mine)

Mine::Mine(EntityAI* parent, const AmmoType* type) : Shot(parent, type)
{
    _timeToLive = GRandGen.PlusMinus(0.5, 0.1);
    {
        const ParamEntry& pars = _type->GetParamEntry();
        const ParamEntry* entry = pars.FindEntry("activationTime");
        if (entry)
        {
            const float activationTime = *entry;
            if (activationTime >= 0)
            {
                _timeToLive = GRandGen.PlusMinus(activationTime + 0.2, 0.1);
            }
        }
    }
    _active = true;
}

void Mine::Simulate(float deltaT, SimulationImportance prec)
{
    if (!_active)
    {
        // tilt aside to indicate mine is no longer active
        float bank = DirectionAside().Y();
        float bankWanted = 0.5;
        if (bank >= bankWanted)
        {
            return;
        }
        float delta = bankWanted - bank;
        saturate(delta, -deltaT * 0.5f, +deltaT * 0.5f);
        Matrix3 rotZ(MRotationZ, delta);

        Matrix3 newOrient = Orientation() * rotZ;
        SetOrientation(newOrient);
        return;
    }

    _timeToLive -= deltaT;
    if (IsLocal() && _timeToLive < 0)
    {
        float activationMass = 10000.0;
        {
            const ParamEntry& pars = _type->GetParamEntry();
            const ParamEntry* entry = pars.FindEntry("activationMass");
            if (entry)
            {
                activationMass = *entry;
            }
        }
        float activationDistance = Square(6.0);
        {
            // activationDistance config value is the square of the actual distance
            const ParamEntry& pars = _type->GetParamEntry();
            const ParamEntry* entry = pars.FindEntry("activationDistance");
            if (entry)
            {
                activationDistance = *entry;
            }
        }

        bool found = false;
        for (int i = 0; i < GWorld->NVehicles(); i++)
        {
            Vehicle* veh = GWorld->GetVehicle(i);
            if (!veh)
            {
                continue;
            }
            if (veh->GetMass() < activationMass)
            {
                continue;
            }
            if (Position().Distance2(veh->Position()) > activationDistance)
            {
                continue;
            }
            found = true;
            break;
        }
        if (found)
        {
            if (Type()->explosive)
            {
                float size = Type()->hit * 0.003;
                saturate(size, MinExplosion, MaxExplosion);
                Explosion* explosion = new Explosion(nullptr, _parent, size);
                explosion->SetPosition(Position());
                GLOB_WORLD->AddAnimal(explosion);
                GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
            }
            GLandscape->ExplosionDammage(_parent, this, nullptr, Position(), VUp, Type());
            _delete = true;
        }
        else
        {
            _timeToLive = GRandGen.PlusMinus(0.5, 0.1);
        }
    }
}

LSError Mine::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("active", _active, 1, true))
    return LSOK;
}

NetworkMessageType Mine::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCCreate:
            return NMTCreateShot;
        case NMCUpdateGeneric:
            return NMTUpdateMine;
        case NMCUpdateDammage:
        case NMCUpdatePosition:
            return NMTNone;
        default:
            return base::GetNMType(cls);
    }
}

class IndicesUpdateMine : public IndicesUpdateShot
{
    typedef IndicesUpdateShot base;

  public:
    int active;

    IndicesUpdateMine();
    NetworkMessageIndices* Clone() const override { return new IndicesUpdateMine; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesUpdateMine::IndicesUpdateMine()
{
    active = -1;
}

void IndicesUpdateMine::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);
    SCAN(active)
}

NetworkMessageIndices* GetIndicesUpdateMine()
{
    return new IndicesUpdateMine();
}

NetworkMessageFormat& Mine::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    switch (cls)
    {
        case NMCUpdateGeneric:
            base::CreateFormat(cls, format);
            format.Add("active", NDTBool, NCTNone, DEFVALUE(bool, true), DOC_MSG("Mine is active (can explode)"),
                       ET_ABS_DIF, ERR_COEF_MODE);
            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

TMError Mine::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCUpdateGeneric:
            TMCHECK(base::TransferMsg(ctx))
            {
                PoseidonAssert(dynamic_cast<const IndicesUpdateMine*>(ctx.GetIndices()))
                    const IndicesUpdateMine* indices = static_cast<const IndicesUpdateMine*>(ctx.GetIndices());
                ITRANSF(active)
            }
            break;
        default:
            TMCHECK(base::TransferMsg(ctx))
            break;
    }
    return TMOK;
}

float Mine::CalculateError(NetworkMessageContext& ctx)
{
    float error = 0;
    switch (ctx.GetClass())
    {
        case NMCUpdateGeneric:
            error += base::CalculateError(ctx);
            {
                PoseidonAssert(dynamic_cast<const IndicesUpdateMine*>(ctx.GetIndices()))
                    const IndicesUpdateMine* indices = static_cast<const IndicesUpdateMine*>(ctx.GetIndices());

                ICALCERR_NEQ(bool, active, ERR_COEF_MODE)
            }
            break;
        default:
            error += base::CalculateError(ctx);
            break;
    }
    return error;
}

DEFINE_FAST_ALLOCATOR(ShotShell)
DEFINE_CASTING(ShotShell)

ShotShell::ShotShell(EntityAI* parent, const AmmoType* type) : base(parent, type)
{
    _initDelay = type->initTime;

    _timeToLive = 20.0;
    _airFriction = -0.0005;

    _coefGravity = 1;

    const ParamEntry& pars = type->GetParamEntry();
    const ParamEntry* entry = pars.FindEntry("coefGravity");
    if (entry)
    {
        _coefGravity = *entry;
    }

    if (const ParamEntry* penetration = pars.FindEntry("penetration"))
    {
        _penetration = *penetration;
    }
    // armDistance[]={min, max}: each fuze arms somewhere between (a real one's spread)
    if (const ParamEntry* arm = pars.FindEntry("armDistance"))
    {
        if (arm->IsArray() && arm->GetSize() >= 2)
        {
            const float lo = (*arm)[0];
            const float hi = (*arm)[1];
            _armDistance = lo + (hi - lo) * GRandGen.RandomValue();
        }
        else if (!arm->IsArray())
        {
            _armDistance = *arm;
        }
    }

    // support assigning timeToLive attribute in config
    // only support edit shell's as in 2.01. Extend this for other simulations if necessary
    {
        const ParamEntry* entry = pars.FindEntry("timeToLive");
        if (entry)
        {
            _timeToLive = *entry;
        }
    }

    // a hand grenade's fuse (the owner 12-05: M67 4-5 s, RGD-5 / F-1 3.2-4 s)
    {
        const ParamEntry* fuse = pars.FindEntry("fuseTime");
        if (parent && parent->GetTargetSide() != TWest)
        {
            if (const ParamEntry* east = pars.FindEntry("fuseTimeEast"))
            {
                fuse = east;
            }
        }
        if (fuse && fuse->IsArray() && fuse->GetSize() >= 2)
        {
            const float lo = (*fuse)[0];
            const float hi = (*fuse)[1];
            _fuse = lo + (hi - lo) * GRandGen.RandomValue();
        }
        else if (fuse && !fuse->IsArray())
        {
            _fuse = *fuse;
        }
    }
}

void ShotShell::Bounce(Vector3Par normal)
{
    // the part into the surface turned back at a third, the rest slowed by half
    const float into = _speed.DotProduct(normal);
    Vector3 along = _speed - normal * into;
    _speed = along * 0.5f - normal * (into * 0.3f);
    if (into > 0)
    {
        _speed = along * 0.5f + normal * (into * 0.3f); // (already leaving it)
    }
    if (_speed.SquareSize() < Square(0.6f))
    {
        _speed = VZero;
        _resting = true;
    }
}

void ShotShell::FuseBurst(Vector3Par pos)
{
    if (IsLocal())
    {
        float size = Type()->hit * 0.003;
        saturate(size, MinExplosion, MaxExplosion);
        Explosion* explosion = new Explosion(nullptr, _parent, size);
        explosion->SetBig(BigBlast());
        explosion->SetPosition(pos);
        GLOB_WORLD->AddAnimal(explosion);
        GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
        SpawnBurstDust(_parent, Type(), pos);
        NotePlayerImpact(_parent, pos);
        GLandscape->ExplosionDammage(_parent, this, nullptr, pos, VUp, Type());
    }
    _delete = true;
}

bool ShotShell::Invisible() const
{
    if (_initDelay > 0)
    {
        return true;
    }
    return base::Invisible();
}

void ShotShell::Sound(bool inside, float deltaT)
{
    if (_initDelay > 0)
    {
        return;
    }
    base::Sound(inside, deltaT);
}

namespace
{
// A heavy round striking metal: a burst of sparks thrown back off it.
void SparkBurst(Vector3Par pos, Vector3Par travel, float count)
{
    // (never freed: a static source would outlive the renderer at exit)
    static CloudletSource* sparks = nullptr;
    if (!sparks)
    {
        sparks = new CloudletSource();
        sparks->Load(Pars >> "CfgCloudlets" >> "Explosion");
        EffectTuning::SetupSparks(*sparks);
        sparks->SetSize(EffectTuning::HitSparkSize);
        sparks->SetTimes(EffectTuning::HitSparkTime, 0.1f);
        // (a hit's sparks cool fast: yellow to red in their third of a second)
        if (GRParticleShape("spark"))
        {
            sparks->SetTemperatures(2500.0f, -5000.0f);
        }
    }
    const Vector3 back = travel.SquareSize() > 1e-6f ? -travel.Normalized() : VUp;
    const int n = toInt(EffectTuning::HitSparkCount * count);
    for (int i = 0; i < n; i++)
    {
        Vector3 dir = back + Vector3(GRandGen.RandomValue() * 2 - 1, GRandGen.RandomValue() * 2 - 1,
                                     GRandGen.RandomValue() * 2 - 1);
        dir.Normalize();
        const float speed = EffectTuning::HitSparkSpeedMin +
                            (EffectTuning::HitSparkSpeedMax - EffectTuning::HitSparkSpeedMin) * GRandGen.RandomValue();
        GLOB_WORLD->AddCloudlet(sparks->Drop(pos, dir * speed));
    }
}

// A vehicle's armour where a round travelling `modelDir` (model space) strikes
// it, in mm of steel: CfgGRArmor >> <its class, or the nearest base listed> >>
// armor[] = {front, sides, rear, top}; else its config armour / 10. Against a
// shaped charge (`heat`) its armorHeat[] where it has one (composite armour
// stops a jet better than a rod).
float FaceArmor(const EntityAI* vehicle, Vector3Par modelDir, bool heat = false)
{
    const ParamEntry* table = Pars.FindEntry("CfgGRArmor");
    const ParamEntry* faces = nullptr;
    const ParamClass* vehicles = (Pars >> "CfgVehicles").GetClassInterface();
    const ParamClass* cls = vehicle->GetType()->GetParamEntry().GetClassInterface();
    for (int guard = 0; table && cls && !faces && guard < 32; guard++)
    {
        if (const ParamEntry* entry = table->FindEntry(cls->GetName()); entry && entry->FindEntry("armor"))
        {
            faces = entry->FindEntry("armor");
            if (const ParamEntry* jet = entry->FindEntry("armorHeat"); heat && jet && jet->GetSize() >= 4)
            {
                faces = jet;
            }
        }
        const char* base = cls->GetBaseName();
        cls = base && vehicles ? vehicles->GetClass(base) : nullptr;
    }
    if (!faces || faces->GetSize() < 4)
    {
        return vehicle->GetType()->GetArmor() / 10;
    }
    // the face it comes in by: from above when falling steeply onto it, else
    // the side or the end it is travelling across or along
    int face;
    if (modelDir.Y() < -EffectTuning::ArmorTopAngle)
    {
        face = 3;
    }
    else if (fabs(modelDir.X()) > fabs(modelDir.Z()))
    {
        face = 1;
    }
    else
    {
        face = modelDir.Z() < 0 ? 0 : 2; // (travelling backwards along it: its front)
    }
    return (*faces)[face];
}

// A vehicle type's hit points as boxes (model space) round their points in the
// hitpoints LOD, those a round inside can strike: not the hull, which is the
// whole of it; an engine stops the round.
struct HitBox
{
    int index;
    Vector3 min, max;
    bool engine;
    bool rotor = false; // (a helicopter's main or tail one)
};
const std::vector<HitBox>& HitBoxes(const EntityAI* vehicle)
{
    // (never freed, like the other caches outliving the renderer)
    static auto& cache = *new std::map<const EntityAIType*, std::vector<HitBox>>;
    const EntityAIType* type = vehicle->GetType();
    auto found = cache.find(type);
    if (found != cache.end())
    {
        return found->second;
    }
    std::vector<HitBox>& boxes = cache[type];
    Shape* hitpoints = vehicle->GetShape() ? vehicle->GetShape()->HitpointsLevel() : nullptr;
    const HitPointList& list = type->GetHitPoints();
    for (int i = 0; hitpoints && i < list.Size(); i++)
    {
        const int selection = list[i]->GetSelection();
        if (selection < 0)
        {
            continue;
        }
        const NamedSelection& sel = hitpoints->NamedSel(selection);
        RString name = sel.Name();
        name.Lower();
        const char* n = name;
        if (sel.Size() == 0 || strstr(n, "telo") || strstr(n, "hull") || strstr(n, "body"))
        {
            continue;
        }
        HitBox box{i, hitpoints->Pos(sel[0]), hitpoints->Pos(sel[0]), strstr(n, "motor") || strstr(n, "engine"),
                   strstr(n, "vrtule") != nullptr};
        for (int p = 1; p < sel.Size(); p++)
        {
            const Vector3 at = hitpoints->Pos(sel[p]);
            box.min = Vector3(floatMin(box.min.X(), at.X()), floatMin(box.min.Y(), at.Y()), floatMin(box.min.Z(), at.Z()));
            box.max = Vector3(floatMax(box.max.X(), at.X()), floatMax(box.max.Y(), at.Y()), floatMax(box.max.Z(), at.Z()));
        }
        const Vector3 pad(EffectTuning::HitBoxPad, EffectTuning::HitBoxPad, EffectTuning::HitBoxPad);
        box.min -= pad;
        box.max += pad;
        boxes.push_back(box);
    }
    return boxes;
}

// Where the segment from `from` along `dir` (unit) enters `box`, in metres
// along it (< 0: it misses).
float EnterBox(Vector3Par from, Vector3Par dir, Vector3Par min, Vector3Par max, float length)
{
    float t0 = 0, t1 = length;
    for (int k = 0; k < 3; k++)
    {
        if (fabs(dir[k]) < 1e-6f)
        {
            if (from[k] < min[k] || from[k] > max[k])
            {
                return -1;
            }
            continue;
        }
        float a = (min[k] - from[k]) / dir[k], b = (max[k] - from[k]) / dir[k];
        if (a > b)
        {
            std::swap(a, b);
        }
        t0 = floatMax(t0, a);
        t1 = floatMin(t1, b);
        if (t0 > t1)
        {
            return -1;
        }
    }
    return t0;
}

// A round inside `vehicle`, in at `entry` along `dir` (unit, world) for up to
// `depth` metres: the crew it passes within EffectTuning::CrewHitRadius of
// (their chests, above their seats) and the parts it crosses (their hit boxes),
// in order, each struck `hit` hard, less for each it has gone through. An
// engine stops it: true.
bool TraceInside(Transport* vehicle, Vector3Par entry, Vector3Par dir, float depth, Shot* shot, EntityAI* owner,
                 float hit)
{
    struct Struck
    {
        float along;
        Person* man;  // a crewman,
        int hitPoint; // or a part
        bool engine;
        bool rotor;
    };
    AUTO_STATIC_ARRAY(Struck, struck, 32);
    auto add = [&](const Struck& s)
    {
        int at = struck.Size();
        while (at > 0 && struck[at - 1].along > s.along)
        {
            at--;
        }
        struck.Insert(at, s);
    };
    auto consider = [&](Person* p)
    {
        Vector3 seat;
        if (!p || !vehicle->CrewSeat(p, seat))
        {
            return;
        }
        const Vector3 chest = vehicle->PositionModelToWorld(seat) + vehicle->DirectionUp() * EffectTuning::CrewChestHeight;
        const Vector3 rel = chest - entry;
        const float along = rel * dir;
        if (along >= 0 && along <= depth && (rel - dir * along).SquareSize() <= Square(EffectTuning::CrewHitRadius))
        {
            add({along, p, -1, false, false});
        }
    };
    for (Person* p : {vehicle->Driver(), vehicle->Gunner(), vehicle->Commander()})
    {
        consider(p);
    }
    const ManCargo& cargo = vehicle->GetManCargo();
    for (int i = 0; i < cargo.Size(); i++)
    {
        consider(cargo[i]);
    }
    const Vector3 from = vehicle->PositionWorldToModel(entry);
    const Vector3 modelDir = vehicle->DirectionWorldToModel(dir);
    for (const HitBox& box : HitBoxes(vehicle))
    {
        const float along = EnterBox(from, modelDir, box.min, box.max, depth);
        if (along >= 0)
        {
            add({along, nullptr, box.index, box.engine, box.rotor});
        }
    }
    const HitPointList& hitPoints = vehicle->GetType()->GetHitPoints();
    for (int i = 0; i < struck.Size(); i++)
    {
        const Struck& s = struck[i];
        if (s.man)
        {
            s.man->DirectDammage(shot, owner, s.man->Position(), hit);
        }
        else
        {
            const HitPoint& point = *hitPoints[s.hitPoint];
            // (a rotor: a hole through a blade)
            const float most = s.rotor ? EffectTuning::HeliRotorPerRound : FLT_MAX;
            vehicle->ChangeHit(s.hitPoint, vehicle->GetHitCont(point) + std::min(hit * point.GetInvArmor(), most));
            if (s.engine)
            {
                return true;
            }
        }
        hit *= EffectTuning::CrewHitFalloff;
    }
    return false;
}
} // namespace

float Poseidon::VehicleFaceArmor(const EntityAI* vehicle, Vector3Par modelDir, bool heat)
{
    return FaceArmor(vehicle, modelDir, heat);
}

bool Poseidon::IsShapedCharge(const AmmoType* ammo)
{
    if (!ammo)
    {
        return false;
    }
    const ParamEntry& par = ammo->GetParamEntry();
    if (const ParamEntry* entry = par.FindEntry("shapedCharge"))
    {
        return static_cast<int>(*entry) != 0;
    }
    std::string name = static_cast<const char*>(ammo->GetName());
    for (char& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ammo->_simulation == AmmoShotMissile || ammo->_simulation == AmmoShotRocket ||
           name.find("heat") != std::string::npos;
}

bool Poseidon::IsHeavyShell(const AmmoType* ammo)
{
    return ammo && ammo->explosive && ammo->_simulation == AmmoShotShell && !IsShapedCharge(ammo) &&
           ammo->indirectHit >= EffectTuning::HeavyShellHit;
}

float Poseidon::RoundPenetration(const Shot* shot, const AmmoType* ammo)
{
    if (!ammo)
    {
        return 0;
    }
    if (IsHeavyShell(ammo))
    {
        return ammo->hit * EffectTuning::HeavyShellContact;
    }
    const ParamEntry& par = ammo->GetParamEntry();
    const ShotShell* shell = dyn_cast<const ShotShell>(shot);
    // armourPenetration: mm of rolled steel at armourPenetrationRange metres;
    // a rod's or a solid shot's falling off by armourPenetrationLoss of it a
    // kilometre (the real round's drag, not the game's shells': theirs slow
    // far faster), never under a fifth of it; a shaped charge's the same at
    // any range, a high explosive's its burst's on contact
    if (const ParamEntry* entry = par.FindEntry("armourPenetration"))
    {
        const float pen = *entry;
        if (!shell || IsShapedCharge(ammo))
        {
            return pen;
        }
        const float range = par.FindEntry("armourPenetrationRange") ? static_cast<float>(par >> "armourPenetrationRange") : 0.0f;
        const float loss = par.FindEntry("armourPenetrationLoss") ? static_cast<float>(par >> "armourPenetrationLoss") : 0.06f;
        return pen * std::max(1 - loss * (shell->Travelled() - range) / 1000, 0.2f);
    }
    // (none given: as the components reckoned before)
    const bool bullet = ammo->_simulation == AmmoShotBullet;
    if (bullet && !ammo->explosive)
    {
        if (shell && shell->Penetration() > 0)
        {
            return shell->Penetration();
        }
        return par.FindEntry("penetration") ? static_cast<float>(par >> "penetration") : 0.0f;
    }
    if (IsShapedCharge(ammo))
    {
        return ammo->hit * 0.75f;
    }
    if (bullet)
    {
        return ammo->hit; // (a cannon's 20-30 mm)
    }
    if (ammo->_simulation == AmmoShotShell && ammo->hit >= 100)
    {
        return ammo->hit * 2.5f; // (a gun's sabot)
    }
    return ammo->hit * 0.1f; // (high explosive)
}

float Poseidon::OvermatchFactor(float pen, float armour)
{
    // (just through: a little spall; through twice the plate or more: all of it)
    return std::clamp((pen - armour) / std::max(armour, 20.0f), 0.15f, 1.0f);
}

namespace
{
// (what weighs its round against armour: not a mine, a satchel or a bomb laid
// against it, which do as ever)
bool ArmourCounts(const AmmoType* ammo)
{
    return ammo && ammo->_simulation != AmmoShotMine && ammo->_simulation != AmmoShotTimeBomb &&
           ammo->_simulation != AmmoShotPipeBomb;
}

bool IsAircraft(const EntityAI* vehicle)
{
    static const EntityType* air = VehicleTypes.New("Air");
    return air && vehicle->GetType()->IsKindOf(air);
}
} // namespace

Poseidon::ArmourGate Poseidon::DirectHitArmour(const EntityAI* vehicle, const Shot* shot, const AmmoType* ammo,
                                               Vector3Par travel)
{
    ArmourGate gate;
    if (!vehicle || dyn_cast<const Man>(vehicle) || !ArmourCounts(ammo) || travel.SquareSize() < 1e-6f)
    {
        return gate;
    }
    // (an aircraft's skin stops nothing: its armour a class of its own, every
    // round through it, its damage by calibre, AircraftHitScale; the owner 11-22)
    if (IsAircraft(vehicle))
    {
        gate.scale = 1;
        gate.structural = ammo->explosive ? EffectTuning::AirHEStructural : EffectTuning::AirAPStructural;
        return gate;
    }
    const float pen = RoundPenetration(shot, ammo);
    const float armour = FaceArmor(vehicle, vehicle->DirectionWorldToModel(travel.Normalized()), IsShapedCharge(ammo));
    if (pen <= armour)
    {
        gate.outsideOnly = true;
        gate.scale = 1;
    }
    else
    {
        gate.scale = OvermatchFactor(pen, armour);
        // an aircraft: a solid round makes a hole and little more unless it
        // strikes something that matters (its hit points take it all); a
        // burst tears it
        if (IsAircraft(vehicle))
        {
            gate.scale = 1;
            gate.structural = ammo->explosive ? EffectTuning::AirHEStructural : EffectTuning::AirAPStructural;
        }
    }
    if (std::getenv("GPDBG_ARMOUR"))
    {
        LOG_INFO(AI, "GPDBG armour {}: {} {:.0f} mm against {:.0f} mm: {}", static_cast<const char*>(vehicle->GetDebugName()),
                 static_cast<const char*>(ammo->GetName()), pen, armour,
                 gate.outsideOnly ? "stopped" : "through");
    }
    return gate;
}

Poseidon::ArmourGate Poseidon::BlastArmour(const EntityAI* vehicle, const AmmoType* ammo, Vector3Par burst)
{
    ArmourGate gate;
    if (!vehicle || dyn_cast<const Man>(vehicle) || !ArmourCounts(ammo) || !ammo->explosive || IsAircraft(vehicle))
    {
        return gate;
    }
    // its burst's reach: a high explosive's (blastPenetration, else a tenth of
    // its indirect hit; falling off past its indirectHitRange as the square), a
    // shaped charge's fragments little
    float pen;
    if (IsShapedCharge(ammo))
    {
        pen = ammo->indirectHit * 0.02f;
    }
    else
    {
        const ParamEntry& par = ammo->GetParamEntry();
        pen = par.FindEntry("blastPenetration") ? static_cast<float>(par >> "blastPenetration") : ammo->indirectHit * 0.1f;
    }
    float range = std::max(ammo->indirectHitRange, 0.1f);
    const float d = std::max(vehicle->Position().Distance(burst) - vehicle->GetRadius() * 0.5f, 0.0f);
    if (IsHeavyShell(ammo))
    {
        const bool touching = d <= EffectTuning::HeavyShellTouch;
        pen = touching ? ammo->hit * EffectTuning::HeavyShellContact : ammo->indirectHit * EffectTuning::HeavyShellFragments;
        range *= EffectTuning::HeavyShellClose;
        gate.structural = touching ? EffectTuning::HeavyShellCrush : 1.0f;
    }
    if (d > range)
    {
        pen *= Square(range / d);
    }
    Vector3 dir = vehicle->Position() - burst;
    dir = dir.SquareSize() > 1e-6f ? dir.Normalized() : -VUp;
    const float armour = FaceArmor(vehicle, vehicle->DirectionWorldToModel(dir));
    gate.outsideOnly = pen <= armour;
    return gate;
}

float ShotShell::EnergyFactor() const
{
    if (!dyn_cast<const ShotBullet>(this) || _muzzleSpeed <= 0)
    {
        return 1;
    }
    const float share = Square(_speed.Size() / _muzzleSpeed);
    return std::clamp(share, EffectTuning::MinBulletEnergy, 1.0f);
}

float ShotShell::DamageFactor() const
{
    if (!dyn_cast<const ShotBullet>(this) || _muzzleSpeed <= 0)
    {
        return 1;
    }
    const float share = std::clamp(_speed.Size() / _muzzleSpeed, 0.0f, 1.0f);
    // (a slow, heavy round whose hit falls off faster than its speed, the
    // VSS's 9x39: the hit times share^hitFalloff; the owner 11-30)
    // (or as its magazine says, a sniper rifle's match rounds: bulletHitFalloff)
    const ParamEntry* falloff = Type()->GetParamEntry().FindEntry("hitFalloff");
    const float power = _hitFalloff >= 0 ? _hitFalloff : falloff ? static_cast<float>(*falloff) : 1.0f;
    return std::clamp((power == 1.0f ? share : std::pow(share, power)) * _tumbleHit, EffectTuning::MinBulletDamage, 1.0f);
}

// A bullet striking the ground at `at`: whether it skips off it (EffectTuning's Ricochet
// values: the shallower and the harder the ground, the likelier), sent on along the
// ground as a mirror turns it, slower, tumbling.
bool ShotShell::Ricochet(Vector3Par at)
{
    using namespace EffectTuning;
    if (!dyn_cast<ShotBullet>(this) || Type()->explosive || _ricochets >= RicochetMax || _speed.SquareSize() < Square(30))
    {
        return false;
    }
    float dX = 0, dZ = 0;
    Texture* texture = nullptr;
    GLandscape->SurfaceY(at.X(), at.Z(), &dX, &dZ, &texture);
    if (GLandscape->SurfaceYAboveWater(at.X(), at.Z()) > at.Y() + 0.05f)
    {
        return false; // (water: no skip)
    }
    const Vector3 normal = Vector3(-dX, 1, -dZ).Normalized();
    const Vector3 dir = _speed.Normalized();
    const float into = -dir.DotProduct(normal);
    if (into <= 0)
    {
        return false;
    }
    const float angle = std::asin(std::min(into, 1.0f)) * (180.0f / H_PI);
    float chance = RicochetChance * std::clamp((RicochetMaxAngle - angle) / (RicochetMaxAngle - RicochetSureAngle), 0.0f, 1.0f);
    // the ground: hard (a road under it, rock, concrete, gravel) or soft (grass, sand, mud)
    Object* road = nullptr;
    GLandscape->RoadSurfaceY(at + VUp * 0.5f, nullptr, nullptr, nullptr, &road);
    const RString env = texture ? RString(texture->GetSoundEnv()) : RString();
    const auto has = [&](const char* word) { return env.GetLength() > 0 && strstr(static_cast<const char*>(env), word) != nullptr; };
    if (road || has("rock") || has("concrete") || has("road") || has("gravel") || has("asphalt"))
    {
        chance *= RicochetHardGround;
    }
    else if (has("grass") || has("sand") || has("mud") || has("field") || has("forest") || has("soft"))
    {
        chance *= RicochetSoftGround;
    }
    if (GRandGen.RandomValue() >= chance)
    {
        return false;
    }
    Vector3 out = dir + normal * (2 * into);
    Vector3 side = out.CrossProduct(normal);
    if (side.SquareSize() > 1e-6f)
    {
        side.Normalize();
    }
    out = out + side * ((GRandGen.RandomValue() * 2 - 1) * RicochetDeflect) +
          normal * (RicochetLift * 2 * GRandGen.RandomValue());
    out.Normalize();
    const float keep = RicochetKeepMin + (RicochetKeepMax - RicochetKeepMin) * GRandGen.RandomValue();
    _speed = out * (_speed.Size() * keep);
    _airFriction *= RicochetDrag;
    _tumbleHit *= RicochetDamage;
    _penetration *= RicochetPenetration;
    _ricochets++;
    return true;
}

void ShotShell::BulletStrikes(Object* struck, Vector3Par pos, Vector3Par travel)
{
    const ParamEntry& par = Type()->GetParamEntry();
    const Vector3 dir = travel.SquareSize() > 1e-8f ? travel.Normalized() : VForward;
    // a heavy round knocks what it hits (a man a little)
    if (const ParamEntry* knockback = par.FindEntry("knockback"))
    {
        if (Vehicle* veh = dyn_cast<Vehicle>(struck))
        {
            const Vector3 force = dir * static_cast<float>(*knockback);
            veh->AddImpulseNetAware(force, (pos - veh->COMPosition()).CrossProduct(force));
        }
    }
    Man* man = dyn_cast<Man>(struck);
    // and tears a man apart like a blast
    if (man && par.FindEntry("blastWound") && static_cast<int>(par >> "blastWound") != 0)
    {
        man->AddBlastWound(pos - dir * 0.5f, 1.0f);
    }
    // a heavy round on a vehicle: sparks, more where it goes through
    if (!man && dyn_cast<EntityAI>(struck) && par.FindEntry("hitSparks") && static_cast<int>(par >> "hitSparks") != 0)
    {
        SparkBurst(pos, travel, _piercing ? EffectTuning::HitSparksPierced : EffectTuning::HitSparksStopped);
    }
}

bool ShotShell::WillPierce(Object* object) const
{
    const EntityAI* ai = dyn_cast<EntityAI>(object);
    if (_penetration <= 0 || !ai || dyn_cast<Man>(object) || _speed.SquareSize() < 1e-6f)
    {
        return false;
    }
    // its face's armour against what it can go through now (as PassThrough)
    return FaceArmor(ai, ai->DirectionWorldToModel(_speed.Normalized())) <= RoundPenetration(this, Type());
}

bool ShotShell::PassThrough(Object* object, Vector3Par pos)
{
    if (_penetration <= 0 || !object)
    {
        return false;
    }
    // a soldier, or a vehicle by its armour where the round strikes it (in mm
    // of steel, as the round's penetration); walls, trees, buildings stop it
    const bool man = dyn_cast<Man>(object) != nullptr;
    const EntityAI* ai = dyn_cast<EntityAI>(object);
    if (!ai)
    {
        return false;
    }
    Vector3 dir = _speed.Normalized();
    const float armour = man ? EffectTuning::ManPenetration : FaceArmor(ai, ai->DirectionWorldToModel(dir));
    // what it can go through now: less as it slows (the air, what it went through)
    float can = man ? _penetration * EnergyFactor() : RoundPenetration(this, Type());
    if (armour > can)
    {
        return false;
    }
    // on, slower by what it spent, a little off course
    auto spend = [&](float mm)
    {
        const float keep = sqrtf(floatMax(can - mm, 0.0f) / can);
        _speed = dir * (_speed.Size() * floatMax(keep, 0.1f));
        can -= mm;
    };
    dir = (dir + Vector3(GRandGen.RandomValue() - 0.5f, GRandGen.RandomValue() - 0.5f, GRandGen.RandomValue() - 0.5f) *
                     EffectTuning::PenetrationDeflect)
              .Normalized();
    spend(armour);
    if (Transport* vehicle = dyn_cast<Transport>(object))
    {
        // inside: the crew and parts in its way, as hard as it still goes, till
        // an engine stops it; then out of the far side if it still can
        const float depth = 2 * (vehicle->GetShape() ? vehicle->GetShape()->GeometrySphere() : 2.0f);
        if (TraceInside(vehicle, pos, dir, depth, this, _parent, Type()->hit * DamageFactor()))
        {
            return false;
        }
        if (armour > can)
        {
            return false; // (spent against the far side)
        }
        spend(armour);
    }
    _passed = object;
    Move(pos + dir * 0.05f);
    return true;
}

void ShotShell::Simulate(float deltaT, SimulationImportance prec)
{
    Point3 position = Position();
    if (std::getenv("GPDBG_SHELLPATH"))
    {
        LOG_INFO(AI, "GPDBG shell {:.3f} at {:.2f} {:.2f} {:.2f}", Glob.time.toFloat(), position.X(), position.Y(), position.Z());
    }

    Vector3 accel = _speed * (_speed.Size() * _airFriction);
    accel[1] -= _coefGravity * G_CONST;

    _initDelay -= deltaT;
    if (_fuse > 0 && _initDelay <= 0)
    {
        // a hand grenade: its fuse, not its time to live
        _fuse -= deltaT;
        if (_fuse <= 0)
        {
            FuseBurst(position);
            return;
        }
        if (_resting)
        {
            // (on the ground: it follows it, should it sink or rise)
            const float y = GLandscape->SurfaceYAboveWater(position.X(), position.Z());
            if (position.Y() < y + 0.05f || position.Y() > y + 0.3f)
            {
                position[1] = y + 0.05f;
                Move(position);
            }
            return;
        }
    }
    else if (_initDelay <= 0)
    {
        _timeToLive -= deltaT;
        if (_timeToLive < 0)
        {
            _delete = true;
            return;
        }
    }

    if (_initDelay <= 0)
    {
        position += _speed * deltaT;
    }

    if (_muzzleSpeed <= 0)
    {
        _muzzleSpeed = _speed.Size();
    }
    if (deltaT > 0)
    {
        // test collision with objects
        CollisionBuffer collision;
        GLandscape->ObjectCollision(collision, this, _parent, Position(), position, 0);
        if (collision.Size() > 0 && _fuse > 0)
        {
            // a hand grenade off a wall, a vehicle, a man: back the way it
            // came, slowed (no damage: it bursts when its fuse runs out)
            bool struck = false;
            for (int i = 0; i < collision.Size(); i++)
            {
                if (collision[i].object && collision[i].object != _passed)
                {
                    struck = true;
                }
            }
            if (struck)
            {
                const Vector3 step = position - Position();
                if (step.SquareSize() > 1e-8f)
                {
                    Bounce(-step.Normalized());
                }
                _resting = false; // (falls on from there)
                if (_speed.SquareSize() < Square(0.6f))
                {
                    _speed = VUp * -0.5f;
                }
                position = Position();
            }
        }
        else if (collision.Size() > 0)
        {
            float minT = 1e10;

            int minI = -1;

            Texture* glass = GPreloadedTextures.New(TextureBlack);
            bool detectGlass = dyn_cast<ShotBullet>(this) != nullptr;

            for (int i = 0; i < collision.Size(); i++)
            {
                CollisionInfo& info = collision[i];
                if (detectGlass && info.texture == glass)
                {
                    continue;
                }
                if (info.object && info.object == _passed)
                {
                    continue; // (on its way out of what it went through)
                }
                if (info.object)
                {
                    if (minT > info.under)
                    {
                        minT = info.under, minI = i;
                    }
                }
            }
            if (IsLocal())
            {
                for (int i = 0; i < collision.Size(); i++)
                {
                    CollisionInfo& info = collision[i];
                    if (detectGlass && info.texture != glass)
                    {
                        continue;
                    }
                    // stop on first solid obstacle
                    if (info.under > minT)
                    {
                        continue;
                    }
                    if (!info.object || info.object == _passed)
                    {
                        continue;
                    }
                    // dammage corresponding component (if any)
                    info.object->DirectLocalHit(info.component, Type()->hit * DamageFactor());
                }
            }

            if (minI >= 0)
            {
                if (IsLocal())
                {
                    CollisionInfo& info = collision[minI];
                    Point3 pos = info.object->PositionModelToTop(info.pos);
                    if (_travelled + (pos - Position()).Size() < _armDistance)
                    {
                        // not armed yet: a dud, its strike (above) and no more
                        _delete = true;
                        return;
                    }

                    if (Type()->hit > 50)
                    {
                        // at the point hit (the explosion lifts its flash off the ground)
                        Vector3 ePos = pos;
                        float size = Type()->hit * 0.001;
                        saturate(size, MinExplosion, MaxExplosion);
                        // (a round with a bigger burst than its hit alone: a mortar bomb's)
                        if (Type()->explosionScale > 1)
                        {
                            size = std::min((Type()->hit + 2 * Type()->indirectHit) * 0.003f, MaxExplosion) *
                                   Type()->explosionScale;
                        }
                        if (EffectTuning::IsCannonShell(*Type()))
                        {
                            size = EffectTuning::CannonFlashSize;
                        }
                        Explosion* explosion = new Explosion(nullptr, _parent, size);
                        explosion->SetBig(BigBlast()); // (a heavy shell's: fire and smoke)
                        explosion->SetPosition(ePos);
                        GLOB_WORLD->AddAnimal(explosion);
                        GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
                        SpawnBurstDust(_parent, Type(), ePos);
                    }
                    // a bullet in a soldier: a wound where it went in
                    Object* struck = info.object;
                    if (dyn_cast<ShotBullet>(this))
                    {
                        if (Man* man = dyn_cast<Man>(struck))
                        {
                            const Vector3 travel = position - Position();
                            if (travel.SquareSize() > 1e-8f)
                            {
                                const Vector3 modelDir = man->DirectionWorldToModel(travel.Normalized());
                                man->AddHitDecal(info.pos, modelDir);
                                man->NoteBulletHit(info.component, info.pos, modelDir);
                            }
                        }
                    }
                    _piercing = dyn_cast<ShotBullet>(this) && WillPierce(struck);
                    NotePlayerImpact(_parent, pos);
                    GLandscape->ExplosionDammage(_parent, this, info.object, pos, info.dirOut, Type(), DamageFactor());
                    // a hit on a tank's sight from outside; the mark the round
                    // leaves where it struck, by its kind and weight, charred
                    // where it struck a sight
                    if (Transport* vehicle = dyn_cast<Transport>(struck))
                    {
                        const Vector3 travel = (position - Position()).Normalized();
                        const bool sight = vehicle->HitSights(pos, travel, Type()->hit * DamageFactor());
                        const Vector3 modelDir = vehicle->DirectionWorldToModel(travel);
                        const float hit = Type()->hit;
                        const int kind = dyn_cast<ShotBullet>(this) && hit < 15 ? HitDecals::Scuff
                                         : hit < 100                             ? HitDecals::Gouge
                                                                                 : HitDecals::Scorch;
                        vehicle->AddHitMark(info.pos, modelDir, kind);
                        if (sight)
                        {
                            vehicle->AddHitMark(info.pos, modelDir, HitDecals::Soot);
                        }
                    }
                    if (dyn_cast<ShotBullet>(this))
                    {
                        BulletStrikes(struck, pos, position - Position());
                        if (PassThrough(struck, pos))
                        {
                            return;
                        }
                    }
                }
                _delete = true;
                return;
            }
        }

        Vector3Val lPos = Position();
        Vector3 lDir = position - lPos;
        if (lDir.SquareSize() > 0)
        {
            Vector3 lDirNorm = lDir.Normalized();
            float maxDist = lDir * lDirNorm;

            Vector3 isect;
            float t = GLandscape->IntersectWithGroundOrSea(&isect, lPos, lDirNorm, 0, maxDist * 1.1);
            if (t <= maxDist)
            {
                position = isect;

                if (_fuse > 0)
                {
                    // a hand grenade on the ground: it bounces and rolls, and comes to rest
                    float dX = 0, dZ = 0;
                    GLandscape->SurfaceY(isect.X(), isect.Z(), &dX, &dZ);
                    const Vector3 normal = Vector3(-dX, 1, -dZ).Normalized();
                    Bounce(normal);
                    position[1] += 0.05f;
                    _travelled += (position - lPos).Size();
                    Move(position);
                    return;
                }

                // (a bullet skipping off: its strike's dust there, on from just above it)
                if (IsLocal() && Ricochet(isect))
                {
                    NotePlayerImpact(_parent, isect);
                    GLandscape->ExplosionDammage(_parent, this, nullptr, isect, VUp, Type());
                    float dX = 0, dZ = 0;
                    GLandscape->SurfaceY(isect.X(), isect.Z(), &dX, &dZ);
                    position = isect + Vector3(-dX, 1, -dZ).Normalized() * 0.05f;
                    _travelled += (position - lPos).Size();
                    Move(position);
                    return;
                }
                if (IsLocal() && _travelled
 + (position - lPos).Size() >= _armDistance)
                {
                    Vector3 exploPos = position;
                    if (std::getenv("GPDBG_SHOT"))
                    {
                        LOG_INFO(AI, "GPDBG ground burst {} explosive {} dust {}", static_cast<const char*>(Type()->GetName()), Type()->explosive, Type()->GetParamEntry().FindEntry("burstDust") != nullptr);
                    }
                    if (Type()->explosive)
                    {
                        float size = Type()->hit * 0.003;
                        saturate(size, MinExplosion, MaxExplosion);
                        // (a round with a bigger burst than its hit alone: a mortar bomb's)
                        if (Type()->explosionScale > 1)
                        {
                            size = std::min((Type()->hit + 2 * Type()->indirectHit) * 0.003f, MaxExplosion) *
                                   Type()->explosionScale;
                        }
                        if (EffectTuning::IsCannonShell(*Type()))
                        {
                            size = EffectTuning::CannonFlashSize;
                        }
                        Explosion* explosion = new Explosion(nullptr, _parent, size);
                        explosion->SetBig(BigBlast()); // (a heavy shell's: fire and smoke)
                        explosion->SetPosition(exploPos);
                        GLOB_WORLD->AddAnimal(explosion);
                        GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
                        SpawnBurstDust(_parent, Type(), exploPos);
                    }
                    NotePlayerImpact(_parent, position);
                    GLandscape->ExplosionDammage(_parent, this, nullptr, position, VUp, Type());
                }
                _delete = true;
                return;
            }
        }

        // a proximity fuze, armed and coming down: its burst over the ground, a few
        // metres up, where it sweeps the open and the trenches with its fragments
        const float fuze = Type()->proximityFuze;
        if (fuze > 0 && _speed.Y() < 0 && IsLocal() && _travelled + (position - lPos).Size() >= _armDistance)
        {
            const float over = position.Y() - GLandscape->SurfaceYAboveWater(position.X(), position.Z());
            if (over <= fuze)
            {
                // (where it crossed that height in this step, not its end)
                Vector3 burst = position;
                const float before = lPos.Y() - GLandscape->SurfaceYAboveWater(lPos.X(), lPos.Z());
                if (before > fuze && before > over)
                {
                    burst = lPos + (position - lPos) * ((before - fuze) / (before - over));
                }
                if (std::getenv("GPDBG_SHOT"))
                {
                    LOG_INFO(AI, "GPDBG proximity burst {} at {:.1f} m", static_cast<const char*>(Type()->GetName()),
                             burst.Y() - GLandscape->SurfaceYAboveWater(burst.X(), burst.Z()));
                }
                float size = Type()->hit * 0.003;
                saturate(size, MinExplosion, MaxExplosion);
                if (Type()->explosionScale > 1)
                {
                    size = std::min((Type()->hit + 2 * Type()->indirectHit) * 0.003f, MaxExplosion) *
                           Type()->explosionScale;
                }
                Explosion* explosion = new Explosion(nullptr, _parent, size);
                explosion->SetBig(BigBlast()); // (a heavy shell's: fire and smoke)
                explosion->SetPosition(burst);
                GLOB_WORLD->AddAnimal(explosion);
                GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
                NotePlayerImpact(_parent, burst);
                GLandscape->ExplosionDammage(_parent, this, nullptr, burst, VUp, Type());
                _delete = true;
                return;
            }
        }
    }

    if (_initDelay <= 0)
    {
        _speed += accel * deltaT;
    }

    _travelled += (position - Position()).Size();
    Move(position);
}

void ShotBullet::Simulate(float deltaT, SimulationImportance prec)
{
    const Vector3 before = Position();
    const Vector3 speedBefore = Speed();
    if (!_pathStartValid)
    {
        _pathStart = before;
        _pathStartValid = true;
    }
    base::Simulate(deltaT, prec);
    // a sharp turn is a ricochet: the streak starts again from there
    if (speedBefore.SquareSize() > 1 && Speed().SquareSize() > 1 &&
        speedBefore.CosAngle(Speed()) < EffectTuning::TracerRicochetCos)
    {
        _pathStart = before;
    }
    SetEnd(Position());
    SupersonicCrack(before);
}

void ShotBullet::SupersonicCrack(Vector3Par before)
{
    if (Speed().SquareSize() < Square(EffectTuning::CrackMinSpeed) ||
        _pathStart.Distance2(before) < Square(EffectTuning::CrackMinTravel))
    {
        return; // subsonic, or still by the gun (its report covers the crack)
    }
    const Vector3 seg = Position() - before;
    const float len2 = seg.SquareSize();
    if (len2 < 1e-4f)
    {
        return;
    }
    // the nearest the step came to a point
    auto nearest = [&](Vector3Par p)
    {
        float t = (p - before).DotProduct(seg) / len2;
        saturate(t, 0, 1);
        return before + seg * t;
    };

    // (0 .. 1 along this step: it is here that the round comes nearest `p`,
    // so a pass is counted once, at its closest)
    auto passesHere = [&](Vector3Par p)
    {
        const float t = (p - before).DotProduct(seg) / len2;
        return t >= 0 && t < 1;
    };

    // how heavy the round is: its crack, the suppression and flinch it causes
    const float caliber = UnderFire::CaliberScale(Type()->hit);
    // the crack: once, where it passed the listener
    if (!_cracked && GScene && GSoundScene)
    {
        const Vector3 ear = GScene->GetCamera()->Position();
        const Vector3 at = nearest(ear);
        const float dist = at.Distance(ear);
        if (dist < EffectTuning::CrackRadius && passesHere(ear))
        {
            _cracked = true;
            static AutoArray<RString> sounds;
            static bool loaded = false;
            if (!loaded)
            {
                loaded = true;
                if (const ParamEntry* list = (Pars >> "CfgGRBullets").FindEntry("crack"))
                {
                    for (int i = 0; i < list->GetSize(); i++)
                    {
                        sounds.Add(GetSoundName((*list)[i]));
                    }
                }
            }
            if (sounds.Size() > 0)
            {
                const RString& name = sounds[toIntFloor(GRandGen.RandomValue() * sounds.Size()) % sounds.Size()];
                // louder the closer, full from half the radius in
                const float halfWay = EffectTuning::CrackRadius * 0.5f;
                const float near = std::clamp((EffectTuning::CrackRadius - dist) / halfWay, 0.0f, 1.0f);
                const Vector3 from = dist > EffectTuning::CrackEarDistance
                                         ? ear + (at - ear) * (EffectTuning::CrackEarDistance / dist)
                                         : at;
                GSoundScene->OpenAndPlayOnce(name, from, VZero, EffectTuning::CrackVolume * caliber * (0.15f + 0.85f * near),
                                             GRandGen.PlusMinus(1, 0.08f));
            }
        }
    }

    // the AI it passes close to: under fire, and roughly where from
    EntityAI* shooter = _parent;
    for (int i = 0; i < GWorld->NVehicles(); i++)
    {
        Man* man = dyn_cast<Man>(GWorld->GetVehicle(i));
        if (!man || man == shooter || man->IsDammageDestroyed())
        {
            continue;
        }
        const Vector3 body = man->AimingPosition();
        if (!passesHere(body))
        {
            continue;
        }
        const Vector3 passed = nearest(body);
        const float passDistance = body.Distance(passed);
        // close past him: a flinch, the player's aim and an AI's alike
        man->Flinch(UnderFire::FlinchStrength(passDistance, caliber));
        if (man->QIsManual())
        {
            // the player: only how suppressed he is noted (UnderFire::SuppressionOf)
            if (passDistance <= EffectTuning::CrackAlertRadius)
            {
                UnderFire::NearMiss(man->Brain(), shooter, passed, seg, passDistance, caliber);
            }
            continue;
        }
        if (passDistance > EffectTuning::CrackAlertRadius)
        {
            continue;
        }
        AIUnit* unit = man->Brain();
        AIGroup* group = unit ? unit->GetGroup() : nullptr;
        if (!group)
        {
            continue;
        }
        if (Squad::StockAI(group))
        {
            // a stock mission's AI: as the stock game's, which a round past did not
            // tell where the shooter is (the owner 12-06); its suppression noted all the same
            UnderFire::NearMiss(unit, shooter, passed, seg, passDistance, caliber);
            continue;
        }
        if (!unit->IsDanger())
        {
            unit->SetDanger();
        }
        // AI soldiers on foot: suppression, cover, and a guess at the shooter
        // they can fire back at (AI/UnderFire.cpp)
        if (UnderFire::NearMiss(unit, shooter, passed, seg, passDistance, caliber))
        {
            continue;
        }
        AICenter* center = group->GetCenter();
        if (shooter && center && center->IsEnemy(shooter->GetTargetSide()))
        {
            group->AddTarget(shooter, EffectTuning::CrackRevealAccuracy, EffectTuning::CrackRevealSide,
                             EffectTuning::CrackRevealDelay);
        }
    }
}

Vector3 ShotBullet::TracerTail() const
{
    const float speed = Speed().Size();
    // Not simulated yet: no muzzle position known, so no streak (it used to
    // measure from the world origin and reach a full length behind the gun).
    if (speed < 1 || !_pathStartValid)
    {
        return _end;
    }
    float length = EffectTuning::TracerLength * speed / EffectTuning::TracerLengthSpeed;
    saturateMin(length, _end.Distance(_pathStart));
    return _end - Speed() * (length / speed);
}

void ShotBullet::Sound(bool inside, float deltaT)
{
    base::Sound(inside, deltaT);
}

DEFINE_FAST_ALLOCATOR(Missile)
DEFINE_CASTING(Missile)

Missile::Missile(EntityAI* parent, const AmmoType* type, Object* target)
    : Shot(parent, type),

      _lock(Locked), _engine(Init), _initTime(type->initTime), _thrustTime(type->thrustTime),
      _controlDirectionSet(false), _lightColor(0.7, 0.8, 1.0), _target(target)
//_cloudlets(GLOB_SCENE->Preloaded(CloudletMissile),0.01)
{
    _thrust = type->thrust;
    if (type->manualControl)
    {
        _cloudlets.Load(Pars >> "CfgCloudlets" >> "CloudletsMissileManual");
    }
    else
    {
        _cloudlets.Load(Pars >> "CfgCloudlets" >> "CloudletsMissile");
    }
    // (side nozzles: a jet of its smoke from each)
    for (int i = 0; i < type->exhaustPos.Size(); i++)
    {
        auto jet = std::make_unique<CloudletSource>();
        jet->Load(Pars >> "CfgCloudlets" >> (type->manualControl ? "CloudletsMissileManual" : "CloudletsMissile"));
        // (the two jets' smoke drawn as one trail down the body: wide and thin)
        jet->SetSize(jet->GetCloudletSize() * 2.2f);
        jet->SetAlpha(0.35f);
        _jets.push_back(std::move(jet));
    }
    if (type->exhaustPos.Size() > 0 || type->launchSmoke)
    {
        _launchCloud = std::make_unique<CloudletSource>();
        _launchCloud->Load(Pars >> "CfgCloudlets" >> "CloudletsMissileManual");
        _launchCloud->SetSize(_launchCloud->GetCloudletSize() * 3.0f);
        _launchCloud->SetInterval(_launchCloud->GetInterval() * 0.4f);
    }
    if (type->maxControlRange < 1 || !target && !type->manualControl)
    {
        _lock = Lost;
    }
    if (_thrustTime <= 0)
    {
        // free fall bombs should have very high time to live
        _timeToLive = 120;
    }
}

void Missile::SetLight(ColorVal color)
{
    _lightColor = color;
}

void Missile::SetControlDirection(Vector3 dir)
{
    _controlDirection = dir;     // manual missile control
    _controlDirectionSet = true; // manual control activated
}

inline bool FaceIsShining(const Poly& f, const Shape* shape)
{
    for (int v = 0; v < f.N(); v++)
    {
        ClipFlags clip = shape->Clip(f.GetVertex(v));
        if ((clip & ClipUserMask) != static_cast<uint32_t>(MSShining) * ClipUserStep)
        {
            return false;
        }
    }
    return true;
}

void Missile::Animate(int level)
{
    Shape* shape = _shape->Level(level);
    // (a wire- or radio-guided missile's tracking flare, the TOW's, burning bright
    // all the way to its target: its flame faces never hidden; the owner 12-02)
    if (_thrustTime <= 0 && !Type()->manualControl)
    {
        for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
        {
            Poly& f = shape->Face(o);
            if (!FaceIsShining(f, shape))
            {
                continue;
            }
            f.OrSpecial(IsHidden);
        }
        for (int i = 0; i < shape->NSections(); i++)
        {
            ShapeSection& sec = shape->GetSection(i);
            if (sec.material == MSShining)
            {
                sec.properties.OrSpecial(IsHidden);
            }
        }
    }
}

void Missile::Deanimate(int level)
{
    Shape* shape = _shape->Level(level);
    if (_thrustTime <= 0 && !Type()->manualControl)
    {
        for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
        {
            Poly& f = shape->Face(o);
            if (!FaceIsShining(f, shape))
            {
                continue;
            }
            f.AndSpecial(!IsHidden);
        }
        for (int i = 0; i < shape->NSections(); i++)
        {
            ShapeSection& sec = shape->GetSection(i);
            if (sec.material == MSShining)
            {
                sec.properties.AndSpecial(~IsHidden);
            }
        }
    }
}

bool Missile::HazeAllowed()
{
    if (_hazeAllowed < 0)
    {
        const bool soldiers = _parent && dyn_cast<Man>(_parent.GetLink()) != nullptr;
        const bool atgm = Type()->maxControlRange >= 1 && !Type()->airLock;
        _hazeAllowed = (soldiers || atgm) && Poseidon::HeatHaze::Enabled() ? 1 : 0;
    }
    return _hazeAllowed > 0;
}

// the motor's hot exhaust shimmering, the view through it soft, and the gas
// it leaves behind for a moment (HeatHaze.hpp)
void Missile::AddExhaustHaze(Vector3Par backPos, float deltaT)
{
    const float now = Glob.time.toFloat();
    const float at[3] = {backPos.X(), backPos.Y(), backPos.Z()};
    // (more of it, the owner 12-19: a wider softer core, a thicker trail that
    // lasts longer)
    Poseidon::HeatHaze::AddBlast(at, 0.55f, 1.0f, 0.15f, now, 1.0f, 1.2f);
    _hazeTravel += Speed().Size() * deltaT;
    if (_hazeTravel >= 1.6f)
    {
        _hazeTravel = 0;
        Poseidon::HeatHaze::AddBlast(at, 0.85f, 0.7f, 1.3f, now, 1.0f, 1.2f);
    }
}

void Missile::Simulate(float deltaT, SimulationImportance prec)
{
    // (a soldier's rocket whose motor burns out as it leaves the tube, the LAW's,
    // the RPG's, the Carl Gustav's: no thrust phase here, so its few moments of
    // hot gas from launch)
    _hazeAge += deltaT;
    if (Type()->thrustTime <= 0 && _hazeAge < 0.35f && HazeAllowed() && _parent && dyn_cast<Man>(_parent.GetLink()))
    {
        AddExhaustHaze(PositionModelToWorld(Vector3(0, 0, -0.5)), deltaT);
    }
    if (std::getenv("GPDBG_MISSILEPATH"))
    {
        static int frame = 0;
        if (++frame % 10 == 0)
        {
            LOG_INFO(AI, "GPDBG missile {:.2f} lock {} at {:.0f} {:.0f} {:.0f}, {:.0f} m/s, target {} {:.0f} m, thrust {:.1f} s", Glob.time.toFloat(), static_cast<int>(_lock),
                     Position().X(), Position().Y(), Position().Z(), Speed().Size(), _target ? "yes" : "no",
                     _target ? _target->Position().Distance(Position()) : -1.0f, _thrustTime);
            LOG_INFO(AI, "GPDBG missile dir {:.2f} {:.2f} {:.2f} speed {:.2f} {:.2f} {:.2f}", Direction().X(), Direction().Y(), Direction().Z(), Speed().X(), Speed().Y(), Speed().Z());
        }
    }
    // an unguided free-fall bomb (no control at all, the Mk 82): weathervaned
    // into its flight at once, as its fins put a real one (and as the head-up
    // display's continuously computed impact point flies it)
    if (Type()->thrustTime <= 0 && Type()->maxControlRange < 1 && Speed().SquareSize() > 1)
    {
        Vector3 up = VUp - Speed().Normalized() * VUp.DotProduct(Speed().Normalized());
        SetOrient(Speed().Normalized(), up.SquareSize() > 1e-4f ? up.Normalized() : VAside);
        _angMomentum = VZero;
        _angVelocity = VZero;
    }
    Vector3 force(VZero), torque(VZero);
    Vector3 friction(VZero), torqueFriction(VZero);
    Vector3 pForce(VZero), pCenter(VZero);
    Vector3Val position = Position();
    Vector3Val speed = ModelSpeed();
    float mass = GetMass();
    pForce[0] = speed[0] * speed[0] * speed[0] * 5e-4f + speed[0] * fabs(speed[0]) * 10.0f + speed[0] * 10;
    pForce[1] = speed[1] * speed[1] * speed[1] * 5e-4f + speed[1] * fabs(speed[1]) * 10.0f + speed[1] * 10;
    pForce[2] = speed[2] * speed[2] * speed[2] * 1e-5f + speed[2] * fabs(speed[2]) * 0.01f + speed[2] * 2;
    pForce[0] *= Type()->sideAirFriction;
    pForce[1] *= Type()->sideAirFriction;
    pForce[2] *= Type()->sideAirFriction;
    pForce *= mass * (1.0f / 10);

    bool freeFall = Type()->thrustTime <= 0;

#if ARROWS
    Vector3 wCenter(VFastTransform, ModelToWorld(), GetCenterOfMass());
#endif

    if (freeFall)
    {
        // aerodynamic instability aligns direction with speed
        pForce[0] *= 0.1f;
        pForce[1] *= 0.1f;
        pCenter = Vector3(0, 0, +0.3f);
        torque += pCenter.CrossProduct(pForce);

#if ARROWS
        AddForce(wCenter + DirectionModelToWorld(pCenter), DirectionModelToWorld(-pForce * InvMass()), Color(1, 0, 0));
#endif
    }
    else
    {
#if ARROWS
        AddForce(wCenter, DirectionModelToWorld(-pForce * InvMass()), Color(1, 0, 0));
#endif
    }

    friction += pForce;

    if (freeFall)
    {
        // drag force; only applied to free-fall bombs (late addition — adding to all missiles would change behaviour)
        pForce[0] = speed[0] * fabs(speed[0]) * -0.00033f + speed[0] * -0.005f;
        pForce[1] = speed[1] * fabs(speed[1]) * -0.00033f + speed[1] * -0.005f;
        pForce[2] = 0;
        pForce *= mass;
        force += pForce;

#if ARROWS
        AddForce(Position(), pForce * InvMass(), Color(1, 1, 0));
#endif
    }

    switch (_engine)
    {
        case Init:
            _initTime -= deltaT;
            if (_initTime < 0)
            {
                if (_thrustTime > 0)
                {
                    _engine = Thrust;
                }
                else
                {
                    _engine = Fly;
                }
            }
            break;
        case Thrust:
        {
            Point3 backPos = PositionModelToWorld(Vector3(0, 0, -0.5));
            _thrustTime -= deltaT;
            if (_thrustTime < 0)
            {
                _engine = Fly;
            }
            Vector3 cSpeed = Speed() * 0.1;
            const float maxCSpeed = 30;
            if (cSpeed.SquareSize() > Square(maxCSpeed))
            {
                cSpeed = cSpeed.Normalized() * maxCSpeed;
            }
            if (HazeAllowed())
            {
                AddExhaustHaze(backPos, deltaT);
            }
            if (_jets.empty())
            {
                _cloudlets.Simulate(backPos, cSpeed, deltaT);
            }
            else
            {
                // (each side nozzle's, blown out along it a little; drawn from
                // nearer the body than the nozzles, the two trails close enough to
                // run into one)
                // (now one trail: down the body, between the nozzles)
                const AmmoType* jetType = Type();
                if (jetType->exhaustPos.Size() > 0)
                {
                    const Vector3 nozzle = jetType->exhaustPos[0];
                    const Point3 at = PositionModelToWorld(Vector3(0, nozzle.Y(), nozzle.Z()));
                    _jets[0]->Simulate(at, cSpeed, deltaT);
                }
            }

            float fade = 1;
            const AmmoType* type = Type();
            if (4 * _thrustTime < type->thrustTime)
            {
                fade = 4 * _thrustTime / type->thrustTime;
            }

            pForce = Vector3(0, 0, _thrust * fade) * mass;
            force += pForce;

            if (ENGINE_CONFIG.lights & LIGHT_MISSILE)
            {
                if (!_light)
                {
                    _light = new LightPointOnVehicle(GLOB_SCENE->Preloaded(SphereLight), _lightColor, Color(HBlack),
                                                     this, Vector3(0, 0, -0.5));
                    GLOB_SCENE->AddLight(_light);
                }
                if (_light)
                {
                    _light->SetDiffuse(_lightColor * fade);
                }
            }
        }
        break;
        case Fly:
            _light.Free();
            break;
    }

    if (_lock == Locked && _target && !_target->LockPossible(Type()))
    {
        _lock = Lost;
        if (std::getenv("GPDBG_MISSILEPATH"))
        {
            LOG_INFO(AI, "GPDBG missile lost: lock not possible");
        }
    }
    // a heat-seeker after a helicopter dropping flares: likely drawn off
    if (_lock == Locked && HeatSeeking())
    {
        if (const Helicopter* heli = dyn_cast<Helicopter>(_target.GetLink()); heli && heli->DecoysActive())
        {
            const float now = Glob.time.toFloat();
            if (now >= _decoyChecked)
            {
                _decoyChecked = now + EffectTuning::HeliFlareBurn;
                if (GRandGen.RandomValue() < EffectTuning::HeliFlareDecoyChance)
                {
                    _lock = Lost;
                    if (std::getenv("GPDBG_MISSILEPATH"))
                    {
                        LOG_INFO(AI, "GPDBG missile lost: drawn off by flares");
                    }
                }
            }
        }
    }
    // steered from an aircraft whose sight turns only so far: off its nose
    // more and more likely to go astray, lost beyond the limit
    if (_lock == Locked && _parent)
    {
        if (const float cone = _parent->MissileGuidanceCone(); cone > 0)
        {
            Vector3 fromLauncher = Position() - _parent->Position();
            // (once well away: off a side pylon it starts far off the nose)
            if (fromLauncher.SquareSize() > Square(50.0f))
            {
                const float off = std::acos(std::clamp(fromLauncher.Normalized().DotProduct(_parent->Direction()), -1.0f, 1.0f));
                const float safe = cone / 3;
                if (off > cone || (off > safe && GRandGen.RandomValue() < deltaT * 0.6f * (off - safe) / (cone - safe)))
                {
                    _lock = Lost;
                }
            }
        }
    }
    bool forceExplosion = false;
    if (_lock == Locked)
    {
        // (nothing to steer it, no target and no sight line: straight on; it was
        // left unset, and the HMMWV TOW's, its car without a MissileSight, shot
        // up; the owner 12-10)
        Vector3 cmdDir = Speed().SquareSize() > 1e-4f ? Speed() : Direction();
        float estT = 0.3;
        // command guidance (SACLOS, MCLOS): on the player gunner's sight line,
        // a little ahead of where it is along it
        bool commanded = false;
        // (on its line: a player guiding it by hand, else none to home on)
        if (Type()->manualControl && _parent && (!_target || _parent->GuidesByHand()))
        {
            Vector3 from, dir;
            if (_parent->MissileSight(from, dir))
            {
                const float along = (Position() - from).Size();
                const float look = std::getenv("GPDBG_TOWLOOK") ? std::atof(std::getenv("GPDBG_TOWLOOK")) : 80.0f;
                _controlDirection = from + dir * (along + look);
                if (std::getenv("GPDBG_MISSILE"))
                {
                    static int frame = 0;
                    if (++frame % 6 == 0)
                    {
                        const Vector3 off = (Position() - from) - dir * along;
                        LOG_INFO(AI, "GPDBG missile at {:.0f} m: {:.2f} m above the line, {:.2f} aside, {:.0f} m/s", along, off.Y(), std::sqrt(std::max(0.f, off.SquareSize() - off.Y() * off.Y())), Speed().Size());
                    }
                }
                _controlDirectionSet = true;
                commanded = true;
            }
        }
        if (_controlDirectionSet && (!_target || commanded))
        {
            // (from where it truly flies: its weave and corkscrew left out)
            cmdDir = _controlDirection - (commanded ? Position() - _spiral : Position());
        }
        else if (_target)
        {
            Vector3 pos = _target->AimingPosition();
            float dist = pos.Distance(position);
            float estSpeed = (Type()->maxSpeed + speed.Z()) * 0.5f;
            float time = dist / floatMax(speed.Z(), estSpeed);
            // lead the target
            pos += time * _target->ObjectSpeed();
            if (freeFall)
            {
                pos[1] += pos.DistanceXZ(position) * 0.2f;
            }
            cmdDir = pos - Position();
            estT = floatMin(0.3f, time);
        }

        {
            Matrix3Val orientation = Orientation();

            float dFactor = Type()->maneuvrability * 0.3f;
            Vector3 rDir;
            Matrix3 estOrientation = orientation;
            if (freeFall)
            {
                Matrix3Val derOrientation = _angVelocity.Tilda() * orientation;
                Matrix3 estOrientation = orientation + derOrientation * estT;
                estOrientation.Orthogonalize();
            }
            // (a spinning missile, the Shturm's, steered in a frame without its roll:
            // in its own, rolling five times a second, the errors and their rates
            // turned with it and it wandered off its line)
            const bool unrolled = !freeFall && Type()->flightSpin != 0;
            Matrix3 guide = orientation;
            if (unrolled)
            {
                const Vector3 ahead = orientation.Direction();
                guide.SetDirectionAndUp(ahead, std::fabs(ahead.Y()) < 0.98f ? VUp : VForward);
                estOrientation = guide;
            }
            Matrix3Val invEstOrientation = estOrientation.InverseRotation();
            Vector3Val rSpeed = invEstOrientation * (Speed() + estT * Acceleration());
            Vector3Val rPos = invEstOrientation * cmdDir;
            if (!freeFall)
            {
                saturate(dFactor, 0.5f, 0.95f);
                rDir = rSpeed.Normalized() * dFactor + VForward * (1 - dFactor);
            }
            else
            {
                saturate(dFactor, 0.1f, 0.5f);
                rDir = rSpeed.Normalized() * dFactor + VForward * (1 - dFactor);
            }

            Vector3 rdn = rDir.Normalized();
            Vector3 rpn = rPos.Normalized();

            float up = (rpn.Y() - rdn.Y()) * 20;
            float left = (rpn.X() - rdn.X()) * 20;
            // (a command-guided missile: its error's rate as well, so it settles
            // on the line rather than weaving about it)
            if (Type()->manualControl && deltaT > 0)
            {
                const float kd = std::getenv("GPDBG_TOWD") ? std::atof(std::getenv("GPDBG_TOWD")) : 0.6f;
                const float eu = rpn.Y() - rdn.Y(), el = rpn.X() - rdn.X();
                if (_prevErrorSet)
                {
                    up += kd * 20 * (eu - _prevUpError) / deltaT;
                    left += kd * 20 * (el - _prevLeftError) / deltaT;
                }
                _prevUpError = eu;
                _prevLeftError = el;
                _prevErrorSet = true;
            }

            if (speed[2] < 30)
            {
                up = left = 0; // disable controls when flying slow
            }
            else if (!freeFall)
            {
                // steering by its error alone, a missile holds below its line by
                // as much as it takes to answer gravity, and sinks into the
                // ground short of a low target: the error summed over the flight
                // as well, the steady sag taken out (a real guidance unit's
                // gravity bias)
                // (gently: summed hard, it overshot, the missile weaving up and down)
                const float UpIntegralGain = std::getenv("GPDBG_TOWI") ? std::atof(std::getenv("GPDBG_TOWI")) : 0.35f;
                constexpr float UpIntegralMax = 0.03f;
                _upIntegral = std::clamp(_upIntegral + (rpn.Y() - rdn.Y()) * deltaT, -UpIntegralMax, UpIntegralMax);
                up += _upIntegral * 20 * UpIntegralGain;
            }
            if (Type()->manualControl)
            {
                if (!_parent ||            // controlling vehicle is no longer able to control
                    !_parent->CanFire() || // controlling vehicle too far
                    _parent->Position().Distance2(Position()) >= Square(Type()->maxControlRange))
                {
                    // stop rotation (once only)
                    _angMomentum = VZero;
                    up = left = 0;
                    _lock = Lost;
                }
            }
            else
            {
                if (_target)
                {
                    Vector3 relPos = PositionWorldToModel(_target->Position());
                    if (relPos.Z() < 0 || fabs(relPos.X()) > relPos.Z() * 1.5f || fabs(relPos.Y()) > relPos.Z() * 1.5f)
                    {
                        // target is behind or outside lock cone
                        _angMomentum = VZero;
                        up = left = 0;
                        _lock = Lost;
                        if (std::getenv("GPDBG_MISSILEPATH"))
                        {
                            LOG_INFO(AI, "GPDBG missile lost: outside its cone ({:.0f} {:.0f} {:.0f})", relPos.X(), relPos.Y(), relPos.Z());
                        }
                    }
                }
            }
            float turn = speed[2] * (1.0 / 50);
            saturate(turn, 0.1, 3);
            float invTurn = 3 / turn;
            up *= invTurn;
            left *= invTurn;

            float maxMan = Type()->maneuvrability * 0.25;
            saturate(up, -maxMan, +maxMan);
            saturate(left, -maxMan, +maxMan);

            Vector3 pCenter = Vector3(0, 0, Type()->maneuvrability * 0.04f);
            Vector3 steer(left, up, 0);
            if (unrolled)
            {
                steer = orientation.InverseRotation() * (guide * steer); // (back into its own, rolled frame)
            }
            Vector3 pForce = mass * turn * steer;
            torque += pCenter.CrossProduct(pForce);

            if (freeFall)
            {
                force += pForce;
            }

#if ARROWS
            AddForce(PositionModelToWorld(pCenter), DirectionModelToWorld(pForce * InvMass()), Color(0, 0, 1));
#endif
        }
    }
    DirectionModelToWorld(friction, friction);
    DirectionModelToWorld(force, force);
    // a guided missile still too slow to steer (off the rail, its flight motor
    // not yet up to speed: under 30 m/s the steering is off): held up on its
    // line, as the launch motor and the gunner's first corrections hold a
    // real one, rather than dropping first and climbing back after
    if (!freeFall && (_lock == Locked || Type()->manualControl) && speed[2] < 30)
    {
        force += Vector3(0, 9.81f * mass, 0);
    }
    DirectionModelToWorld(torque, torque);

    torqueFriction = _angMomentum * (Type()->manualControl && std::getenv("GPDBG_TOWDAMP") ? std::atof(std::getenv("GPDBG_TOWDAMP")) : 5.0f);

    pForce = Vector3(0, -G_CONST, 0) * mass;
    force += pForce;

    Matrix4 movePos;
    ApplySpeed(movePos, deltaT);
    Frame moveTrans;
    moveTrans.SetTransform(movePos);

    if (IsLocal() && deltaT > 0)
    {
        CollisionBuffer collision;
        GLandscape->ObjectCollision(collision, this, _parent, Position(), moveTrans.Position(), 0);
        if (collision.Size() > 0)
        {
            float minT = 1e10;
            int minI = -1;
            for (int i = 0; i < collision.Size(); i++)
            {
                const CollisionInfo& info = collision[i];
                if (info.object)
                {
                    if (minT > info.under)
                    {
                        minT = info.under, minI = i;
                    }
                }
            }

            if (minI >= 0)
            {
                const CollisionInfo& info = collision[minI];
                Point3 pos = info.object->PositionModelToWorld(info.pos);
                float size = Type()->hit * 0.003;
                saturate(size, MinExplosion, MaxExplosion);
                Explosion* explosion = new Explosion(nullptr, _parent, size);
                // the flash just out of what was hit (the explosion lifts it off
                // the ground); the blast's damage from further back, as it was
                const Vector3 flashPos = pos - Direction() * 0.3f * size;
                pos -= Direction() * 2 * size;
                float minY = GLandscape->RoadSurfaceY(position[0], position[2]) + 3 * size;
                if (pos[1] < minY)
                {
                    pos[1] = minY;
                }
                explosion->SetPosition(flashPos);
                GLOB_WORLD->AddAnimal(explosion);
                GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
                GLandscape->ExplosionDammage(_parent, this, info.object, pos, info.dirOut, Type());
                // (its burst's scorch where it struck a vehicle)
                if (Transport* vehicle = dyn_cast<Transport>(info.object.GetRef()))
                {
                    vehicle->AddHitMark(info.pos, vehicle->DirectionWorldToModel(Direction()), HitDecals::Scorch);
                }
                _delete = true;
#if _ENABLE_CHEATS
                if (this == GWorld->CameraOn() && _parent)
                {
                    GWorld->SwitchCameraTo(_parent, CamInternal);
                }
#endif
                return;
            }
        }
    }

    _timeToLive -= deltaT;

    if (IsLocal())
    {
        if (_timeToLive < 0)
        {
            forceExplosion = true;
        }

        Vector3 lPos = position;
        Vector3 lDir = movePos.Position() - lPos;
        if (lDir.SquareSize() > 0)
        {
            Vector3 lDirNorm = lDir.Normalized();
            float maxDist = lDirNorm * lDir;
            Vector3 isect;
            float t = GLandscape->IntersectWithGroundOrSea(&isect, lPos, lDirNorm, 0, maxDist * 1.1);
            if (t < maxDist)
            {
                lPos = isect;
                forceExplosion = true;
            }
        }

        if (forceExplosion && std::getenv("GPDBG_SHOT"))
        {
            LOG_INFO(AI, "GPDBG missile ground {:.1f} {:.1f} {:.1f} after {:.2f} s", lPos.X(), lPos.Y(), lPos.Z(), _flown);
        }
        if (forceExplosion)
        {
            float size = Type()->hit * 0.003;
            saturate(size, MinExplosion, MaxExplosion);
            Explosion* explosion = new Explosion(nullptr, _parent, size);
            explosion->SetPosition(lPos);
            GLOB_WORLD->AddAnimal(explosion);
            GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
            GLandscape->ExplosionDammage(_parent, this, nullptr, lPos, VUp, Type());
            _delete = true;
#if _ENABLE_CHEATS
            if (this == GWorld->CameraOn() && _parent)
            {
                GWorld->SwitchCameraTo(_parent, CamInternal);
            }
#endif
            return;
        }
    }

    Move(moveTrans);
    // its spin about its own axis, and the spiral round its line (the Shturm's:
    // the spiral grows in over its first half second, from the tube)
    {
        const AmmoType* spinType = Type();
        if (std::getenv("GPDBG_SHOT") && _flown == 0)
        {
            LOG_INFO(AI, "GPDBG missile launch at {:.2f} {:.2f} {:.2f} dir {:.3f} {:.3f} {:.3f} speed {:.3f} {:.3f} {:.3f}",
                     Position().X(), Position().Y(), Position().Z(), Direction().X(), Direction().Y(), Direction().Z(),
                     Speed().X(), Speed().Y(), Speed().Z());
        }
        _flown += deltaT;
        // (a two-jet missile's launch smoke: where it left, and thrown back
        // behind the launcher some 7 m, over its first half second)
        if (_launchCloud)
        {
            if (!_launchSet)
            {
                _launchPos = Position();
                _launchDir = Direction();
                _launchSet = true;
            }
            if (_flown < 0.6f)
            {
                _launchCloud->Simulate(_launchPos - _launchDir * (_flown * 12.0f), VUp * 0.5f, deltaT);
            }
        }
        if (std::getenv("GPDBG_SHOT") && static_cast<int>(_flown * 4) != static_cast<int>((_flown - deltaT) * 4))
        {
            LOG_INFO(AI, "GPDBG missile at {:.2f} s: {:.1f} {:.1f} {:.1f}", _flown, Position().X(), Position().Y(), Position().Z());
        }
        if (spinType->flightSpin != 0 && deltaT > 0)
        {
            Matrix3 roll(MRotationZ, spinType->flightSpin * 2 * H_PI * deltaT);
            Matrix3 orient = Orientation() * roll;
            orient.Orthogonalize();
            SetOrientation(orient);
        }
        if ((spinType->corkscrew > 0 || spinType->wobble > 0) && _speed.SquareSize() > 1)
        {
            const Vector3 along = _speed.Normalized();
            Vector3 side = VUp.CrossProduct(along);
            if (side.SquareSize() > 1e-4f)
            {
                side.Normalize();
                const Vector3 up = along.CrossProduct(side);
                Vector3 offset = VZero;
                if (spinType->corkscrew > 0)
                {
                    const float a = _flown * spinType->corkscrewSpin * 2 * H_PI;
                    const float r = spinType->corkscrew * std::min(1.0f, _flown / 0.5f);
                    offset += (side * std::cos(a) + up * std::sin(a)) * r;
                }
                // (the weave: two slow waves sideways, a little up and down, random
                // in phase; growing in over its first second)
                if (spinType->wobble > 0)
                {
                    if (_wobblePhase[0] < 0)
                    {
                        _wobblePhase[0] = GRandGen.RandomValue() * 2 * H_PI;
                        _wobblePhase[1] = GRandGen.RandomValue() * 2 * H_PI;
                    }
                    // (none off the rail: it grows in over its second second, the
                    // gunner's first corrections made)
                    const float grow = std::clamp(_flown - 1.0f, 0.0f, 1.0f);
                    const float across = 0.65f * std::sin(_flown * 0.7f * 2 * H_PI + _wobblePhase[0]) +
                                         0.35f * std::sin(_flown * 1.9f * 2 * H_PI + _wobblePhase[1]);
                    const float vertical = 0.3f * std::sin(_flown * 1.3f * 2 * H_PI + _wobblePhase[1]);
                    offset += (side * across + up * vertical) * (spinType->wobble * grow);
                }
                SetPosition(Position() + offset - _spiral);
                _spiral = offset;
            }
        }
    }
    DirectionWorldToModel(_modelSpeed, _speed);

    ApplyForces(deltaT, force, torque, friction, torqueFriction);
}

void Missile::Sound(bool inside, float deltaT)
{
    const SoundPars& sound = Type()->_soundEngine;
    if (_engine == Thrust)
    {
        if (!_soundEngine && sound.name.GetLength() > 0)
        {
            _soundEngine = GSoundScene->OpenAndPlay(sound.name, Position(), Speed());
        }
        if (_soundEngine)
        {
            float coef = _thrust * (1.0 / 800);
            _soundEngine->SetVolume(sound.vol * coef, sound.freq);
            _soundEngine->SetPosition(Position(), Speed());
        }
    }
    else
    {
        _soundEngine.Free();
    }
    base::Sound(inside, deltaT);
}

void Missile::UnloadSound()
{
    _soundEngine.Free();
    base::UnloadSound();
}

Missile::~Missile() = default;

DEFINE_CASTING(IlluminatingShell)
DEFINE_FAST_ALLOCATOR(IlluminatingShell)

#define ILL_TTL 17.0F
#define ILL_EXPL 2.0F

namespace
{
// the illuminating shells and flares about (IlluminatingShell), for FlareLightAt
std::vector<const IlluminatingShell*> s_flares;
} // namespace

float Poseidon::FlareLightAt(Vector3Par at)
{
    float lit = 0;
    for (const IlluminatingShell* flare : s_flares)
    {
        lit = std::max(lit, flare->LightAt(at));
    }
    return lit;
}

IlluminatingShell::~IlluminatingShell()
{
    s_flares.erase(std::remove(s_flares.begin(), s_flares.end(), this), s_flares.end());
}

float IlluminatingShell::LightAt(Vector3Par at) const
{
    if (!_light)
    {
        return 0;
    }
    // (a parachute flare, brightness 2, lights about 250 m round as nearly as
    // day under it, fading out to its edge)
    const float reach = 250.0f * std::sqrt(std::max(_brightness, 0.1f) * 0.5f);
    const float dist = Position().Distance(at);
    return std::clamp(1.2f * (1 - dist / reach), 0.0f, 0.9f);
}

IlluminatingShell::IlluminatingShell(EntityAI* parent, const AmmoType* type)
    : base(parent, type), _lightColor(1.0, 1.0, 1.0)
{
    s_flares.push_back(this);
    _timeToLive = ILL_TTL;
    _airFriction = -0.0005;

    const ParamEntry& cls = *type->_par;
    _lightColor = GetColor(cls >> "lightColor");
    _burnTime = ILL_TTL - ILL_EXPL;
    _illumDelay = ILL_EXPL;
    if (cls.FindEntry("illumDelay"))
    {
        // (lit soon after it is out: a decoy flare)
        _illumDelay = cls >> "illumDelay";
        _burnTime = cls.FindEntry("illumTime") ? static_cast<float>(cls >> "illumTime") : _burnTime;
        _timeToLive = _illumDelay + _burnTime;
    }
    _brightness = cls.FindEntry("lightBrightness") ? static_cast<float>(cls >> "lightBrightness") : 2.0f;
    _litFriction = cls.FindEntry("litFriction") ? static_cast<float>(cls >> "litFriction") : -1.1f; // (about 3 m/s)
    // (some of them spiral as they come down: a few metres across, a turn in 6 to 12 s)
    if (GRandGen.RandomValue() < 0.45f)
    {
        _spiral = 1.0f + 2.5f * GRandGen.RandomValue();
        _spiralTurn = (GRandGen.RandomValue() < 0.5f ? 1.0f : -1.0f) * 2 * H_PI / (6.0f + 6.0f * GRandGen.RandomValue());
        _spiralAt = GRandGen.RandomValue() * 2 * H_PI;
    }
    if (const ParamEntry* trail = cls.FindEntry("Smoke"))
    {
        _trail.Load(*trail);
        _hasTrail = true;
    }
    if (cls.FindEntry("illumAtApex") && static_cast<bool>(cls >> "illumAtApex"))
    {
        _atApex = true;
        _timeToLive = 150;
        if (cls.FindEntry("illumTime"))
        {
            _burnTime = cls >> "illumTime";
        }
    }
}

void IlluminatingShell::Simulate(float deltaT, SimulationImportance prec)
{
    base::Simulate(deltaT, prec);
    _age += deltaT;
    if (_light && _hasTrail)
    {
        _trail.Simulate(Position(), Speed(), deltaT, prec);
    }
    if (!_light && (_atApex ? _speed[1] < 0 : _age >= _illumDelay))
    {
        if (_atApex)
        {
            _timeToLive = _burnTime;
        }
        _light = new LightPointOnVehicle(GLOB_SCENE->Preloaded(SphereLight), _lightColor, Color(HBlack), this,
                                         Vector3(0, 0, -0.5));
        _light->SetBrightness(_brightness);
        GLOB_SCENE->AddLight(_light);

        _airFriction = _litFriction;

        RString name = RString("onFlare.sqs");
        if (QIFStreamB::FileExist(Poseidon::GetMissionDirectory() + name))
        {
            GameArrayType color;
            color.Add(_lightColor.R());
            color.Add(_lightColor.G());
            color.Add(_lightColor.B());
            GameArrayType arguments;
            arguments.Add(color);
            arguments.Add(GameValueExt(_parent));

            Script* script = new Script(name, arguments);
            GWorld->AddScript(script);
            GWorld->SimulateScripts();
        }
    }
    // under its parachute (a parachute's slow fall, not a decoy's): drifting
    // with the wind, and some of them swinging round as they come down
    if (_light && _litFriction < -0.5f)
    {
        Vector3 horizontal = GLandscape ? GLandscape->GetWind() : VZero;
        horizontal[1] = 0;
        if (_spiral > 0)
        {
            _spiralAt += _spiralTurn * deltaT;
            horizontal += Vector3(-std::sin(_spiralAt), 0, std::cos(_spiralAt)) * (_spiral * std::fabs(_spiralTurn));
        }
        const float k = std::min(deltaT * 1.5f, 1.0f);
        _speed[0] += (horizontal[0] - _speed[0]) * k;
        _speed[2] += (horizontal[2] - _speed[2]) * k;
    }
    float fade = GRandGen.PlusMinus(0.8, 0.2);
    if (_light)
    {
        _light->SetDiffuse(_lightColor * fade);
    }
}

void IlluminatingShell::SetLight(ColorVal color)
{
    _lightColor = color;
}

NetworkMessageType IlluminatingShell::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCCreate:
            return NMTCreateShot;
        case NMCUpdateGeneric:
        case NMCUpdateDammage:
            return base::GetNMType(cls);
        case NMCUpdatePosition:
            return Entity::GetNMType(cls);
        default:
            return base::GetNMType(cls);
    }
}

LSError IlluminatingShell::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("lightColor", _lightColor, 1))
    return LSOK;
}

DEFINE_CASTING(SmokeShell)
DEFINE_FAST_ALLOCATOR(SmokeShell)

#define SMOKE_TTL 60.0F

namespace
{
// the target markers about (SmokeShell::_marker), registered as they are made
std::vector<const SmokeShell*> s_markers;
} // namespace

void Poseidon::ActiveMarkers(std::vector<const SmokeShell*>& out)
{
    out.clear();
    for (const SmokeShell* marker : s_markers)
    {
        if (marker->IsMarker())
        {
            out.push_back(marker);
        }
    }
}

SmokeShell::~SmokeShell()
{
    if (_marker)
    {
        s_markers.erase(std::remove(s_markers.begin(), s_markers.end(), this), s_markers.end());
    }
}

SmokeShell::SmokeShell(EntityAI* parent, const AmmoType* type) : base(parent, type)
{
    _timeToLive = SMOKE_TTL;
    _airFriction = -0.0005;

    const ParamEntry& cls = *type->_par;
    _smoke.Load(cls >> "Smoke");
    _smoke.SetColor(GetColor(cls >> "smokeColor"));
    EffectTuning::TuneSmokeColumn(_smoke, EffectTuning::SmokeGrenadeSmoke); // (the owner 12-09)
    _onImpact = cls.FindEntry("smokeOnImpact") && static_cast<bool>(cls >> "smokeOnImpact");
    if (cls.FindEntry("smokeTime"))
    {
        _timeToLive = cls >> "smokeTime";
    }
    // a target marker for aircraft: red smoke, the IR strobe (the owner 12-02)
    _marker = cls.FindEntry("marker") && static_cast<int>(cls >> "marker") != 0;
    _irStrobe = cls.FindEntry("irStrobe") && static_cast<int>(cls >> "irStrobe") != 0;
    if (_marker)
    {
        _markerSide = parent ? parent->GetTargetSide() : TSideUnknown;
        LOG_INFO(AI, "Target marker out ({}, side {})", _irStrobe ? "IR strobe" : "red smoke", static_cast<int>(_markerSide));
        s_markers.push_back(this);
    }
}

void SmokeShell::Simulate(float deltaT, SimulationImportance prec)
{
    Point3 position = Position();

    Vector3 accel = _speed * (_speed.Size() * _airFriction);
    accel[1] -= G_CONST;

    float surfaceY = GLandscape->SurfaceY(position[0], position[2]);

    _initDelay -= deltaT;
    if (_initDelay <= 0)
    {
        if (!_onImpact || _landed)
        {
            _timeToLive -= deltaT;
        }
        if (_timeToLive < 0)
        {
            _delete = true;
        }

        position += _speed * deltaT;
        if (position[1] > surfaceY + 1e-3)
        {
            _speed += accel * deltaT;
        }
    }

    if (position[1] < surfaceY)
    {
        position[1] = surfaceY;
        _speed = VZero;
        _landed = true;
    }
    if (deltaT > 0)
    {
        CollisionBuffer collision;
        GLandscape->ObjectCollision(collision, this, _parent, Position(), position, 0);

        int nCol = 0;
        for (int i = 0; i < collision.Size(); i++)
        {
            // info.pos is relative to object
            const CollisionInfo& info = collision[i];
            if (info.object)
            {
                nCol++;
            }
        }
        if (nCol > 0)
        {
            position[1] = surfaceY;
            _speed = VZero;
            _landed = true;
        }
    }

    Move(position);
    if (_irStrobe)
    {
        // the IR strobe: no smoke; a flash a tenth of a second long once a
        // second, seen only through NVGs and thermal sights (the owner 12-02)
        _age += deltaT;
        if (!_strobe && GScene)
        {
            _strobe = new LightPointOnVehicle(GScene->Preloaded(SphereLight), Color(0.9, 0.95, 1), Color(HBlack), this,
                                              Vector3(0, 0.1f, 0));
            _strobe->SetInfrared(true);
            GScene->AddLight(_strobe);
        }
        if (_strobe)
        {
            const bool flash = std::fmod(_age, 1.0f) < 0.1f;
            const bool seen = GEngine && (GEngine->GetNightVision() || GEngine->GetThermal() != 0);
            _strobe->SetBrightness(flash && seen ? 3.0f : 0.0f);
        }
    }
    else if (!_onImpact || _landed)
    {
        _smoke.Simulate(Position(), Speed(), deltaT, prec);
    }
}

LSError SmokeShell::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    return LSOK;
}

DEFINE_FAST_ALLOCATOR(ShotBullet)
DEFINE_CASTING(ShotBullet)

ShotBullet::ShotBullet(EntityAI* parent, const AmmoType* type) : ShotShell(parent, type)
{
    _timeToLive = 3;
    _shape = GScene->Preloaded(BulletLine);

    _beg = VZero;
    _end = VZero;

    float width = type->hit * (1.0 / 20);
    saturate(width, 0.1, 2);

    // Which rounds are tracers is decided per shot (EffectTuning::IsTracer), so
    // tracer rounds use the full tracer colour at every difficulty, at least
    // at its own strength.
    PackedColor color = type->_tracerColor;
    saturateMax(width, 1);
    float a8 = floatMax(color.A8() * width, EffectTuning::TracerMinAlpha * 255);
    saturate(a8, 0, 255);
    color.SetA8(toInt(a8));
    SetConstantColor(color);
}

void ShotBullet::SetBeg(Vector3Val beg)
{
    _beg = beg;
}

void ShotBullet::SetEnd(Vector3Val end)
{
    if (_beg.SquareSize() <= 1e-6)
    {
        _beg = end;
    }
    _end = end;
}

void ShotBullet::StartFrame()
{
    if (_end.SquareSize() < 1e-6)
    {
        _end = Position();
    }
    SetBeg(_end);
}

inline void ShotBullet::DoDraw(int level, ClipFlags clipFlags, const FrameBase& pos)
{
    if (TracerTail().Distance2(_end) < 0.1)
    {
        return;
    }

    // a streak of a set width in metres rather than the stock 3-pixel line
    const float pixelsPerMetre = 0.5f * GEngine->Width() * GScene->GetCamera()->InvLeft();
    const float screenHeight = GEngine->Height();
    GEngine->SetLine3DWidth(EffectTuning::TracerWidth * pixelsPerMetre, EffectTuning::TracerMinScreen * screenHeight,
                            EffectTuning::TracerMaxScreen * screenHeight);
    GEngine->SetLine3DTailAlpha(EffectTuning::TracerTailAlpha); // bright at the bullet, fading to the tail
    DrawLines(level, clipFlags, *this);
    GEngine->ResetLine3DWidth();
}

int ShotBullet::PassNum(int lod)
{
    return 2; // alpha pass
}

bool ShotBullet::IsAnimated(int level) const
{
    return true;
}

bool ShotBullet::IsAnimatedShadow(int level) const
{
    return false;
}

void ShotBullet::Animate(int level)
{
    // The bullet line's face runs from its second point to its first, so the
    // tail (which DrawLine fades) is set as the second point.
    ObjectLine::SetPos(_shape, PositionWorldToModel(_end), PositionWorldToModel(TracerTail()));
}

void ShotBullet::Deanimate(int level)
{
    ObjectLine::SetPos(_shape, VZero, VForward);
}

void ShotBullet::AnimatedMinMax(int level, Vector3* minMax)
{
    Shape* shape = _shape->Level(level);
    PoseidonAssert(shape->NVertex() == 2);
    Vector3 v0 = shape->Pos(0);
    Vector3 v1 = shape->Pos(1);
    minMax[0] = v0, minMax[1] = v0;
    CheckMinMax(minMax[0], minMax[1], v1);
}
void ShotBullet::AnimatedBSphere(int level, Vector3& bCenter, float& bRadius, bool isAnimated)
{
    Shape* shape = _shape->Level(level);
    PoseidonAssert(shape->NVertex() == 2);
    Vector3 v0 = shape->Pos(0);
    Vector3 v1 = shape->Pos(1);
    bCenter = (v0 + v1) * 0.5f;
    bRadius = v0.Distance(v1) * 0.5f;
}

void ShotBullet::Draw(int level, ClipFlags clipFlags, const FrameBase& pos)
{
#if !ALPHA_SPLIT
    DoDraw(level, clipFlags, pos);
#endif
}

#if ALPHA_SPLIT
void ShotBullet::DrawAlpha(int level, ClipFlags clipFlags, const FrameBase& pos)
{
    DoDraw(level, clipFlags, pos);
}
#endif

namespace Poseidon
{
namespace
{
Vector3 GPlayerImpact = VZero;
float GPlayerImpactTime = -1e9f;
} // namespace

void NotePlayerImpact(const EntityAI* shooter, Vector3Par pos)
{
    if (std::getenv("GPDBG_SHOT") && shooter)
    {
        LOG_INFO(AI, "GPDBG impact {:.2f} {:.2f} {:.2f}", pos.X(), pos.Y(), pos.Z());
    }
    if (shooter && GWorld && shooter == GWorld->PlayerOn())
    {
        GPlayerImpact = pos;
        GPlayerImpactTime = Glob.time.toFloat();
    }
}

bool LastPlayerImpact(Vector3& pos, float& time)
{
    pos = GPlayerImpact;
    time = GPlayerImpactTime;
    return GPlayerImpactTime > -1e8f;
}

Shot* NewShot(EntityAI* parent, const AmmoType* type, Object* target)
{
    // heard from afar it echoes (no echo for a suppressed round)
    if (parent && GSoundScene && type->audibleFire >= EffectTuning::EchoMinAudible)
    {
        GSoundScene->PlayDistantEcho(parent->Position(), type->hit, false);
    }
    Shot* v = nullptr;
    type->VehicleAddRef();
    switch (type->_simulation)
    {
        case AmmoShotShell:
            v = new ShotShell(parent, type);
            break;
        case AmmoShotMissile:
            v = new Missile(parent, type, target);
            break;
        case AmmoShotRocket:
            v = new Missile(parent, type, target);
            break;
        case AmmoShotBullet:
            v = new ShotBullet(parent, type);
            break;
        case AmmoShotIlluminating:
            v = new IlluminatingShell(parent, type);
            break;
        case AmmoShotSmoke:
            v = new SmokeShell(parent, type);
            break;
        case AmmoShotTimeBomb:
            v = new TimeBomb(parent, type);
            break;
        case AmmoShotPipeBomb:
            v = new PipeBomb(parent, type);
            break;
        case AmmoShotMine:
            v = new Mine(parent, type);
            break;
        default:
            LOG_ERROR(Physics, "Unsupported ammo type (type name {})", (const char*)type->GetName());
            return nullptr;
    }
    type->VehicleRelease();
    return v;
}
} // namespace Poseidon

EntityAI* Shot::GetOwner() const
{
    return _parent;
}

// Sparks off metal where a round struck (other entities: a helicopter part hit).
bool Poseidon::Missile::HeatSeeking() const
{
    // (the infantry's and the vehicles' anti-aircraft missiles: air-locking
    // heat seekers, their ammo marked airLock rather than irLock)
    return Type()->irLock || Type()->airLock;
}

void Poseidon::HitSparks(Vector3Par pos, Vector3Par travel, float count)
{
    SparkBurst(pos, travel, count);
}

namespace Poseidon
{
// A heavy shell's burst (fire and smoke after the flash, not the flash alone):
// artillery the campaign fires, or a mortar's or a howitzer's round (its class
// or a base of it named for the mortar, the M198's M795); not a tank gun's HE
bool Shot::BigBlast() const
{
    if (_bigBlast)
    {
        return true;
    }
    const ParamClass* ammo = (Pars >> "CfgAmmo").GetClassInterface();
    const ParamClass* cls = Type()->GetParamEntry().GetClassInterface();
    for (int guard = 0; cls && guard < 16; guard++)
    {
        std::string name = static_cast<const char*>(cls->GetName());
        for (char& c : name)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (name.find("mortar") != std::string::npos || name.rfind("gr_m795", 0) == 0)
        {
            return true;
        }
        const char* base = cls->GetBaseName();
        cls = base && ammo ? ammo->GetClass(base) : nullptr;
    }
    return false;
}
} // namespace Poseidon
