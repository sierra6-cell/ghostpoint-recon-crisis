
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/World/Entities/Vehicles/TankOrCar.hpp>
#include <Poseidon/World/Scene/Thing.hpp>

#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Network/Network.hpp>
#include <Random/randomGen.hpp>

#include <Poseidon/Graphics/Rendering/Draw/SpecLods.hpp>
#include <cmath>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>

namespace Poseidon
{
using namespace Foundation;

TankOrCarType::TankOrCarType(const ParamEntry* param)
    : base(param), _pilotPos(VZero), _outPilotPos(VZero), _outPilotOnTurret(false)
{
}

void TankOrCarType::Load(const ParamEntry& par)
{
    base::Load(par);
    _canFloat = par >> "canFloat";
}

void TankOrCarType::InitShape()
{
    base::InitShape();

    _brakeLights.Init(_shape, "brzdove svetlo", nullptr);

    // the parts its wreck can lose: those the mod's build made a thing of
    // (GR_Wreck_<model>_Turret, _Wheel, _TrackL, _TrackR)
    _wreckParts.clear();
    if (Shape* first = _shape->Level(0))
    {
        std::string key = static_cast<const char*>(_shape->GetName());
        for (char& c : key)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        key = key.substr(key.find_last_of("\\/") == std::string::npos ? 0 : key.find_last_of("\\/") + 1);
        if (const size_t dot = key.rfind('.'); dot != std::string::npos)
        {
            key.resize(dot);
        }
        _autoloader = key.find("t72") != std::string::npos || key.find("t80") != std::string::npos;
        const ParamEntry& vehicles = Pars >> "CfgVehicles";
        auto add = [&](const std::string& selection, const std::string& part, WreckKind kind)
        {
            const std::string thing = "GR_Wreck_" + key + "_" + part;
            if (first->FindNamedSel(selection.c_str()) < 0 || !vehicles.FindEntry(thing.c_str()))
            {
                return;
            }
            WreckPart w;
            w.selection = selection.c_str();
            w.thing = thing.c_str();
            w.kind = kind;
            w.section.Init(_shape, selection.c_str(), nullptr);
            _wreckParts.push_back(w);
        };
        add("otocvez", "Turret", WreckKind::Turret);
        add("pasoffsetl", "TrackL", WreckKind::Track);
        add("pasoffsetp", "TrackR", WreckKind::Track);
        for (int i = 1; i <= 8; i++)
        {
            add("kolol" + std::to_string(i), "Wheel", WreckKind::Wheel);
            add("kolop" + std::to_string(i), "Wheel", WreckKind::Wheel);
        }
    }

    const ParamEntry& par = *_par;

    _speedIndicator.Init(_shape, par >> "IndicatorSpeed");
    _speedIndicator2.Init(_shape, par >> "IndicatorSpeed2");
    _rpmIndicator.Init(_shape, par >> "IndicatorRPM");

    int level = _shape->FindLevel(VIEW_CARGO);
    if (level >= 0)
    {
        Shape* oShape = _shape->LevelOpaque(level);
        oShape->MakeCockpit();
    }
    level = _shape->FindLevel(VIEW_PILOT);
    if (level >= 0)
    {
        Shape* oShape = _shape->LevelOpaque(level);
        oShape->MakeCockpit();
    }
    level = _shape->FindLevel(0);
    if (level >= 0)
    {
        Shape* oShape = _shape->LevelOpaque(level);
        _outPilotPos = oShape->NamedPosition("pilot");
        int index = oShape->FindNamedSel("otocVez");
        int pIndex = oShape->PointIndex("pilot");
        if (index >= 0 && pIndex >= 0)
        {
            const Selection& turret = oShape->NamedSel(index);
            if (turret.IsSelected(pIndex))
            {
                _outPilotOnTurret = true;
            }
        }
    }

    GetValue(_gearSound, par >> "soundGear");
    _hasExhaust = _shape->MemoryPointExists("vyfuk start");
    Vector3 beg = _shape->MemoryPoint("vyfuk start");
    Vector3 end = _shape->MemoryPoint("vyfuk konec");
    _exhaustPos = end;
    _exhaustDir = (end - beg);
    _exhaustDir.Normalize();

    DEF_HIT_CFG(_shape, _engineHit, par >> "HitEngine", GetArmor());

    // where a damaged engine smokes from: the middle of its hit point (else
    // the exhaust, else the middle of the vehicle)
    _enginePos = _hasExhaust ? _exhaustPos : VZero;
    if (Shape* hitpoints = _shape->HitpointsLevel(); hitpoints && _engineHit.GetSelection() >= 0)
    {
        const NamedSelection& sel = hitpoints->NamedSel(_engineHit.GetSelection());
        if (sel.Size() > 0)
        {
            Vector3 sum = VZero;
            for (int i = 0; i < sel.Size(); i++)
            {
                sum += hitpoints->Pos(sel[i]);
            }
            _enginePos = sum / static_cast<float>(sel.Size());
        }
    }
}

// To a thermal sight: its main gun's barrel (warm from firing, cooling over
// minutes), its engine deck and its exhaust (warm running, cooling off)
int TankOrCar::ThermalHotspots(float out[24]) const
{
    int n = 0;
    auto spot = [&](Vector3Par a, Vector3Par b, float radius, float warmth)
    {
        if (n >= 3 || warmth <= 0.01f)
        {
            return;
        }
        float* o = out + n * 8;
        o[0] = a.X(), o[1] = a.Y(), o[2] = a.Z(), o[3] = radius;
        o[4] = b.X(), o[5] = b.Y(), o[6] = b.Z(), o[7] = warmth;
        n++;
    };
    if (IsDammageDestroyed())
    {
        return 0; // (a wreck: hot all over)
    }
    // the barrel: the first gun's (a cannon's long and thick, a machine gun's not)
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const WeaponModeType* mode = GetWeaponMode(i);
        const AmmoType* ammo = mode ? mode->_ammo : nullptr;
        if (!ammo || (ammo->_simulation != AmmoShotShell && ammo->_simulation != AmmoShotBullet))
        {
            continue;
        }
        const bool cannon = ammo->_simulation == AmmoShotShell;
        const Vector3 muzzle = PositionModelToWorld(GetWeaponPoint(i));
        const Vector3 breech = muzzle - GetWeaponDirection(i) * (cannon ? 4.5f : 1.0f);
        spot(muzzle, breech, cannon ? 0.25f : 0.09f, 0.9f * BarrelHeat());
        break;
    }
    const float engine = EngineHeat();
    spot(PositionModelToWorld(Type()->_enginePos), PositionModelToWorld(Type()->_enginePos), std::max(1.0f, GetRadius() * 0.28f),
         0.3f * engine);
    if (Type()->_hasExhaust)
    {
        const Vector3 at = PositionModelToWorld(Type()->_exhaustPos);
        spot(at, at - DirectionModelToWorld(Type()->_exhaustDir) * 0.6f, 0.5f, 0.55f * engine);
    }
    if (std::getenv("GPDBG_HOT"))
    {
        static float last = -10;
        if (Glob.time.toFloat() - last > 1)
        {
            last = Glob.time.toFloat();
            LOG_INFO(AI, "GPDBG hot {}: barrel {:.2f} engine {:.2f} spots {}", (const char*)GetDebugName(), BarrelHeat(), engine, n);
        }
    }
    return n;
}

TankOrCar::TankOrCar(VehicleType* name, Person* driver)
    : base(name, driver), _pilotBrake(false), _lastPilotBrake(Glob.time - 60), _freeFallUntil(Glob.time - 60)
{
    float exhaustSize = GetMass() * (1.0 / 16000);
    saturate(exhaustSize, 0.3, 3);
    _exhaust.SetSize(exhaustSize);
    EffectTuning::TuneExhaust(_exhaust); // (thin, close to it; the owner 12-09)
}

void TankOrCar::AnimateSpeedIndicator(Matrix4& trans, int level)
{
    trans = MIdentity;
    int selection = Type()->_speedIndicator.GetSelection(level);
    if (selection >= 0)
    {
        AnimateMatrix(trans, level, selection);
    }
}

void TankOrCar::Animate(int level)
{
    if (!_shape->Level(level))
    {
        return;
    }
    float value = fabs(ModelSpeed()[2]);
    Matrix4 speedAnim;
    AnimateSpeedIndicator(speedAnim, level);

    Type()->_speedIndicator.SetValue(_shape, level, value, speedAnim);
    Type()->_speedIndicator2.SetValue(_shape, level, value);
    value = _rpm;
    Type()->_rpmIndicator.SetValue(_shape, level, value);

    // avoid flashing brake lights
    if (_pilotBrake && EngineIsOn())
    {
        _lastPilotBrake = Glob.time;
    }
    if (_lastPilotBrake > Glob.time - 0.4)
    {
        Type()->_brakeLights.Unhide(_shape, level);
    }
    else
    {
        Type()->_brakeLights.Hide(_shape, level);
    }
    base::Animate(level);
    // (its wreck's parts thrown off: gone from it while it is drawn, shrunk away
    // into its middle, after its own animations)
    for (size_t i = 0; _wreckShed && i < Type()->_wreckParts.size(); i++)
    {
        if (_wreckShed & (1u << i))
        {
            Type()->_wreckParts[i].section.TransformOver(_shape, Matrix4(MScale, 0.001f), level);
        }
    }
}

void TankOrCar::Deanimate(int level)
{
    if (!_shape->Level(level))
    {
        return;
    }
    for (size_t i = 0; _wreckShed && i < Type()->_wreckParts.size(); i++)
    {
        if (_wreckShed & (1u << i))
        {
            Type()->_wreckParts[i].section.Restore(_shape, level);
        }
    }
    base::Deanimate(level);
}

void TankOrCar::Destroy(EntityAI* killer, float overkill, float minExp, float maxExp)
{
    const bool wasAlive = !_isDead && _wreckShed == 0 && !_shedPending;
    base::Destroy(killer, overkill, minExp, maxExp);
    if (wasAlive)
    {
        // (burnt all over: each part of it as black as the rest, its turret's
        // too, not only those the blow that killed it reached)
        for (int i = 0; i < GetType()->GetHitPoints().Size(); i++)
        {
            ChangeHit(i, floatMax(GetHitCont(*GetType()->GetHitPoints()[i]), WreckCharBase()));
        }
        // (thrown once the fireball has begun, not before it: Simulate; the
        // turret's fate decided now, so the blast can come at once if it goes)
        if (_forceToss < 0 && !Type()->_wreckParts.empty())
        {
            _forceToss = GRandGen.RandomValue() < (Type()->_autoloader ? 0.65f : 0.12f) ? 1 : 0;
        }
        _shedPending = true;
        _shedAt = -1;
    }
}

// The angular momentum that spins `body` at `omega` (rad/s, world): by its own
// inertia (its geometry's masses), turned as it is turned
Vector3 MomentumFor(const Vehicle& body, Vector3Par omega)
{
    const Matrix3 inertia = body.InvInertia().InverseGeneral();
    const Matrix3 turn = body.Orientation();
    return turn * (inertia * (turn.InverseRotation() * omega));
}

// Destroyed: its turret tossed (a Soviet autoloader's carousel cooking off
// most often, others now and then), a road wheel or two and a track thrown
// off, each a tumbling thing where it was (the turret turned as it stood),
// gone from the wreck
void TankOrCar::ShedWreckParts()
{
    const auto& parts = Type()->_wreckParts;
    Shape* first = _shape->Level(0);
    if (parts.empty() || !first || !GWorld)
    {
        return;
    }
    const bool toss = _forceToss >= 0 ? _forceToss != 0 : GRandGen.RandomValue() < (Type()->_autoloader ? 0.65f : 0.12f);
    for (size_t i = 0; i < parts.size() && i < 32; i++)
    {
        const auto& part = parts[i];
        const bool shed = part.kind == TankOrCarType::WreckKind::Turret  ? toss
                          : part.kind == TankOrCarType::WreckKind::Track ? GRandGen.RandomValue() < (toss ? 0.6f : 0.35f)
                                                                         : GRandGen.RandomValue() < (toss ? 0.3f : 0.15f);
        const int sel = first->FindNamedSel(part.selection);
        const bool all = std::getenv("GP_TEST_WRECKALL") != nullptr; // (tests: every part shed)
        if (!(shed || all) || sel < 0)
        {
            continue;
        }
        const NamedSelection& points = first->NamedSel(sel);
        if (points.Size() == 0)
        {
            continue;
        }
        Vector3 lo = first->Pos(points[0]), hi = lo;
        for (int k = 1; k < points.Size(); k++)
        {
            const Vector3 p = first->Pos(points[k]);
            lo = Vector3(std::min(lo.X(), p.X()), std::min(lo.Y(), p.Y()), std::min(lo.Z(), p.Z()));
            hi = Vector3(std::max(hi.X(), p.X()), std::max(hi.Y(), p.Y()), std::max(hi.Z(), p.Z()));
        }
        const Vector3 middle = (lo + hi) * 0.5f;
        Ref<Entity> thing = NewNonAIVehicle(RString(part.thing), RString());
        if (!thing)
        {
            continue;
        }
        _wreckShed |= 1u << i;
        // (where it was: turned as its animation turns it, the turret as it stood)
        Matrix4 anim(MIdentity);
        AnimateMatrix(anim, 0, sel);
        Matrix4 local(MTranslation, middle);
        thing->SetTransform(Transform() * anim * local);
        // (thrown: the turret high on the blast, a wheel or a track off to its side)
        const Vector3 aside = DirectionModelToWorld(Vector3(middle.X() >= 0 ? 1.0f : -1.0f, 0, 0));
        Vector3 speed = Speed();
        float spin = 1;
        switch (part.kind)
        {
            case TankOrCarType::WreckKind::Turret:
            {
                // (up on the blast, and off to one side: it comes down beside the hull)
                const float a = GRandGen.RandomValue() * 6.2831853f;
                speed += VUp * GRandGen.Gauss(7.0f, 11.0f, 17.0f) +
                         Vector3(std::sin(a), 0, std::cos(a)) * GRandGen.Gauss(2.5f, 4.5f, 7.0f);
            }
                spin = 1.5f;
                break;
            case TankOrCarType::WreckKind::Wheel:
                speed += VUp * GRandGen.Gauss(2.0f, 5.0f, 9.0f) + aside * GRandGen.Gauss(2.0f, 5.0f, 9.0f);
                spin = 3;
                break;
            case TankOrCarType::WreckKind::Track:
                speed += VUp * GRandGen.Gauss(1.0f, 2.0f, 3.5f) + aside * GRandGen.Gauss(0.5f, 1.5f, 3.0f);
                spin = 1;
                break;
        }
        thing->SetSpeed(speed);
        // (clear of the hull it starts inside before it can strike it)
        if (Thing* part = dyn_cast<Thing>(thing.GetRef()))
        {
            part->IgnoreObjectsFor(0.8f);
        }
        if (Vehicle* body = dyn_cast<Vehicle>(thing.GetRef()))
        {
            Vector3 turn = Vector3(GRandGen.RandomValue() * 2 - 1, GRandGen.RandomValue() * 2 - 1, GRandGen.RandomValue() * 2 - 1);
            // (the turret tumbling end over end in its flight, about its side axis)
            if (part.kind == TankOrCarType::WreckKind::Turret)
            {
                turn = DirectionAside() * (GRandGen.RandomValue() < 0.5f ? -2.5f : 2.5f) + turn * 0.4f;
            }
            // (a track rolled over about the hull's length, outward: it falls flat)
            if (part.kind == TankOrCarType::WreckKind::Track)
            {
                turn = Direction() * (middle.X() >= 0 ? -2.5f : 2.5f) + turn * 0.3f;
            }
            body->SetAngMomentum(MomentumFor(*body, turn * spin));
        }
        // (tests: shed where it stood, not thrown: GPDBG_NOTHROW)
        if (std::getenv("GPDBG_NOTHROW"))
        {
            thing->SetSpeed(VZero);
            if (Vehicle* body = dyn_cast<Vehicle>(thing.GetRef()))
            {
                body->SetAngMomentum(VZero);
            }
        }
        GWorld->AddAnimal(thing);
        LOG_INFO(AI, "{}: its wreck sheds {}", (const char*)GetDebugName(), (const char*)part.thing);
        // (some of them burning a while where they come down: the turret more
        // often than not, a wheel or a track now and then)
        const bool turretPart = part.kind == TankOrCarType::WreckKind::Turret;
        // (more of them, and longer, the owner 12-19)
        if (GRandGen.RandomValue() < (turretPart ? 0.8f : 0.5f))
        {
            const float start = Glob.time.toFloat() + GRandGen.Gauss(1.2f, 2.0f, 3.5f);
            _debrisFires.push_back({Ref<Object>(thing.GetRef()), start, start + GRandGen.Gauss(20.0f, 45.0f, 90.0f), turretPart ? 1.3f : 0.55f, 0});
            LOG_INFO(AI, "{}: {} to burn where it lands", (const char*)GetDebugName(), (const char*)part.thing);
        }
    }
}

void TankOrCar::SteadyFlameAt(Vector3Par pos, Vector3Par vel, float size, float life)
{
    static CloudletSource* flames = nullptr;
    if (!flames)
    {
        flames = new CloudletSource(GLOB_SCENE->Preloaded(CloudletFire)); // (never freed, as the others)
        flames->ResetTemperatureTable();
        flames->SetColor(EffectTuning::EmberColor);
        flames->SetAlpha(EffectTuning::EmberAlpha);
        flames->SetFades(0.15f, 0.1f, 0.4f);
        flames->SetClimbRate(0.0f, 0.0f, 0.0f);
    }
    flames->SetTimes(life, 0.7f);
    flames->SetSize(EffectTuning::EmberSize * size * (0.8f + 0.4f * GRandGen.RandomValue()));
    Cloudlet* flame = flames->Drop(pos, vel);
    flame->SetSideSpeed(0, 0, 0, 0); // (no wander: it stays where it is put)
    // (every one kept, not thinned to one in four, or a lone fire has gaps
    // between its flames and pops in and out, the owner 12-19; the size the thinning
    // would have given it)
    flame->SetExact(true);
    flame->SetClimbRate(0, 0, 0);
    flame->ScaleSize(2.0f);
    GLOB_WORLD->AddCloudlet(flame);
}

// the parts it threw that burn where they came down, a while each
// (ShedWreckParts), dying down over their last few seconds; the wreck's own
// fires or not
void TankOrCar::SimulateDebrisFires(float deltaT)
{
    const float life = FlameLife(deltaT);
    for (size_t i = 0; i < _debrisFires.size();)
    {
        DebrisFire& f = _debrisFires[i];
        const float at = Glob.time.toFloat();
        if (!f.thing || at >= f.end)
        {
            _debrisFires.erase(_debrisFires.begin() + i);
            continue;
        }
        if (at >= f.start)
        {
            const float strength = floatMin(1.0f, (f.end - at) / 5.0f);
            for (f.next -= deltaT; f.next <= 0; f.next += 0.22f)
            {
                const Vector3 jitter((GRandGen.RandomValue() - 0.5f) * 0.06f * f.size, 0.0f,
                                     (GRandGen.RandomValue() - 0.5f) * 0.06f * f.size);
                SteadyFlameAt(f.thing->Position() + VUp * (0.2f + 0.3f * f.size) + jitter, VZero,
                              f.size * (0.4f + 0.6f * strength), life);
            }
        }
        i++;
    }
}

void TankOrCar::EngineOn()
{
    if (!EngineWrecked())
    {
        base::EngineOn();
    }
}

void TankOrCar::Simulate(float deltaT, SimulationImportance prec)
{
    if (!_engineOff && EngineWrecked())
    {
        _engineOff = true; // (even on the move)
        OnEvent(EEEngine, false);
        LOG_INFO(AI, "{}: its engine wrecked, stopped", (const char*)GetDebugName());
    }
    if (_isDead)
    {
        SmokeSourceVehicle* smoke = dyn_cast<SmokeSourceVehicle>(GetSmoke());
        if (smoke)
        {
            // (a turret about to be tossed: the blast at once, the owner 12-10)
            float explosionDelay = _shedPending && _forceToss == 1 ? 0.0f : GRandGen.Gauss(0.2f, 0.5f, 1.5f);
            Time explosionTime = Glob.time + explosionDelay;
            smoke->Explode(explosionTime);
            if (_shedPending && _shedAt < 0)
            {
                _shedAt = Glob.time.toFloat() + explosionDelay + EffectTuning::WreckShedAfterBlast;
            }
        }
        // its parts thrown a moment after the fireball begins (at once with no smoke)
        if (_shedPending && (!smoke || _shedAt < 0 || Glob.time.toFloat() >= _shedAt))
        {
            _shedPending = false;
            ShedWreckParts();
        }
        NeverDestroy();
    }
    // a damaged engine smokes, thicker the worse it is (till the wreck's own
    // smoke takes over)
    else if (GetHit(Type()->_engineHit) >= EffectTuning::EngineSmokeDamage && !_engineSmoke)
    {
        const float damage = GetHit(Type()->_engineHit);
        SmokeSourceVehicle* smoke =
            new SmokeSourceOnVehicle(GLOB_SCENE->Preloaded(CloudletBasic), damage, 1, nullptr, this, Type()->_enginePos);
        smoke->SetClimbRate(-0.8f, 0, 3);
        smoke->SetSourceTimes(0, EffectTuning::EngineSmokeTime, EffectTuning::EngineSmokeTime * 0.3f);
        smoke->SetColor(EffectTuning::EngineSmokeColor * (0.5f + 0.5f * damage));
        smoke->SetPosition(PositionModelToWorld(Type()->_enginePos));
        smoke->SetTimes(0.5f, 3);
        smoke->SetFades(1.0f, 0.5f, 3);
        EffectTuning::TuneSmokeColumn(*smoke, EffectTuning::EngineDamageSmoke); // (the owner 12-09)
        GLOB_WORLD->AddAnimal(smoke);
        _engineSmoke = smoke;
    }
    SimulateDebrisFires(deltaT); // (the parts it threw, burning where they came down; tanks and cars)

    base::Simulate(deltaT, prec);
}

float TankOrCar::GetSteerAheadSimul() const
{
    float val = base::GetSteerAheadSimul();
    if (Type()->_canFloat && _waterContact && !_landContact)
    {
        val *= 8;
    }
    return val;
}

float TankOrCar::GetSteerAheadPlan() const
{
    float val = base::GetSteerAheadPlan();
    if (Type()->_canFloat && _waterContact && !_landContact)
    {
        val *= 8;
    }
    return val;
}

float TankOrCar::GetPrecision() const
{
    float val = base::GetPrecision();
    if (Type()->_canFloat && _waterContact)
    {
        val *= 3;
    }
    return val;
}

void TankOrCar::SimulateExhaust(float deltaT, SimulationImportance prec)
{
    if (!EnableVisualEffects(prec))
    {
        return;
    }
    // simulate exhaust smoke
    if (Type()->_hasExhaust && EngineIsOn())
    {
        Vector3 exhaustPos = PositionModelToWorld(Type()->_exhaustPos);
        // (its puffs' size before EffectTuning::TuneExhaust, as the stock speed had it)
        const float exhaustSize = _exhaust.GetSize() / EffectTuning::ExhaustSize;
        float moreThrust = ThrustWanted() - Thrust();
        saturate(moreThrust, 0, 0.2);
        float dammage = GetTotalDammage();
        float intensity = Thrust() * 0.3 + moreThrust * 3 + 0.1;
        if (_gearSound)
        {
            intensity = 1; // gear change produces a visible puff
        }
        intensity += dammage * 0.2;
        intensity *= 1 + dammage;
        float alpha = intensity * 0.3;
        float density = intensity * 0.5 + 0.05;
        _exhaust.SetAlpha(alpha);
        Vector3 cSpeed = DirectionModelToWorld(Type()->_exhaustDir);
        cSpeed *= EffectTuning::ExhaustSpeed * floatMin(1, exhaustSize);

        static Color normColor(0.1, 0.2, 0.35);
        _exhaust.SetColor(normColor * (1 - dammage));
        _exhaust.Simulate(exhaustPos + _speed * 0.1, cSpeed + _speed * 0.7, density, deltaT);
    }
}

NetworkMessageType TankOrCar::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCUpdateGeneric:
            return NMTUpdateTankOrCar;
        default:
            return base::GetNMType(cls);
    }
}

IndicesUpdateTankOrCar::IndicesUpdateTankOrCar()
{
    pilotBrake = -1;
}

void IndicesUpdateTankOrCar::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(pilotBrake)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesUpdateTankOrCar()
{
    using namespace Poseidon;
    return new IndicesUpdateTankOrCar();
}
namespace Poseidon
{

NetworkMessageFormat& TankOrCar::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    switch (cls)
    {
        case NMCUpdateGeneric:
            base::CreateFormat(cls, format);
            format.Add("pilotBrake", NDTBool, NCTNone, DEFVALUE(bool, false),
                       DOC_MSG("State of pilot brake (on / off)"), ET_NOT_EQUAL, ERR_COEF_MODE);
            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

TMError TankOrCar::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCUpdateGeneric:
            TMCHECK(base::TransferMsg(ctx))
            {
                PoseidonAssert(dynamic_cast<const IndicesUpdateTankOrCar*>(ctx.GetIndices()))
                    const IndicesUpdateTankOrCar* indices =
                        static_cast<const IndicesUpdateTankOrCar*>(ctx.GetIndices());

                ITRANSF(pilotBrake)
            }
            break;
        default:
            return base::TransferMsg(ctx);
    }
    return TMOK;
}

float TankOrCar::CalculateError(NetworkMessageContext& ctx)
{
    float error = 0;
    switch (ctx.GetClass())
    {
        case NMCUpdateGeneric:
            error += base::CalculateError(ctx);
            {
                PoseidonAssert(dynamic_cast<const IndicesUpdateTankOrCar*>(ctx.GetIndices()))
                    const IndicesUpdateTankOrCar* indices =
                        static_cast<const IndicesUpdateTankOrCar*>(ctx.GetIndices());

                ICALCERR_NEQ(bool, pilotBrake, ERR_COEF_MODE)
            }
            break;
        default:
            error += base::CalculateError(ctx);
            break;
    }
    return error;
}

} // namespace Poseidon
