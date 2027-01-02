#include <set>
#include <Poseidon/Core/Global.hpp>

#include <Poseidon/World/Entities/Vehicles/Air/Helicopter.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/Core/Config/EngineConfig.hpp>
#include <Poseidon/Core/Config/UserConfig.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>
#include <Poseidon/World/Scene/Thing.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Downwash.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/UI/Locale/StringtableExt.hpp>
#include <Poseidon/Graphics/Textures/TexturePreload.hpp>
#include <Poseidon/Dev/Diag/DiagModes.hpp>

#include <Poseidon/Graphics/Core/TLVertex.hpp>

#include <Poseidon/Game/UiActions.hpp>

#include <Random/randomGen.hpp>

#include <Poseidon/Network/Network.hpp>

#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Graphics/Rendering/Draw/SpecLods.hpp>

#include <Poseidon/Foundation/Enums/EnumNames.hpp>

#include <Poseidon/Foundation/Strings/Mbcs.hpp>
#include <stdint.h>
#include <stdio.h>
#include <cmath>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Containers/Array.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Math/MathOpt.hpp>

#if _ENABLE_CHEATS
#define ARROWS 1
#else
#define ARROWS 0
#endif

namespace
{
// the AH-64D gunner's engine page (the owner 11-30): one engine shown out from
// this hit of the engines on (which one: Helicopter::_failedEngineBox), both
// from EnginePageBoth (or the engine lost)
constexpr float EnginePageFailed = 0.5f, EnginePageBoth = 0.9f;
} // namespace

#include <Poseidon/World/Entities/Vehicles/Air/PanelClock.hpp>

namespace Poseidon
{
DEFINE_CASTING(Helicopter)
DEFINE_CASTING(HelicopterAuto)
Helicopter::Helicopter(VehicleType* name, Person* pilot)
    : base(name, pilot),

      _rotorSpeed(0), _rotorSpeedWanted(0), // turning motor on/off
      _rotorPosition(0), _mainRotor(0), _mainRotorWanted(0), _backRotor(0), _backRotorWanted(0),

      _cyclicAside(0), _cyclicAsideWanted(0), _cyclicForward(0), _cyclicForwardWanted(0), _rotorDive(0),
      _rotorDiveWanted(0),

      _lastAngVelocity(VZero), _turbulence(VZero), _lastTurbulenceTime(Glob.time),

      _rndFrequency(1 - GRandGen.RandomValue() * 0.05), // do not use same sound frequency
      _missileLRToggle(false), _rocketLRToggle(false)

{
    _head.SetPars("Air");
    _head.Init(Type()->_pilotPos - Vector3(0, 0.2, 0), Type()->_pilotPos, this);
    if (pilot && QIsManual(pilot->Brain()))
    {
        EngineOn();
    }
    SetSimulationPrecision(1.0 / 15);

    _mGunClouds.Load((*Type()->_par) >> "MGunClouds");
    if (Type()->_secondWeapon.GetLength() > 0)
    {
        _secondClouds.Load((*Type()->_par) >> "MGunClouds");
        // (out of its door from the start, no man at it yet)
        const TurretType& door = Type()->_secondTurret;
        _secondTurret._yRot = _secondTurret._yRotWanted = std::clamp(0.0f, door._minTurn, door._maxTurn);
        _secondTurret._xRot = _secondTurret._xRotWanted = std::clamp(0.0f, door._minElev, door._maxElev);
    }

    _mGunFireFrames = 0;
    _mGunFireTime = UITIME_MIN;
    _mGunFirePhase = 0;
    EffectTuning::SetupMuzzleFlash(_muzzleFlash);
}

Helicopter::~Helicopter() = default;

HelicopterType::HelicopterType(const ParamEntry* param) : base(param)
{
    _scopeLevel = 1;

    _pilotPos = VZero;

    _hudPosition = VZero;
    _hudRight = VZero;
    _hudDown = VZero;
}

void HelicopterType::Load(const ParamEntry& par)
{
    base::Load(par);

    _turret.Load(par >> "Turret");
    if (CommanderIsGunner() && par.FindEntry("commanderWeapon") && par.FindEntry("ComTurret"))
    {
        _secondWeapon = par >> "commanderWeapon";
        _secondTurret.Load(par >> "ComTurret");
    }
    _noHud = par.FindEntry("noHud") && static_cast<int>(par >> "noHud") != 0;
    if (const ParamEntry* entry = par.FindEntry("fixedGun"))
    {
        _fixedGun = static_cast<int>(*entry) != 0;
    }
    if (const ParamEntry* entry = par.FindEntry("openCabin"))
    {
        _openCabin = static_cast<int>(*entry) != 0;
    }
    if (const ParamEntry* entry = par.FindEntry("flameFlash"))
    {
        _flameFlash = static_cast<int>(*entry) != 0;
    }

    _enableSweep = par >> "enableSweep";

    _mainRotorSpeed = par >> "mainRotorSpeed";
    _backRotorSpeed = par >> "backRotorSpeed";

    _minMainRotorDive = float(par >> "minMainRotorDive") * (H_PI / 180);
    _maxMainRotorDive = float(par >> "maxMainRotorDive") * (H_PI / 180);
    _neutralMainRotorDive = float(par >> "neutralMainRotorDive") * (H_PI / 180);

    _minBackRotorDive = float(par >> "minBackRotorDive") * (H_PI / 180);
    _maxBackRotorDive = float(par >> "maxBackRotorDive") * (H_PI / 180);
    _neutralBackRotorDive = float(par >> "neutralBackRotorDive") * (H_PI / 180);
}

void HelicopterType::InitShape()
{
    const ParamEntry& par = *_par;

    _scopeLevel = 2;
    base::InitShape();

    _controls.Init(_shape);
    _rotorH.Init(_shape, "velka vrtule", nullptr, "velka osa");
    _rotorV.Init(_shape, "mala vrtule", nullptr, "mala osa");
    _hRotorStill.Init(_shape, "velka vrtule staticka", nullptr);
    _hRotorMove.Init(_shape, "velka vrtule blur", nullptr);
    _vRotorStill.Init(_shape, "mala vrtule staticka", nullptr);
    _vRotorMove.Init(_shape, "mala vrtule blur", nullptr);
    // the rotors its wreck can lose: those the mod's build made a thing of
    _wreckRotors.clear();
    if (Shape* first = _shape->Level(0))
    {
        std::string key = static_cast<const char*>(_shape->GetName());
        for (char& ch : key)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        key = key.substr(key.find_last_of("\\/") == std::string::npos ? 0 : key.find_last_of("\\/") + 1);
        if (const size_t dot = key.rfind('.'); dot != std::string::npos)
        {
            key.resize(dot);
        }
        for (const auto& [selection, part, main] : {std::tuple{"velka vrtule", "Rotor", true},
                                                    std::tuple{"mala vrtule", "TailRotor", false}})
        {
            const std::string thing = "GR_Wreck_" + key + "_" + part;
            if (first->FindNamedSel(selection) < 0 || !(Pars >> "CfgVehicles").FindEntry(thing.c_str()))
            {
                continue;
            }
            WreckRotor r;
            r.selection = selection;
            r.thing = thing.c_str();
            r.main = main;
            r.section.Init(_shape, selection, nullptr);
            _wreckRotors.push_back(r);
        }
        // (the parts the user split off: "gpp_<object>", GR_Wreck_<model>_P_<object>)
        for (int i = 0; i < first->NNamedSel(); i++)
        {
            const char* selection = first->NamedSel(i).Name();
            if (strncmp(selection, "gpp_", 4) != 0)
            {
                continue;
            }
            const std::string thing = "GR_Wreck_" + key + "_P_" + std::string(selection + 4);
            if (!(Pars >> "CfgVehicles").FindEntry(thing.c_str()))
            {
                continue;
            }
            WreckRotor r;
            r.selection = selection;
            r.thing = thing.c_str();
            r.main = false;
            r.piece = true;
            r.section.Init(_shape, selection, nullptr);
            if (const int s = first->FindNamedSel(selection); s >= 0 && first->NamedSel(s).Size() > 0)
            {
                const NamedSelection& pts = first->NamedSel(s);
                r.lo = r.hi = first->Pos(pts[0]);
                for (int k = 1; k < pts.Size(); k++)
                {
                    const Vector3 p = first->Pos(pts[k]);
                    r.lo = Vector3(std::min(r.lo.X(), p.X()), std::min(r.lo.Y(), p.Y()), std::min(r.lo.Z(), p.Z()));
                    r.hi = Vector3(std::max(r.hi.X(), p.X()), std::max(r.hi.Y(), p.Y()), std::max(r.hi.Z(), p.Z()));
                }
            }
            _wreckRotors.push_back(r);
        }
    }
    _missileLPos = _shape->MemoryPoint("L strela");
    _missileRPos = _shape->MemoryPoint("P strela");
    _rocketLPos = _shape->MemoryPoint("L raketa");
    _rocketRPos = _shape->MemoryPoint("P raketa");
    _rocketPods.Clear();
    if (Shape* memory = _shape->MemoryLevel())
    {
        for (int n = 1; n <= 16; n++)
        {
            char name[24];
            snprintf(name, sizeof(name), "rocket pod %d", n);
            const int index = memory->FindNamedSel(name);
            if (index >= 0 && memory->NamedSel(index).Size() > 0)
            {
                _rocketPods.Add(memory->Pos(memory->NamedSel(index)[0]));
            }
        }
    }
    _mainRotorDiveAxis = _shape->MemoryPoint("predni osa naklonu");
    _backRotorDiveAxis = _shape->MemoryPoint("zadni osa naklonu");

    _altRadarIndicator.Init(_shape, par >> "IndicatorAltRadar");
    _altBaroIndicator.Init(_shape, par >> "IndicatorAltBaro");
    _speedIndicator.Init(_shape, par >> "IndicatorSpeed");
    _vertSpeedIndicator.Init(_shape, par >> "IndicatorVertSpeed");
    _rpmIndicator.Init(_shape, par >> "IndicatorRPM");
    _compass.Init(_shape, par >> "IndicatorCompass");
    _watch.Init(_shape, par >> "IndicatorWatch");

    _vario.Init(_shape, "horizont", nullptr, "osa_horizont", nullptr);
    for (int i = 0; i < _shape->NLevels(); i++)
    {
        int sel = _vario.GetSelection(i);
        int selCenter = _vario.GetCenterSelection(i);
        if (sel >= 0 && selCenter >= 0)
        {
            Shape* shape = _shape->Level(i);
            _varioDirection[i] = _vario.Center(i) - shape->CalculateCenter(shape->NamedSel(sel));
        }
        else
        {
            _varioDirection[i] = VForward;
        }
    }

    _altRadarIndicator2.Init(_shape, par >> "IndicatorAltRadar2");
    _altBaroIndicator2.Init(_shape, par >> "IndicatorAltBaro2");
    _speedIndicator2.Init(_shape, par >> "IndicatorSpeed2");
    _vertSpeedIndicator2.Init(_shape, par >> "IndicatorVertSpeed2");
    _rpmIndicator2.Init(_shape, par >> "IndicatorRPM2");
    _compass2.Init(_shape, par >> "IndicatorCompass2");
    _watch2.Init(_shape, par >> "IndicatorWatch2");

    _vario2.Init(_shape, "horizont2", nullptr, "osa_horizont2", nullptr);
    for (int i = 0; i < _shape->NLevels(); i++)
    {
        int sel = _vario2.GetSelection(i);
        int selCenter = _vario2.GetCenterSelection(i);
        if (sel >= 0 && selCenter >= 0)
        {
            Shape* shape = _shape->Level(i);
            _vario2Direction[i] = _vario2.Center(i) - shape->CalculateCenter(shape->NamedSel(sel));
        }
        else
        {
            _vario2Direction[i] = VForward;
        }
    }

    _hudPosition = _shape->MemoryPoint("HUD LH");
    _hudRight = _shape->MemoryPoint("HUD PH") - _hudPosition;
    _hudDown = _shape->MemoryPoint("HUD LD") - _hudPosition;

    // turret animations
    _turret.InitShape(par >> "Turret", _shape);
    if (_secondWeapon.GetLength() > 0)
    {
        _secondTurret.InitShape(par >> "ComTurret", _shape);
    }
    _barrels[0].Init(_shape, "hlavne", nullptr);
    _barrels[1].Init(_shape, "hlavne2", nullptr);
    _barrelAxis[0] = _shape->MemoryPoint("osa hlavni");
    _barrelAxis[1] = _shape->MemoryPoint("osa hlavni2");
    _clockHands[0].Init(_shape, "gp clock hour", nullptr);
    _clockHands[1].Init(_shape, "gp clock minute", nullptr);
    _clockHands[2].Init(_shape, "gp clock second", nullptr);
    _clockAt = _shape->MemoryPoint("gp clock");
    _clockOut = (_shape->MemoryPoint("gp clock out") - _clockAt).Normalized();

    _gunDir = _turret._dir;
    _gunPos = _turret._pos;

    int level = _shape->FindLevel(VIEW_GUNNER);
    if (level >= 0)
    {
        _shape->LevelOpaque(level)->MakeCockpit();
    }

    level = _shape->FindLevel(VIEW_PILOT);
    if (level >= 0)
    {
        _shape->LevelOpaque(level)->MakeCockpit();
        _pilotPos = _shape->LevelOpaque(level)->NamedPosition("pilot");
    }

    level = _shape->FindLevel(VIEW_CARGO);
    if (level < 0)
    {
        level = _shape->FindLevel(VIEW_PILOT);
    }
    if (level >= 0)
    {
        _shape->LevelOpaque(level)->MakeCockpit();
    }

    if (_pilotPos.SquareSize() < 0.1)
    {
        _pilotPos = _shape->MemoryPoint("pilot");
    }

    _animFire.Init(_shape, "zasleh", nullptr);
    _beltRounds.Clear();
    _beltRoundNumber.Clear();
    for (int n = 1; n <= 64; n++)
    {
        char name[16];
        snprintf(name, sizeof(name), "round%d", n);
        AnimationSection round;
        round.Init(_shape, name, nullptr);
        if (!round.IsEmpty())
        {
            _beltRounds.Add(round);
            _beltRoundNumber.Add(n);
        }
    }
    _ammoBox.Init(_shape, "ammobox", nullptr);
    {
        const char* pages[4] = {"gp_engpage_ok", "gp_engpage_off", "gp_engpage_l", "gp_engpage_r"};
        for (int i = 0; i < 4; i++)
        {
            _engPages[i].Init(_shape, pages[i], nullptr);
        }
    }
    // the user's engine boxes (memory "gpc_engine...", its hit boxes'
    // Engine_L, Engine_R): where its engine burns when hit
    _engineBoxes.clear();
    if (Shape* mem = _shape->MemoryLevel())
    {
        for (int i = 0; i < mem->NNamedSel(); i++)
        {
            const NamedSelection& sel = mem->NamedSel(i);
            const char* name = sel.Name();
            if (strncmp(name, "gpc_engine", 10) != 0 || strstr(name, "gearbox") || sel.Size() == 0)
            {
                continue;
            }
            EngineBox box;
            box.min = box.max = mem->Pos(sel[0]);
            {
                const size_t len = strlen(name);
                box.left = len >= 2 && (name[len - 1] == 'l' || name[len - 1] == 'L') && name[len - 2] == '_';
            }
            for (int k = 1; k < sel.Size(); k++)
            {
                const Vector3 p = mem->Pos(sel[k]);
                box.min = Vector3(floatMin(box.min.X(), p.X()), floatMin(box.min.Y(), p.Y()), floatMin(box.min.Z(), p.Z()));
                box.max = Vector3(floatMax(box.max.X(), p.X()), floatMax(box.max.Y(), p.Y()), floatMax(box.max.Z(), p.Z()));
            }
            _engineBoxes.push_back(box);
        }
    }
    // (its sights' boxes: memory "gpc_sight_gunner" (the OH-58's mast sight),
    // "gpc_hitpoint_sight_gunner", "..._sight_pilot" (the AH-64's TADS, PNVS))
    _sightBoxes.clear();
    if (Shape* mem = _shape->MemoryLevel())
    {
        for (int i = 0; i < mem->NNamedSel(); i++)
        {
            const NamedSelection& sel = mem->NamedSel(i);
            std::string name = sel.Name();
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
            if (name.rfind("gpc_", 0) != 0 || sel.Size() == 0)
            {
                continue;
            }
            const int which = name.find("sight_gunner") != std::string::npos  ? 0
                              : name.find("sight_pilot") != std::string::npos ? 3
                                                                               : -1;
            if (which < 0)
            {
                continue;
            }
            SightBox box;
            box.which = which;
            box.min = box.max = mem->Pos(sel[0]);
            for (int k = 1; k < sel.Size(); k++)
            {
                const Vector3 p = mem->Pos(sel[k]);
                box.min = Vector3(floatMin(box.min.X(), p.X()), floatMin(box.min.Y(), p.Y()), floatMin(box.min.Z(), p.Z()));
                box.max = Vector3(floatMax(box.max.X(), p.X()), floatMax(box.max.Y(), p.Y()), floatMax(box.max.Z(), p.Z()));
            }
            _sightBoxes.push_back(box);
        }
    }

    DEF_HIT(_shape, _hullHit, "trup", nullptr, GetArmor() * (float)(par >> "armorHull"));
    DEF_HIT(_shape, _engineHit, "motor", nullptr, GetArmor() * (float)(par >> "armorEngine"));
    DEF_HIT(_shape, _avionicsHit, "elektronika", nullptr, GetArmor() * (float)(par >> "armorAvionics"));
    DEF_HIT(_shape, _rotorVHit, "mala vrtule", nullptr, GetArmor() * (float)(par >> "armorVRotor"));
    DEF_HIT(_shape, _rotorHHit, "velka vrtule", nullptr, GetArmor() * (float)(par >> "armorHRotor"));
    DEF_HIT(_shape, _missiles, "munice", nullptr, GetArmor() * (float)(par >> "armorMissiles"));

    DEF_HIT(_shape, _glassRHit, "sklo predni P", nullptr, GetArmor() * (float)(par >> "armorGlass"));
    DEF_HIT(_shape, _glassLHit, "sklo predni L", nullptr, GetArmor() * (float)(par >> "armorGlass"));
    // attach hitpoint to convex component corresponding to selection "sklo"
    FindArray<int> hitsL, hitsR;
    _shape->FindHitComponents(hitsR, "sklo predni P");
    _shape->FindHitComponents(hitsL, "sklo predni L");
    _glassRHit.SetIndexCC(hitsR);
    _glassLHit.SetIndexCC(hitsL);

    {
        WoundInfo dammageInfo;
        dammageInfo.LoadAndRegister(_shape, par >> "dammageHalf");
        _glassDammageHalf.Init(_shape, dammageInfo, nullptr, nullptr);
    }
    {
        WoundInfo dammageInfo;
        dammageInfo.LoadAndRegister(_shape, par >> "dammageFull");
        _glassDammageFull.Init(_shape, dammageInfo, nullptr, nullptr);
    }
}

static Vector3 BodyFriction(Vector3Val speed, float rotorEff, bool large)
{
    Vector3 friction;
    friction.Init();
    float stabXY = rotorEff * 0.9 + 0.1;
    friction[0] = speed[0] * fabs(speed[0]) * 25 + speed[0] * 1500 + fSign(speed[0]) * 40;
    if (!large)
    {
        friction[1] = speed[1] * fabs(speed[1]) * 3 + speed[1] * 500 + fSign(speed[1]) * 15;
        friction[2] = speed[2] * fabs(speed[2]) * 1 + speed[2] * 100 + fSign(speed[2]) * 6;
    }
    else
    {
        friction[1] = speed[1] * fabs(speed[1]) * 4 + speed[1] * 500 + fSign(speed[1]) * 15;
        friction[2] = (speed[2] * fabs(speed[2]) * 1 + speed[2] * 100 + fSign(speed[2]) * 6 +
                       speed[2] * speed[2] * speed[2] * 0.05f);
    }
    friction[0] *= stabXY;
    friction[1] *= stabXY;
    return friction;
}

static Vector3 RotorUpForce(Vector3Val speed, float coef, float alt)
{
    Vector3 force(VZero);
    float spd1 = speed[1] + 6 - 36 * coef;
    saturateMax(spd1, -5);
    force[1] += speed[0] * speed[0] * -4 + fabs(speed[0]) * 660;
    force[1] += spd1 * fabs(spd1) * -400 + spd1 * -14000;
    force[1] += speed[2] * speed[2] * -4 + fabs(speed[2]) * 660;
    saturateMax(force[1], -7000);

    /**/
    float fwdCoef = speed[2] * (1.0 / 20);
    saturate(fwdCoef, -1, 1);
    force[2] += force[1] * 0.1 * fwdCoef;
    /**/
    // limit rotor forces in high altitude
    const float altFullForce = 1000;
    const float altNoForce = 3000;
    if (alt > altFullForce)
    {
        float altCoef = 1 - (alt - altFullForce) * (1 / (altNoForce - altFullForce));
        force *= altCoef;
    }
    return force;
}

#define FAST_COEF (1.0 / 25) // use fast/slow simulation mode

void Helicopter::Simulate(float deltaT, SimulationImportance prec)
{
    _isDead = IsDammageDestroyed();
    // (tests: the player's helicopter hit once by a 12.7 mm round after
    // GP_TEST_HELIHIT seconds, its main rotor left 60 % damaged)
    if (const char* at = std::getenv("GP_TEST_HELIHIT"); at && GWorld->CameraOn() == this && Glob.time.toFloat() > std::atof(at))
    {
        static bool done = false;
        if (!done && Type()->_rotorHHit.GetIndex() >= 0)
        {
            done = true;
            DoDammage(nullptr, VZero, 0.05f, 0, "Bullet12_7");
            ChangeHit(Type()->_rotorHHit.GetIndex(), 0.6f);
            LOG_INFO(AI, "GP test: hit, main rotor {:.2f}", MainRotorLoss());
        }
    }
    // (tests: its sights' boxes each struck in their middles till broken after
    // GP_TEST_HELISIGHT seconds)
    if (const char* at = std::getenv("GP_TEST_HELISIGHT"); at && GWorld->CameraOn() == this && Glob.time.toFloat() > std::atof(at))
    {
        static bool done = false;
        if (!done)
        {
            done = true;
            for (const auto& box : Type()->_sightBoxes)
            {
                for (int k = 0; k < 8 && _sightHit[box.which] < 1; k++)
                {
                    DoDammage(nullptr, (box.min + box.max) * 0.5f, 0.1f, 0, "Bullet12_7");
                }
            }
            LOG_INFO(AI, "GP test: {} sight boxes struck: gunner's {:.2f}, pilot's {:.2f}", Type()->_sightBoxes.size(),
                     _sightHit[0], _sightHit[3]);
        }
    }
    // (tests: after GP_TEST_SHEDSTORE seconds, its stores shot off one a second,
    // the missiles and rockets left logged each time)
    if (const char* at = std::getenv("GP_TEST_SHEDSTORE"); at && GWorld->CameraOn() == this && Glob.time.toFloat() > std::atof(at))
    {
        static float next = 0;
        if (Glob.time.toFloat() >= next)
        {
            next = Glob.time.toFloat() + 1;
            const auto& parts = Type()->_wreckRotors;
            for (size_t i = 0; i < parts.size() && i < 32; i++)
            {
                const char* n = static_cast<const char*>(parts[i].selection);
                const bool store = parts[i].piece && (strstr(n, "wpn_pod") || strstr(n, "pod_") || strstr(n, "wpn_hardpoint") ||
                                                      strstr(n, "weapon_pilon"));
                if (!store || (_wreckShed & (1u << i)))
                {
                    continue;
                }
                std::string before;
                for (int m = 0; m < NMagazines(); m++)
                {
                    if (const Magazine* mag = GetMagazine(m); mag && mag->_type)
                    {
                        before += std::string(" ") + static_cast<const char*>(mag->_type->GetName()) + "=" +
                                  std::to_string(static_cast<int>(mag->_ammo));
                    }
                }
                ShedPart(i);
                std::string after;
                for (int m = 0; m < NMagazines(); m++)
                {
                    if (const Magazine* mag = GetMagazine(m); mag && mag->_type)
                    {
                        after += std::string(" ") + static_cast<const char*>(mag->_type->GetName()) + "=" +
                                 std::to_string(static_cast<int>(mag->_ammo));
                    }
                }
                LOG_INFO(AI, "GP test: shed {}: before{} | after{}", n, before, after);
                break;
            }
        }
    }

    if (_rotorSpeed > 0)
    {
        ConsumeFuel(deltaT * 0.03);
    }

    ConsumeFuel(deltaT * GetHit(Type()->_hullHit) * EffectTuning::HeliFuelLeak);
    SimulateTrails(deltaT, prec);
    SimulateDownwash(deltaT);
    SimulateFcr(deltaT);
    SimulateTadsZoom();
    SimulateEngineFire(deltaT);
    // its tail torn off when shot to pieces (its tail rotor wrecked), still
    // flying: no tail rotor any more, spinning harder (the owner 11-22: tails off
    // before it is destroyed)
    // (the owner 11-24: the tail rotor alone, not the whole tail: that takes hits on
    // the tail itself, HeliTailOffDamage)
    if (!_isDead && _tailRotorBreaks && TailRotorLoss() >= EffectTuning::HeliTailOffLoss && GRandGen.RandomValue() < deltaT * 0.6f)
    {
        const auto& parts = Type()->_wreckRotors;
        for (size_t i = 0; i < parts.size() && i < 32; i++)
        {
            if (!parts[i].piece && !parts[i].main && ShedPart(i))
            {
                LOG_INFO(AI, "{}: its tail rotor torn off in flight", static_cast<const char*>(GetDebugName()));
                break;
            }
        }
    }
    if (const char* at = std::getenv("GPDBG_FLARES"); at && Glob.time.toFloat() > std::atof(at))
    {
        DropFlares(); // (tests)
    }
    WatchForMissiles();
    // its ammunition struck: rounds and missiles lost with it (no cook-off),
    // all its weapons out once it is wrecked
    if (const float ammoHit = GetHitCont(Type()->_missiles); ammoHit > _ammoHitSeen + 0.05f)
    {
        const float lost = ammoHit >= 0.9f ? 1.0f : (ammoHit - _ammoHitSeen) * 1.2f;
        _ammoHitSeen = ammoHit;
        for (int i = 0; i < NMagazines(); i++)
        {
            Magazine* magazine = GetMagazine(i);
            if (magazine)
            {
                magazine->_ammo = std::max(0, magazine->_ammo - static_cast<int>(std::ceil(magazine->_ammo * std::min(1.0f, lost))));
            }
        }
    }

    Vector3Val speed = ModelSpeed();
    Vector3 force(VZero), friction(VZero);
    Vector3 torque(VZero), torqueFriction(VZero);

    Vector3 wCenter(VFastTransform, ModelToWorld(), GetCenterOfMass());

    Vector3 pForce(VZero);  // partial force
    Vector3 pCenter(VZero); // partial force application point

    float delta;

    if (_isDead)
    {
        if (_landContact || _waterContact || _objectContact)
        {
            EngineOffAction();
        }
    }
    if (_fuel <= 0)
    {
        EngineOffAction();
    }

    {
        if (_rotorSpeedWanted > 0.2 || _rotorSpeed > 0.1)
        {
            IsMoved();
        }

        // handle impulse
        float impulse2 = _impulseForce.SquareSize();
        if (impulse2 > Square(GetMass() * 0.01f))
        {
            IsMoved();
        }
    }

    if (GetStopped())
    {
        // reset impulse - avoid cummulation
        _impulseForce = VZero;
        _impulseTorque = VZero;
    }

    _rotorPosition += _rotorSpeed * deltaT * 20;
    // keep number small, is equivalent mod 2 (see usage of _rotorPosition)
    _rotorPosition = fastFmod(_rotorPosition, 4 * 3 * 5 * H_PI);

    if (!_isStopped && !CheckPredictionFrozen())
    {
        saturateMin(_rotorSpeedWanted, 1 - GetHit(Type()->_engineHit));
        // the tail rotor gone: the engine has to come back, to keep the spin down
        const float tailLoss = TailRotorLoss();
        if (tailLoss >= 0.9f)
        {
            saturateMin(_rotorSpeedWanted, 0.8f);
        }
        // main engine
        delta = _rotorSpeedWanted - _rotorSpeed;
        float brakeRotor = _mainRotor;
        saturate(brakeRotor, -0.2f, 1); // if we apply rotor up, rotor will stop
        // auto-rotate - when going down, rotor will move faster
        float goingDown = (-ModelSpeed().Y() - 2) * 0.25f;
        saturateMax(goingDown, 0);
        saturateMax(brakeRotor, -goingDown);

        float maxDown = -0.025f - brakeRotor * 0.37f;
        Limit(delta, maxDown * deltaT, +0.05f * deltaT);
        // no engine driving it, in the air: autorotation. The air coming up
        // through the rotor as it comes down (and as it flies on) keeps it
        // turning; the collective's pull slows it, so the flare at the bottom
        // spends what the rotor has stored.
        if (!_landContact && !_isDead && (_rotorSpeedWanted < 0.2f || EngineLost()) && _rotorSpeed > 0.1f)
        {
            using namespace EffectTuning;
            const float down = std::max(0.0f, -_speed[1]);
            const float drive = AutorotateDescentDrive * std::max(0.0f, down - 2) + AutorotateForwardDrive * _speed.SizeXZ();
            const float drag = AutorotateDrag + AutorotateCollectiveDrag * std::max(0.0f, _mainRotor);
            delta = (drive - drag) * deltaT;
        }
        _rotorSpeed += delta;
        Limit(_rotorSpeed, 0, 1);

        float mrw = floatMin(_mainRotorWanted, _rotorSpeed);
        delta = mrw - _mainRotor;
        Limit(delta, -0.25 * deltaT, +0.25 * deltaT);
        _mainRotor += delta;
        Limit(_mainRotor, -0.2, _rotorSpeed);

        delta = _backRotorWanted * (1 - tailLoss) - _backRotor;
        Limit(delta, -10 * deltaT, +10 * deltaT);
        _backRotor += delta;
        Limit(_backRotor, -1, +1);

        Limit(_cyclicAsideWanted, -2, +2);
        delta = _cyclicAsideWanted - _cyclicAside;
        Limit(delta, -10 * deltaT, 10 * deltaT);
        _cyclicAside += delta, Limit(_cyclicAside, -1, 1);

        delta = _cyclicForwardWanted - _cyclicForward;
        Limit(delta, -10 * deltaT, 10 * deltaT);
        _cyclicForward += delta, Limit(_cyclicForward, -1, 1);

        Limit(_rotorDiveWanted, -1, +1);
        // (a left bank is a positive cyclicAside, the left pedal a positive back rotor)
        _controlsShown.Follow(TestedInputs({_cyclicForward, -_cyclicAside, -_backRotor, _mainRotor}), deltaT);

        delta = _rotorDiveWanted - _rotorDive;
        Limit(delta, -0.15 * deltaT, 0.15 * deltaT);
        _rotorDive += delta, Limit(_rotorDive, -1, 1);

        pCenter.Init();
        pCenter[0] = _cyclicAside * 0.8;
        pCenter[2] = _cyclicForward * -0.8;
        pCenter[1] = 0;
        float rotorSpeed = _rotorSpeed;
        if (_isDead)
        {
            rotorSpeed = 0;
        }
        if (rotorSpeed > 0.2)
        {
            // a damaged main rotor: less lift, and a wobble that grows with the damage
            if (const float mainLoss = MainRotorLoss(); mainLoss > 0.05f)
            {
                rotorSpeed *= 1 - 0.45f * mainLoss;
                torque += Vector3(std::sin(_rotorPosition * 0.5f), 0, std::cos(_rotorPosition * 0.37f)) *
                          (GetMass() * 3.0f * mainLoss * _rotorSpeed);
            }
            // blades broken off: lift lost with them, more than their share (the
            // rest out of balance, the disc no longer a disc), and the rotor
            // flailing the airframe about; the owner 11-24
            // the tail rotor gone (shot off, or the tail with it): the main rotor's
            // power going into the spin, not the lift; short of a hover, down in a
            // slow spiral, a crash the crew may live through (the owner 11-24: they had
            // hung in the air spinning for good)
            if (TailRotorLoss() >= 0.99f)
            {
                // (the whole tail torn off, its weight gone from behind too: down
                // faster still; the owner 11-26, they took too long to come down)
                bool tailOff = false;
                const auto& parts = Type()->_wreckRotors;
                for (size_t i = 0; i < parts.size() && i < 32 && !tailOff; i++)
                {
                    tailOff = parts[i].piece && (_wreckShed & (1u << i)) &&
                              strstr(static_cast<const char*>(parts[i].selection), "tail");
                }
                rotorSpeed *= tailOff ? EffectTuning::HeliTailOffLift : EffectTuning::HeliTailLostLift;
            }
            if (const float blades = BladeLoss(); blades > 0)
            {
                rotorSpeed *= std::max(0.0f, 1 - 1.4f * blades);
                torque += Vector3(std::sin(_rotorPosition * 1.9f), 0, std::cos(_rotorPosition * 1.6f)) *
                          (GetMass() * (6.0f + 14.0f * blades) * _rotorSpeed);
            }
            float massCoef = GetMass() * (1.0 / 3000);
            saturate(massCoef, 1, 3);
            pForce =
                (RotorUpForce(speed, _mainRotor * rotorSpeed, Position().Y()) * (_rotorSpeed * _rotorSpeed * massCoef));
            if (fabs(_rotorDive) > 1e-3)
            {
                Matrix3 rotDive(MRotationX, _rotorDive);
                pForce = rotDive * pForce;
            }
        }
        else
        {
            pForce = VZero;
        }
#if ARROWS
        AddForce(DirectionModelToWorld(pCenter) + wCenter, DirectionModelToWorld(pForce) * InvMass());
#endif
        force += pForce;
        torque += pCenter.CrossProduct(pForce);

        // rotate helicopter when in free fall mode
        if (!_landContact && _rotorSpeed < 0.1)
        {
            torque += Vector3(0.5, 3.2, 1.3).CrossProduct(Vector3(0, GetMass(), 0));
        }

        float backRadius = _shape->BoundingSphere() * 0.95;
        // when moving fast, side bank causes torque
        float bank = DirectionAside().Y();
        float fastTurn = fabs(speed[2] - 3) * FAST_COEF;
        Limit(fastTurn, 0, 1); // back rotor has always some significance
        float sizeFactor = backRadius * (1.0 / 12);
        // with the tail rotor failing, the main rotor's torque turns the body the
        // other way, less so the faster it flies (the fin holds it straight)
        const float tailSpin = tailLoss * (0.3f + std::max(0.0f, _mainRotor)) * 8 * (1 - 0.6f * fastTurn);
        pForce = Vector3(((bank * 10 * fastTurn + _backRotor * 4 * floatMax(1 - fastTurn, 0.1)) * (1 - tailLoss) + tailSpin) *
                             (_rotorSpeed * _rotorSpeed * GetMass() * sizeFactor),
                         0, 0);
        pCenter = Vector3(0, +backRadius * 0.08, -backRadius);
        torque += pCenter.CrossProduct(pForce);

#if ARROWS
        AddForce(DirectionModelToWorld(pCenter) + wCenter, DirectionModelToWorld(pForce) * InvMass());
#endif

        DirectionModelToWorld(torque, torque);
        DirectionModelToWorld(force, force);

        torqueFriction = _angMomentum * (0.2 + _rotorSpeed * _rotorSpeed * 2) * (1 - 0.6f * tailLoss);

        Matrix4 movePos;
        ApplySpeed(movePos, deltaT);
        Frame moveTrans;
        moveTrans.SetTransform(movePos);

        if (Glob.time > _lastTurbulenceTime + 2)
        {
            _lastTurbulenceTime = Glob.time;
            const float maxXT = 1;
            const float maxYT = 1;
            const float maxZT = 1;
            float tx = (GRandGen.RandomValue() - 0.5) * (maxXT * 2);
            float ty = (GRandGen.RandomValue() - 0.5) * (maxYT * 2);
            float tz = (GRandGen.RandomValue() - 0.5) * (maxZT * 2);
            _turbulence = Vector3(tx, ty, tz);
        }

        Vector3 wind = GLandscape->GetWind() + _turbulence;
        Vector3 airSpeed = speed + DirectionWorldToModel(wind);
        friction = BodyFriction(airSpeed, _rotorSpeed * _rotorSpeed, Type()->_maxMainRotorDive > 0.01);

        DirectionModelToWorld(friction, friction);

#if ARROWS
        AddForce(wCenter, -friction * InvMass(), PackedColor(Color(0.5, 0, 0)));
#endif

        pForce = Vector3(0, -1, 0) * (GetMass() * G_CONST);
        force += pForce;
#if ARROWS
        AddForce(wCenter, pForce * InvMass());
#endif

        wCenter.SetFastTransform(moveTrans.ModelToWorld(), GetCenterOfMass());
        if (deltaT > 0)
        {
            bool wasLandContact = _landContact;
            _objectContact = false;
            _landContact = false;
            _waterContact = false;

            Vector3 totForce(VZero);

            float crash = 0;

            if (prec <= SimulateVisibleFar && IsLocal())
            {
                CollisionBuffer collision;
                GLOB_LAND->ObjectCollision(collision, this, moveTrans);
#define MAX_IN 0.4
#define MAX_IN_FORCE 0.1
#define MAX_IN_FRICTION 0.4

                for (int i = 0; i < collision.Size(); i++)
                {
                    CollisionInfo& info = collision[i];
                    if (info.object && !info.object->IsPassable())
                    {
                        _objectContact = true;
                        float cFactor = 1;
                        if (info.object->GetMass() < 50)
                        {
                            continue;
                        }
                        if (info.object->GetType() == Primary)
                        {
                            cFactor = 1;
                        }
                        else
                        {
                            cFactor = info.object->GetMass() * GetInvMass();
                            saturate(cFactor, 0, 5);
                        }
                        if (cFactor > 0.05)
                        {
                            Vector3Val pos = info.object->PositionModelToWorld(info.pos);
                            Vector3Val dirOut = info.object->DirectionModelToWorld(info.dirOut);
                            float forceIn = floatMin(info.under, MAX_IN_FORCE);
                            Vector3 pForce = dirOut * GetMass() * 40 * forceIn;
                            pCenter = pos - wCenter;
                            totForce += pForce;
                            torque += pCenter.CrossProduct(pForce);

                            Vector3Val objSpeed = info.object->ObjectSpeed();
                            Vector3 colSpeed = _speed - objSpeed;

                            // if info.under is bigger than MAX_IN, move out
                            if (info.under > MAX_IN)
                            {
                                Vector3 newPos = moveTrans.Position();
                                float moveOut = info.under - MAX_IN;
                                if (moveOut > 0.1)
                                {
                                    crash = 0.5;
                                }
                                newPos += dirOut * moveOut * 0.1;
                                moveTrans.SetPosition(newPos);
                            }
                            saturateMax(crash, (colSpeed.SquareSize() - 25) * (1.0 / 25));

                            const float maxRelSpeed = 5;
                            if (colSpeed.SquareSize() > Square(maxRelSpeed))
                            {
                                // adapt _speed to match criterion
                                colSpeed.Normalize();
                                colSpeed *= maxRelSpeed;
                                // only slow down
                                float oldSize = _speed.Size();
                                _speed = colSpeed + objSpeed;
                                if (_speed.SquareSize() > Square(oldSize))
                                {
                                    _speed = _speed.Normalized() * oldSize;
                                }
                            }

                            // second is "land friction" - causing no momentum

                            float frictionIn = floatMin(info.under, MAX_IN_FRICTION);
                            pForce[0] = fSign(speed[0]) * 20000;
                            pForce[1] = speed[1] * fabs(speed[1]) * 1000 + speed[1] * 8000 + fSign(speed[1]) * 10000;
                            pForce[2] = speed[2] * fabs(speed[2]) * 150 + speed[2] * 250 + fSign(speed[2]) * 2000;

                            pForce = DirectionModelToWorld(pForce) * GetMass() * (4.0 / 10000) * frictionIn;
#if ARROWS
                            AddForce(wCenter + pCenter, -pForce * InvMass());
#endif
                            friction += pForce;
                            torqueFriction += _angMomentum * 0.15;
                        }
                    }
                }
            } // if( object collisions enabled )

            GroundCollisionBuffer gCollision;
            bool enableLandcontact = true;
            if (wasLandContact && DirectionUp().Y() < 0.985f) // cos 10 deg
            {
                enableLandcontact = false;
            }
            GLOB_LAND->GroundCollision(gCollision, this, moveTrans, 0.05f, 0, enableLandcontact);

            if (gCollision.Size() > 0)
            {
                Vector3 gFriction(VZero);
                float maxUnder = 0;
                float maxUnderWater = 0;
#define MAX_UNDER 0.1f
#define MAX_UNDER_FORCE 0.1f

                Shape* landcontact = GetShape()->LandContactLevel();
                int nContactPoint = landcontact ? landcontact->NPos() : 3;
                saturateMax(nContactPoint, gCollision.Size());
                const float nPointCoef = 3.0f / nContactPoint;
                for (int i = 0; i < gCollision.Size(); i++)
                {
                    UndergroundInfo& info = gCollision[i];
                    if (info.under < 0)
                    {
                        continue;
                    }
                    float under;
                    if (info.type == GroundWater)
                    {
                        under = floatMin(info.under, 3) * 0.001f;
                        if (maxUnderWater < info.under)
                        {
                            maxUnderWater = info.under;
                        }
                        _waterContact = true;
                        if (_speed.SquareSize() > Square(8))
                        {
                            crash = 2;
                        }
                    }
                    else
                    {
                        _landContact = true;
                        if (maxUnder < info.under)
                        {
                            maxUnder = info.under;
                        }
                        under = floatMin(info.under, MAX_UNDER_FORCE);
                    }
                    Vector3 dirOut = Vector3(0, info.dZ, 1).CrossProduct(Vector3(1, info.dX, 0)).Normalized();
                    pForce = dirOut * GetMass() * 40.0f * nPointCoef * under;
                    pCenter = info.pos - wCenter;
                    torque += pCenter.CrossProduct(pForce);
                    // to do: analyze ground reaction force
                    totForce += pForce;

#if ARROWS
                    AddForce(wCenter + pCenter, pForce * under * InvMass());
#endif

                    pForce[0] = speed[0] * 5000 + fSign(speed[0]) * 10000;
                    pForce[1] = speed[1] * fabs(speed[1]) * 1000 + speed[1] * 8000 + fSign(speed[1]) * 10000;
                    pForce[2] = speed[2] * fabs(speed[2]) * 150 + speed[2] * 250 + fSign(speed[2]) * 5000;

                    pForce = DirectionModelToWorld(pForce) * GetMass() * nPointCoef * (1.0f / 10000);
#if ARROWS
                    AddForce(wCenter + pCenter, -pForce * InvMass());
#endif
                    friction += pForce;

                    if (fabs(speed[0]) < 1)
                    {
                        pForce[0] = 0;
                    }
                    if (fabs(speed[1]) < 1)
                    {
                        pForce[1] = 0;
                    }
                    if (fabs(speed[2]) < 1)
                    {
                        pForce[2] = 0;
                    }
                    torque -= pCenter.CrossProduct(pForce); // sub: it is friction

                    torqueFriction += _angMomentum * info.under * 3;
                }
                saturateMax(crash, (_speed.SquareSize() - 25) * (1.0f / 30));
                if (maxUnder > MAX_UNDER)
                {
                    Vector3 newPos = moveTrans.Position();
                    float moveUp = maxUnder - MAX_UNDER;
                    newPos[1] += moveUp;
                    moveTrans.SetPosition(newPos);

                    if (_speed.SquareSize() > Square(10))
                    {
                        _speed.Normalize();
                        _speed *= 10;
                    }
                    saturateMax(_speed[1], -0.1f);
                }
                const float maxFord = 1.1f;
                if (maxUnderWater > maxFord)
                {
                    float dammage = (maxUnderWater - maxFord) * 0.5f;
                    saturateMin(dammage, 0.2f);
                    LocalDammage(nullptr, this, VZero, dammage * deltaT, GetRadius());
                }
            }
            force += totForce;
            if (crash > 0)
            {
                if (Glob.time > _disableDammageUntil)
                {
                    _disableDammageUntil = Glob.time + 0.5f;
                    _doCrash = CrashLand;
                    if (_objectContact)
                    {
                        _doCrash = CrashObject;
                    }
                    if (_waterContact)
                    {
                        _doCrash = CrashWater;
                    }
                    _crashVolume = crash;
                    saturateMax(_crashVolume, crash);

                    // how hard it struck: coming down counts in full, sliding on
                    // over the ground less than half (a run-on landing is no crash)
                    const float impact = std::sqrt(Square(_speed[1]) + Square(0.4f * _speed.SizeXZ()));
                    if (IsLocal() && impact > 6)
                    {
                        LOG_INFO(AI, "{}: struck the ground at {:.1f} m/s ({:.1f} down, {:.1f} along){}",
                                 (const char*)GetDebugName(), impact, -_speed[1], _speed.SizeXZ(),
                                 impact >= EffectTuning::HeliSurvivableImpact ? ": destroyed" : "");
                    }
                    if (IsLocal() && !_isDead && impact < EffectTuning::HeliSurvivableImpact)
                    {
                        // (its blades or whole rotor, then its other parts, off
                        // as it strikes, by how hard; the owner 11-24)
                        if (impact > 6)
                        {
                            ShedOnImpact(impact, _rotorSpeed);
                        }
                        if (impact > 9 && !_crashLanded)
                        {
                            SurviveCrash(impact);
                        }
                    }
                    else
                    {
                        CrashDammage(crash);
                    }
                    // (blows up only when it struck too hard to survive)
                    if (IsLocal() && crash > 5 && impact >= EffectTuning::HeliSurvivableImpact)
                    {
                        float maxTime = 5 - crash * 0.2f;
                        saturate(maxTime, 0.5f, 3);
                        if (_explosionTime > Glob.time + maxTime)
                        {
                            _explosionTime = Glob.time + GRandGen.Gauss(0, maxTime * 0.3f, maxTime);
                        }
                    }
                }
            }
        }

        bool stopCondition = false;
        if (_landContact && !_waterContact && !_objectContact)
        {
            // apply static friction
            float maxSpeed = Square(0.7f);
            if (!Driver())
            {
                maxSpeed = Square(1.2f);
            }
            if (_speed.SquareSize() < maxSpeed && _angVelocity.SquareSize() < maxSpeed * 0.3f)
            {
                stopCondition = true;
            }
        }
        if (stopCondition)
        {
            StopDetected();
        }
        else
        {
            IsMoved();
        }

        _lastAngVelocity = _angVelocity; // helper for prediction
        ApplyForces(deltaT, force, torque, friction, torqueFriction);

        _turret.Stabilize(this, Type()->_turret, Transform().Orientation(), moveTrans.Orientation());
        if (Type()->_secondWeapon.GetLength() > 0)
        {
            _secondTurret.Stabilize(this, Type()->_secondTurret, Transform().Orientation(), moveTrans.Orientation());
        }

        if (prec <= SimulateCamera)
        {
            _head.Move(deltaT, moveTrans, *this);
        }
        Move(moveTrans);
        DirectionWorldToModel(_modelSpeed, _speed);
    }

    if (_isDead && (_landContact || _objectContact))
    {
        NeverDestroy();
        SmokeSourceVehicle* smoke = dyn_cast<SmokeSourceVehicle>(GetSmoke());
        if (smoke)
        {
            smoke->SetExplosion(100, 100);
            smoke->Explode();
        }
        // note: high speed during contact causes explosion
    }

    for (BarrelSpin& spin : _barrelSpin)
    {
        spin.Simulate(deltaT);
    }
    if (EnableVisualEffects(prec))
    {
        if (_secondClouds.Active() || _secondFire.Active())
        {
            const Matrix4 toWorld = Transform() * SecondGunTransform();
            const Vector3 muzzle(VFastTransform, toWorld, Type()->_secondTurret._pos);
            _secondClouds.Simulate(muzzle, Speed() * 0.7 + toWorld.Rotate(Type()->_secondTurret._dir) * 5.0, 0.35, deltaT);
            _secondFire.Simulate(muzzle, deltaT);
        }
        if (_mGunClouds.Active() || _mGunFire.Active())
        {
            Matrix4Val toWorld = Transform() * ShootTransform();
            Vector3Val dir = toWorld.Direction();
            Vector3 gunPos(VFastTransform, toWorld, Type()->_gunPos);
            _mGunClouds.Simulate(gunPos, Speed() * 0.7 + dir * 5.0, 0.35, deltaT);
            _mGunFire.Simulate(gunPos, deltaT);
        }
        {
            Matrix4Val toWorld = Transform() * ShootTransform();
            const Vector3 muzzle(VFastTransform, toWorld, Type()->_gunPos);
            SimulateMuzzleVents(muzzle, toWorld.Direction(), deltaT);
            for (Flame& flame : _flames)
            {
                if (flame.flash && Glob.uiTime < flame.until && flame.second)
                {
                    const Matrix4 second = Transform() * SecondGunTransform();
                    const Vector3 dir = second.Rotate(Type()->_secondTurret._dir);
                    flame.flash->SetPosition(second.FastTransform(Type()->_secondTurret._pos) + dir * flame.length);
                    flame.flash->SetLean(dir);
                }
                else if (flame.flash && Glob.uiTime < flame.until)
                {
                    flame.flash->SetPosition(muzzle + toWorld.Direction() * flame.length);
                    flame.flash->SetLean(toWorld.Direction());
                }
                else
                {
                    flame.flash = nullptr;
                }
            }
        }
    }

    base::Simulate(deltaT, prec);
}

bool HelicopterAuto::EngineIsOn() const
{
    return _rotorSpeedWanted > 0.5f;
}

void HelicopterAuto::EngineOn()
{
    _rotorSpeedWanted = 1;
    base::EngineOn();
    // keep landed
}
void HelicopterAuto::EngineOff() {}
void HelicopterAuto::EngineOffAction()
{
    StopRotor();
}

float HelicopterAuto::MakeAirborne()
{
    EngineOn();
    _rotorSpeed = _rotorSpeedWanted = 1.0;
    _mainRotor = _mainRotorWanted = 0.7;
    _pilotHeight = _defPilotHeight;
    _landContact = false;
    _objectContact = false;
    return _defPilotHeight;
}

void HelicopterAuto::SetFlyingHeight(float val)
{
    _defPilotHeight = val;
}

bool Helicopter::Airborne() const
{
    return !_landContact;
}

void HelicopterAuto::StopRotor()
{
    _rotorSpeedWanted = 0;
    base::EngineOff();
}

float Helicopter::TailRotorLoss() const
{
    return Type()->_maxMainRotorDive <= 0.01f
               ? std::min(1.0f, GetHitCont(Type()->_rotorVHit) * EffectTuning::HeliTailRotorFragility)
               : 0.0f;
}

float Helicopter::MainRotorLoss() const
{
    return GetHitCont(Type()->_rotorHHit);
}

float Helicopter::BladeLoss() const
{
    const auto& parts = Type()->_wreckRotors;
    int blades = 0, lost = 0;
    for (size_t i = 0; i < parts.size() && i < 32; i++)
    {
        if (parts[i].piece && strstr(static_cast<const char*>(parts[i].selection), "rotor_blade"))
        {
            blades++;
            lost += (_wreckShed & (1u << i)) ? 1 : 0;
        }
    }
    return blades > 0 ? static_cast<float>(lost) / blades : 0.0f;
}

bool Helicopter::PipSightWorks() const
{
    return _sightHit[0] < 1; // (the screen the TADS's, the PNVS on or not)
}

float Helicopter::AvionicsLoss() const
{
    return GetHitCont(Type()->_avionicsHit);
}

bool Helicopter::EngineLost() const
{
    return GetHit(Type()->_engineHit) >= 0.9f || _fuel <= 0 || _crashLanded;
}

float Helicopter::MissileLaunchCone() const
{
    const auto* mi24 = VehicleTypes.New("Mi24");
    const auto* cobra = VehicleTypes.New("Cobra");
    const bool fixed = (mi24 && GetType()->IsKindOf(mi24)) || (cobra && GetType()->IsKindOf(cobra));
    return fixed ? EffectTuning::HeliMissileLaunchCone * (H_PI / 180) : 0.0f;
}

float Helicopter::MissileGuidanceCone() const
{
    const auto* mi24 = VehicleTypes.New("Mi24");
    float cone = mi24 && GetType()->IsKindOf(mi24) ? EffectTuning::HeliMissileGuideCone * (H_PI / 180) : 0.0f;
    // its avionics damaged: the sight wanders, the cone narrows
    if (const float loss = AvionicsLoss(); loss > 0.3f)
    {
        cone = (cone > 0 ? cone : H_PI) * (1.3f - loss);
    }
    return cone;
}

// An aircraft's damage by the round's calibre (helicopters' and aeroplanes':
// their armour a class of its own, the owner 11-22): rifles little, 7.62 mm not
// much, 12.7 mm and up much, an explosive cannon round (the Shilka's, the
// Vulcan's) most; shells, rockets and missiles as they are
float AircraftHitScale(RString ammo)
{
    using namespace EffectTuning;
    if (ammo.GetLength() == 0)
    {
        return 1;
    }
    const ParamEntry* cls = (Pars >> "CfgAmmo").FindEntry(ammo);
    const ParamEntry* sim = cls ? cls->FindEntry("simulation") : nullptr;
    if (!sim || stricmp(RStringB(*sim), "shotBullet"))
    {
        return 1;
    }
    const float hit = (*cls) >> "hit";
    const ParamEntry* explosive = cls->FindEntry("explosive");
    if (explosive && static_cast<int>(*explosive) != 0 && hit > HeliMediumHit)
    {
        return HeliCannonScale;
    }
    return hit <= HeliRifleHit ? HeliRifleScale : hit <= HeliMediumHit ? HeliMediumScale : HeliHeavyScale;
}

// a bullet that does not burst
static bool SolidRound(RString ammo)
{
    const ParamEntry* cls = ammo.GetLength() > 0 ? (Pars >> "CfgAmmo").FindEntry(ammo) : nullptr;
    const ParamEntry* sim = cls ? cls->FindEntry("simulation") : nullptr;
    const ParamEntry* explosive = cls ? cls->FindEntry("explosive") : nullptr;
    return sim && !stricmp(RStringB(*sim), "shotBullet") && !(explosive && static_cast<int>(*explosive) != 0);
}

// a bullet below .50 calibre
static bool SmallRound(RString ammo)
{
    return SolidRound(ammo) && static_cast<float>((Pars >> "CfgAmmo" >> ammo) >> "hit") < EffectTuning::HeliBreaksHit;
}

void Helicopter::DoDammage(EntityAI* owner, Vector3Par pos, float val, float valRange, RString ammo)
{
    using namespace EffectTuning;
    const bool aa = !stricmp(ammo, "AA") || !stricmp(ammo, "9K32");
    const float scale = aa ? HeliAAStructural : AircraftHitScale(ammo);
    const float before = GetTotalDammage();
    const bool solid = SolidRound(ammo), small = SmallRound(ammo);
    const int tailRotor = Type()->_rotorVHit.GetIndex();
    const float tailRotorBefore = tailRotor >= 0 ? GetHitCont(Type()->_rotorVHit) : 0;
    base::DoDammage(owner, pos, val * scale, valRange, ammo);
    // (its tail rotor, worn down by small rounds only: stopped, not torn off)
    if (tailRotor >= 0 && GetHitCont(Type()->_rotorVHit) > tailRotorBefore)
    {
        _tailRotorBreaks = !small;
    }
    if (solid && tailRotor >= 0 && GetHitCont(Type()->_rotorVHit) > tailRotorBefore + HeliRotorPerRound)
    {
        ChangeHit(tailRotor, tailRotorBefore + HeliRotorPerRound);
    }
    // a part struck hard enough breaking away while it still flies: a pod, a
    // pylon, a skid, a blade, its tail (and its tail rotor with it, the
    // aircraft spinning); the owner 11-22
    if (!small && !IsDammageDestroyed() && pos.SquareSize() > 1e-4f)
    {
        const auto& parts = Type()->_wreckRotors;
        for (size_t i = 0; i < parts.size() && i < 32; i++)
        {
            const auto& r = parts[i];
            if (!r.piece || (_wreckShed & (1u << i)))
            {
                continue;
            }
            const float m = 0.4f;
            if (pos.X() < r.lo.X() - m || pos.X() > r.hi.X() + m || pos.Y() < r.lo.Y() - m || pos.Y() > r.hi.Y() + m ||
                pos.Z() < r.lo.Z() - m || pos.Z() > r.hi.Z() + m)
            {
                continue;
            }
            // (the tail a good deal more than a pod or a blade: not off to a few
            // 12.7 mm rounds; the owner 11-24)
            const bool tail = strstr(static_cast<const char*>(r.selection), "tail") != nullptr;
            _pieceHurt[i] += solid && tail ? std::min(val * scale, HeliTailPerRound) : val * scale;
            if (_pieceHurt[i] >= (tail ? HeliTailOffDamage : HeliPieceOffDamage) && ShedPart(i))
            {
                if (strstr(static_cast<const char*>(r.selection), "tail") && Type()->_rotorVHit.GetIndex() >= 0)
                {
                    ChangeHit(Type()->_rotorVHit.GetIndex(), 1.0f);
                }
                LOG_INFO(AI, "{}: {} broken away in flight", static_cast<const char*>(GetDebugName()),
                         static_cast<const char*>(r.selection));
            }
        }
    }
    // (an explosive round, a shell's, a rocket's, a 20-30 mm high explosive's,
    // striking at or near an engine (its box, 1.5 m about): a chance of setting
    // it alight; the owner 11-26)
    if (!_engineFireStarted && pos.SquareSize() > 1e-4f && val > 0 && ammo.GetLength() > 0)
    {
        const ParamEntry* cls = (Pars >> "CfgAmmo").FindEntry(ammo);
        const ParamEntry* indirect = cls ? cls->FindEntry("indirectHit") : nullptr;
        if (indirect && static_cast<float>(*indirect) > 0)
        {
            for (const auto& box : Type()->_engineBoxes)
            {
                const float m = 1.5f;
                if (pos.X() < box.min.X() - m || pos.X() > box.max.X() + m || pos.Y() < box.min.Y() - m ||
                    pos.Y() > box.max.Y() + m || pos.Z() < box.min.Z() - m || pos.Z() > box.max.Z() + m)
                {
                    continue;
                }
                if (GRandGen.RandomValue() < EffectTuning::HeliEngineFireChance)
                {
                    _engineFireStarted = true;
                    LOG_INFO(AI, "{}: an engine set alight by {}", static_cast<const char*>(GetDebugName()),
                             static_cast<const char*>(ammo));
                }
                break;
            }
        }
    }
    // a sight struck (the OH-58's mast sight, the AH-64's TADS or PNVS): worn by
    // the hit, broken (Transport::SightDestroyed: its view dark, no thermal, its
    // screen blank) at HeliSightOffDamage; the owner 11-25
    if (pos.SquareSize() > 1e-4f && val > 0)
    {
        for (const auto& box : Type()->_sightBoxes)
        {
            const float m = 0.03f; // (the AH-64's TADS and PNVS boxes 0.1 m apart)
            if (pos.X() < box.min.X() - m || pos.X() > box.max.X() + m || pos.Y() < box.min.Y() - m ||
                pos.Y() > box.max.Y() + m || pos.Z() < box.min.Z() - m || pos.Z() > box.max.Z() + m)
            {
                continue;
            }
            const bool was = _sightHit[box.which] >= 1;
            _sightHit[box.which] = floatMin(_sightHit[box.which] + val * scale / EffectTuning::HeliSightOffDamage, 1.0f);
            if (!was && _sightHit[box.which] >= 1)
            {
                LOG_INFO(AI, "{}: the {} sight shot away", static_cast<const char*>(GetDebugName()),
                         box.which == 0 ? "gunner's" : "pilot's");
            }
        }
    }
    // (a sight split off as a part of its own, the AH-64A's TADS and PNVS
    // "gpp_sight_gunner", "gpp_sight_pilot": broken off once shot away; and
    // shot off, shot away; the owner 11-25)
    if (!IsDammageDestroyed())
    {
        const auto& parts = Type()->_wreckRotors;
        for (size_t i = 0; i < parts.size() && i < 32; i++)
        {
            const char* name = static_cast<const char*>(parts[i].selection);
            const int which = !parts[i].piece             ? -1
                              : strstr(name, "sight_gunner") ? 0
                              : strstr(name, "sight_pilot")  ? 3
                                                             : -1;
            if (which < 0)
            {
                continue;
            }
            if (_wreckShed & (1u << i))
            {
                _sightHit[which] = 1;
            }
            else if (!small && _sightHit[which] >= 1 && ShedPart(i))
            {
                LOG_INFO(AI, "{}: its {} broken off", static_cast<const char*>(GetDebugName()), name);
            }
        }
    }
    // a missile against aircraft: never shrugged off (its burst's strength: a
    // direct hit 1, its indirect hit at the burst's distance less)
    const float strength = aa ? std::clamp(val * GetArmor() / 150.0f, 0.0f, 1.0f) : 0.0f;
    if (aa && strength > 0.05f && !IsDammageDestroyed())
    {
        const float floor = before + HeliAAMinStructural * strength;
        if (GetTotalDammage() < floor)
        {
            SetTotalDammage(std::min(floor, 1.0f));
        }
        if (strength > 0.5f && GRandGen.RandomValue() < HeliAACritical)
        {
            const HitPoint* vital[] = {&Type()->_engineHit, &Type()->_rotorHHit, &Type()->_rotorVHit};
            const HitPoint* part = vital[std::min(2, toIntFloor(GRandGen.RandomValue() * 3))];
            if (part->GetIndex() >= 0)
            {
                ChangeHit(part->GetIndex(), 1.0f);
                LOG_INFO(AI, "{}: the missile wrecked a vital part ({})", (const char*)GetDebugName(),
                         part == vital[0] ? "engine" : part == vital[1] ? "main rotor" : "tail rotor");
            }
        }
        if (IsDammageDestroyed() && !_isDead)
        {
            Destroy(owner, GetTotalDammage(), 0.05, 0.1);
        }
    }
    if (owner && owner != this && val > 0)
    {
        _lastAttacker = owner->Position();
    }
    // the player aboard feels it: a jolt as hard as the damage done (a missile
    // the hardest)
    if (const float done = GetTotalDammage() - before; done > 0.001f && GWorld->CameraOn() == this)
    {
        GWorld->AddShake(std::min(0.004f + done * (aa ? 0.12f : 0.08f), 0.022f));
    }
    // (the parts' state after a hit, in the log)
    if (val > 0 && GetTotalDammage() > before + 0.005f)
    {
        LOG_INFO(AI, "{}: hit ({}): total {:.2f}, tail rotor {:.2f}, main rotor {:.2f}, engine {:.2f}, avionics {:.2f}, hull {:.2f}",
                 (const char*)GetDebugName(), (const char*)ammo, GetTotalDammage(), TailRotorLoss(), MainRotorLoss(),
                 GetHitCont(Type()->_engineHit), AvionicsLoss(), GetHitCont(Type()->_hullHit));
    }
    // a part damaged: a spark where it was struck
    if (!aa && val * scale > 0 && GetTotalDammage() > before && GScene)
    {
        HitSparks(PositionModelToWorld(pos), DirectionUp(), 0.35f);
    }
    if (!aa || !_shape->HitpointsLevel())
    {
        return;
    }
    // the missile's blast and fragments: the parts nearest it wrecked
    Shape* hitShape = _shape->HitpointsLevel();
    const HitPointList& hitpoints = GetType()->GetHitPoints();
    int first = -1, second = -1;
    float firstD = 1e10f, secondD = 1e10f;
    for (int i = 0; i < hitpoints.Size(); i++)
    {
        const int index = hitpoints[i]->GetSelection();
        if (index < 0)
        {
            continue;
        }
        const NamedSelection& sel = hitShape->NamedSel(index);
        float nearest = 1e10f;
        for (int j = 0; j < sel.Size(); j++)
        {
            nearest = std::min(nearest, hitShape->Pos(sel[j]).Distance2(pos));
        }
        if (nearest < firstD)
        {
            second = first, secondD = firstD;
            first = i, firstD = nearest;
        }
        else if (nearest < secondD)
        {
            second = i, secondD = nearest;
        }
    }
    if (first >= 0)
    {
        ChangeHit(first, std::min(1.0f, _hit[first] + HeliAANearest));
    }
    if (second >= 0)
    {
        ChangeHit(second, std::min(1.0f, _hit[second] + HeliAASecond));
    }
}

bool Helicopter::DecoysActive() const
{
    return Glob.time.toFloat() < _decoysUntil;
}

void Helicopter::DropFlares()
{
    using namespace EffectTuning;
    if (_flaresLeft < 0)
    {
        _flaresLeft = HeliFlares;
    }
    const float now = Glob.time.toFloat();
    if (_flaresLeft <= 0 || now < _flareReady || IsDammageDestroyed())
    {
        return;
    }
    _flaresLeft = std::max(0, _flaresLeft - HeliFlaresPerDrop);
    _flareReady = now + HeliFlareEvery;
    _decoysUntil = now + HeliFlareBurn;
    // white-hot, thrown out on either side well clear of it and falling
    // behind, burning bright (a light by night) and trailing white smoke
    // (GR_HeliFlare); sparks as they go
    static Ref<VehicleNonAIType> flareType = VehicleTypes.New("GR_HeliFlare");
    const AmmoType* flare = dynamic_cast<AmmoType*>(flareType.GetRef());
    for (int side = -1; side <= 1; side += 2)
    {
        const Vector3 at = PositionModelToWorld(Vector3(side * GetRadius() * 0.25f, -GetRadius() * 0.1f, -GetRadius() * 0.2f));
        HitSparks(at, DirectionAside() * float(side) - VUp * 0.5f, 3.0f);
        Shot* shot = flare ? NewShot(this, flare, nullptr) : nullptr;
        if (!shot)
        {
            continue;
        }
        Matrix4 m(MIdentity);
        m.SetPosition(at);
        shot->SetTransform(m);
        shot->SetSpeed(Speed() + DirectionAside() * (float(side) * HeliFlareThrow) - Direction() * 6.0f + VUp * 3.0f);
        GLOB_WORLD->AddFastVehicle(shot);
    }
}

// a missile coming at it: flares (an AI pilot; the player drops his own)
void Helicopter::WatchForMissiles()
{
    using namespace EffectTuning;
    const float now = Glob.time.toFloat();
    if (now < _missileCheck || !Driver() || Driver()->QIsManual() || IsDammageDestroyed())
    {
        return;
    }
    _missileCheck = now + 0.25f;
    for (int i = 0; i < GWorld->NFastVehicles(); i++)
    {
        const Missile* missile = dyn_cast<Missile>(GWorld->GetFastVehicle(i));
        if (missile && missile->Target() == this && missile->Position().Distance2(Position()) < Square(HeliFlareWarnRange))
        {
            // (and flown evasively: low, fast, weaving)
            _evadeUntil = std::max(_evadeUntil, now + HeliEvadeAfterMissile);
            if (missile->HeatSeeking())
            {
                DropFlares();
                return;
            }
        }
    }
}

// A pod or pylon shot away (a piece "wpn_pod", "pod_", "wpn_hardpoint",
// "weapon_pilon"): the missiles hung on it (its missile proxies, inside its box)
// gone with it, as many as were still loaded; a rocket pod (no missile on it)
// its share of the rockets, the pods' rockets split between them. the owner 11-24: the
// Mi-24's Shturm rail took one missile with it, not its two; the AH-1's and
// AH-64's launchers carry four.
void Helicopter::LoseStoresOf(size_t piece)
{
    const auto& parts = Type()->_wreckRotors;
    Shape* first = _shape->LevelOpaque(0);
    if (piece >= parts.size() || !first || !parts[piece].piece)
    {
        return;
    }
    auto isStore = [](const char* n)
    { return strstr(n, "wpn_pod") || strstr(n, "pod_") || strstr(n, "wpn_hardpoint") || strstr(n, "weapon_pilon"); };
    if (!isStore(static_cast<const char*>(parts[piece].selection)))
    {
        return;
    }
    // the missile proxies on a piece (by id), loaded or not: each its nearest
    // store's (a pod's, a pylon's, a winglet's), within 1.5 m of its box (the
    // missiles hang under their rails, outside the rails' own box: the
    // Longbow's outer launchers, the AH-1's TOW tubes; the owner 11-25)
    auto boxDistance = [&](size_t k, Vector3Par at)
    {
        const auto& r = parts[k];
        const float dx = std::max({r.lo.X() - at.X(), 0.0f, at.X() - r.hi.X()});
        const float dy = std::max({r.lo.Y() - at.Y(), 0.0f, at.Y() - r.hi.Y()});
        const float dz = std::max({r.lo.Z() - at.Z(), 0.0f, at.Z() - r.hi.Z()});
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };
    auto onPiece = [&](size_t k)
    {
        std::vector<int> ids;
        for (int p = 0; p < first->NProxies(); p++)
        {
            const ProxyObject& proxy = first->Proxy(p);
            const EntityType* type = proxy.obj ? proxy.obj->GetVehicleType() : nullptr;
            if (!type || strcmp(type->_simName, "maverickweapon") || proxy.id < 1 || proxy.id > 64)
            {
                continue;
            }
            const Vector3 at = proxy.obj->Position();
            size_t nearest = parts.size();
            float best = 1.5f;
            for (size_t q = 0; q < parts.size() && q < 32; q++)
            {
                if (!parts[q].piece || !isStore(static_cast<const char*>(parts[q].selection)))
                {
                    continue;
                }
                const float d = boxDistance(q, at);
                if (d < best)
                {
                    best = d;
                    nearest = q;
                }
            }
            // (or a store on this one: a pod on the winglet shot away with it)
            bool carried = nearest == k;
            if (!carried && nearest < parts.size())
            {
                const Vector3 mid = (parts[nearest].lo + parts[nearest].hi) * 0.5f;
                carried = boxDistance(k, mid) < 0.3f;
            }
            if (carried)
            {
                ids.push_back(proxy.id);
            }
        }
        return ids;
    };
    // (tests: every proxy, where it is, and the parts' boxes)
    if (std::getenv("GP_TEST_SHEDSTORE"))
    {
        static bool listed = false;
        if (!listed)
        {
            listed = true;
            for (int p = 0; p < first->NProxies(); p++)
            {
                const ProxyObject& proxy = first->Proxy(p);
                const EntityType* type = proxy.obj ? proxy.obj->GetVehicleType() : nullptr;
                const Vector3 at = proxy.obj ? proxy.obj->Position() : VZero;
                LOG_INFO(AI, "GP test: proxy id {} sim {} at {:.2f} {:.2f} {:.2f}", proxy.id,
                         type ? static_cast<const char*>(type->_simName) : "-", at.X(), at.Y(), at.Z());
            }
            for (size_t q = 0; q < parts.size() && q < 32; q++)
            {
                LOG_INFO(AI, "GP test: part {} piece {} box {:.2f} {:.2f} {:.2f} - {:.2f} {:.2f} {:.2f}",
                         static_cast<const char*>(parts[q].selection), parts[q].piece, parts[q].lo.X(), parts[q].lo.Y(),
                         parts[q].lo.Z(), parts[q].hi.X(), parts[q].hi.Y(), parts[q].hi.Z());
            }
        }
    }
    const std::vector<int> ids = onPiece(piece);
    if (!ids.empty())
    {
        // (as drawn: the first nMissiles ids not lost already are the loaded ones)
        const int loaded = CountMissiles();
        int lose = 0;
        for (const int id : ids)
        {
            if (_lostMissileProxies & (1ull << (id - 1)))
            {
                continue;
            }
            int rank = id;
            for (int k = 1; k < id; k++)
            {
                rank -= (_lostMissileProxies & (1ull << (k - 1))) ? 1 : 0;
            }
            lose += rank <= loaded ? 1 : 0;
        }
        for (const int id : ids)
        {
            _lostMissileProxies |= 1ull << (id - 1);
        }
        for (int i = 0; i < NMagazines() && lose > 0; i++)
        {
            Magazine* mag = GetMagazine(i);
            const AmmoType* ammo = mag && mag->_type && mag->_type->_modes.Size() > 0 ? mag->_type->_modes[0]->_ammo : nullptr;
            if (!ammo || ammo->_simulation != AmmoShotMissile || ammo->maxControlRange < 10)
            {
                continue;
            }
            const int take = std::min(lose, static_cast<int>(mag->_ammo));
            mag->_ammo -= take;
            lose -= take;
        }
        LOG_INFO(AI, "{}: {} lost with its {} missiles", (const char*)GetDebugName(),
                 (const char*)parts[piece].selection, static_cast<int>(ids.size()));
    }
    // the rockets: a rocket pod's (a pod with no missile on it) share of those
    // left, or, on an aircraft whose pods are not parts of their own (the
    // AH-64A's, hung under its winglets), a winglet's or pylon's share (the pods
    // fired from in turn, each holding as many as the others still on: those
    // left over the stores still on, this one with them; the owner 11-25)
    // (missiles not drawn one by one, the Mi-24's and the AH-1's, theirs part of
    // their launchers: those on the outermost pair of stores, the wingtip rails,
    // the AH-1's outer TOW launchers; each its share of the missiles left over
    // the launchers still on; the owner 11-25)
    bool missileProxies = false;
    for (int p = 0; p < first->NProxies() && !missileProxies; p++)
    {
        const EntityType* type = first->Proxy(p).obj ? first->Proxy(p).obj->GetVehicleType() : nullptr;
        missileProxies = type && !strcmp(type->_simName, "maverickweapon");
    }
    auto isStorePiece = [&](size_t k) { return parts[k].piece && isStore(static_cast<const char*>(parts[k].selection)); };
    float middle = 0, outer = 0;
    int stores = 0;
    for (size_t k = 0; k < parts.size() && k < 32; k++)
    {
        if (isStorePiece(k))
        {
            middle += (parts[k].lo.X() + parts[k].hi.X()) * 0.5f;
            stores++;
        }
    }
    middle = stores ? middle / stores : 0.0f;
    for (size_t k = 0; k < parts.size() && k < 32; k++)
    {
        if (isStorePiece(k))
        {
            outer = std::max(outer, std::fabs((parts[k].lo.X() + parts[k].hi.X()) * 0.5f - middle));
        }
    }
    auto isLauncher = [&](size_t k)
    {
        return !missileProxies && stores > 2 && isStorePiece(k) &&
               std::fabs((parts[k].lo.X() + parts[k].hi.X()) * 0.5f - middle) > outer - 0.45f;
    };
    if (isLauncher(piece))
    {
        int launchers = 0;
        for (size_t k = 0; k < parts.size() && k < 32; k++)
        {
            launchers += isLauncher(k) && (k == piece || !(_wreckShed & (1u << k))) ? 1 : 0;
        }
        for (int i = 0; i < NMagazines() && launchers > 0; i++)
        {
            Magazine* mag = GetMagazine(i);
            const AmmoType* ammo =
                mag && mag->_type && mag->_type->_modes.Size() > 0 ? mag->_type->_modes[0]->_ammo : nullptr;
            if (!ammo || ammo->_simulation != AmmoShotMissile ||
                !(ammo->maxControlRange >= 10 || ammo->irLock || ammo->laserLock))
            {
                continue;
            }
            const int share = (static_cast<int>(mag->_ammo) + launchers - 1) / launchers;
            mag->_ammo = std::max(0, static_cast<int>(mag->_ammo) - share);
            LOG_INFO(AI, "{}: {} lost with its {} missiles", (const char*)GetDebugName(),
                     (const char*)parts[piece].selection, share);
            break;
        }
        return;
    }
    auto isPod = [&](size_t k)
    {
        return parts[k].piece && strstr(static_cast<const char*>(parts[k].selection), "pod") && onPiece(k).empty() &&
               !isLauncher(k);
    };
    bool podParts = false;
    for (size_t k = 0; k < parts.size() && k < 32; k++)
    {
        podParts = podParts || isPod(k);
    }
    auto carriesRockets = [&](size_t k)
    {
        if (!parts[k].piece)
        {
            return false;
        }
        const char* n = static_cast<const char*>(parts[k].selection);
        return podParts ? isPod(k) : (strstr(n, "weapon_pilon") || strstr(n, "wpn_hardpoint"));
    };
    if (!carriesRockets(piece))
    {
        return;
    }
    int pods = 0;
    for (size_t k = 0; k < parts.size() && k < 32; k++)
    {
        if (carriesRockets(k) && (k == piece || !(_wreckShed & (1u << k))))
        {
            pods++;
        }
    }
    for (int i = 0; i < NMagazines() && pods > 0; i++)
    {
        Magazine* mag = GetMagazine(i);
        const AmmoType* ammo = mag && mag->_type && mag->_type->_modes.Size() > 0 ? mag->_type->_modes[0]->_ammo : nullptr;
        if (!ammo || ammo->_simulation != AmmoShotMissile || ammo->maxControlRange >= 10 || ammo->irLock || ammo->laserLock)
        {
            continue;
        }
        const int share = (static_cast<int>(mag->_ammo) + pods - 1) / pods;
        mag->_ammo = std::max(0, static_cast<int>(mag->_ammo) - share);
        LOG_INFO(AI, "{}: {} lost with {} rockets", (const char*)GetDebugName(), (const char*)parts[piece].selection,
                 share);
        break;
    }
}

// Struck the ground hard and lived: the turning rotor's blades broken off on it
// (or the whole rotor torn away, the harder the likelier), and its other parts,
// skids by the fall, pods, pylons and the tail by the blow, off as it struck.
void Helicopter::ShedOnImpact(float impact, float rotorTurning)
{
    const auto& parts = Type()->_wreckRotors;
    const float fall = std::max(-Speed().Y(), 0.0f);
    const float blow = std::clamp((impact - 6) / 10.0f, 0.0f, 1.0f);
    int shed = 0;
    if (rotorTurning > 0.3f)
    {
        bool rotorOff = false;
        for (size_t i = 0; i < parts.size() && i < 32; i++)
        {
            if (parts[i].main && !parts[i].piece && GRandGen.RandomValue() < 0.15f + 0.6f * blow && ShedPart(i))
            {
                rotorOff = true, shed++;
            }
        }
        for (size_t i = 0; !rotorOff && i < parts.size() && i < 32; i++)
        {
            if (parts[i].piece && strstr(static_cast<const char*>(parts[i].selection), "rotor_blade") &&
                GRandGen.RandomValue() < 0.35f + 0.5f * blow && ShedPart(i))
            {
                shed++;
            }
        }
    }
    for (size_t i = 0; i < parts.size() && i < 32; i++)
    {
        if (!parts[i].piece)
        {
            continue;
        }
        const char* n = static_cast<const char*>(parts[i].selection);
        if (strstr(n, "rotor_blade"))
        {
            continue;
        }
        const float p = strstr(n, "skid") ? 0.6f * std::clamp((fall - 5) / 8.0f, 0.0f, 1.0f)
                        : strstr(n, "tail") ? 0.35f * std::clamp((impact - 10) / 8.0f, 0.0f, 1.0f)
                                            : 0.5f * blow;
        if (p > 0 && GRandGen.RandomValue() < p && ShedPart(i))
        {
            shed++;
        }
    }
    if (shed > 0)
    {
        LOG_INFO(AI, "{}: {} parts off as it struck at {:.1f} m/s", (const char*)GetDebugName(), shed, impact);
    }
}

void Helicopter::SurviveCrash(float impact)
{
    using namespace EffectTuning;
    _crashLanded = true;
    EngineOffAction();
    // the blades broken on the ground: nothing left turning
    _rotorSpeedWanted = 0;
    _rotorSpeed = 0;
    _mainRotor = _mainRotorWanted = 0;
    // wrecked, not destroyed
    const float hard = std::clamp((impact - 4) / (HeliSurvivableImpact - 4), 0.0f, 1.0f);
    SetTotalDammage(std::max(GetTotalDammage(), std::min(HeliCrashMaxDammage, 0.4f + 0.45f * hard)));
    // the crew: hurt by how hard it came down
    const auto hurt = [&](EntityAI* man)
    {
        if (man && !man->IsDammageDestroyed())
        {
            const float injury = hard * (0.3f + 0.4f * GRandGen.RandomValue());
            man->SetTotalDammage(std::min(0.85f, man->GetTotalDammage() + injury));
        }
    };
    hurt(Driver());
    hurt(Gunner());
    hurt(Commander());
    for (int i = 0; i < GetManCargo().Size(); i++)
    {
        hurt(GetManCargo()[i]);
    }
    LOG_INFO(AI, "{}: crash survived at {:.1f} m/s", (const char*)GetDebugName(), impact);
}

// The AH-64's TADS (fire control 11) zooming in on a target as the gunner locks
// it: his sight to its narrowest field once, at the lock (his zoom keys his own
// again after it); the pilot's screen, its picture, zoomed with it as long as
// the lock holds (Transport::PipZoom). the owner 12-10.
bool Transport::TadsLocked() const
{
    if (Type()->_fireControl != 11)
    {
        return false;
    }
    const Target* target = GetFireTarget();
    return _sightTrack || (target && target->idExact && !target->idExact->IsDammageDestroyed());
}

void Helicopter::SimulateTadsZoom()
{
    const bool locked = TadsLocked();
    if (locked && !_tadsLocked && GWorld)
    {
        const AIUnit* gunner = GunnerUnit();
        if (gunner && gunner == GWorld->FocusOn() && GWorld->GetCameraType() == CamGunner && !_sightTrack)
        {
            if (const ParamEntry* optics = Type()->_par->FindEntry("ViewOptics"))
            {
                if (const ParamEntry* minFov = optics->FindEntry("minFov"))
                {
                    GWorld->SetOpticsFov(*minFov);
                }
            }
        }
    }
    _tadsLocked = locked;
}

void Helicopter::SimulateFcr(float deltaT)
{
    // (config fcr: its reach, metres; the AH-64D Longbow's 8 km)
    const ParamEntry* fcr = Type()->_par->FindEntry("fcr");
    const float reach = fcr ? static_cast<float>(*fcr) : 0.0f;
    if (reach <= 0 || _isDead || !EngineIsOn() || !IsLocal())
    {
        return;
    }
    _fcrSweep -= deltaT;
    if (_fcrSweep > 0)
    {
        return;
    }
    _fcrSweep = 2.5f; // (a sweep every few seconds)
    AIUnit* crew = CommanderUnit() ? CommanderUnit() : PilotUnit();
    AIGroup* group = crew ? crew->GetGroup() : nullptr;
    AICenter* center = group ? group->GetCenter() : nullptr;
    if (!center)
    {
        return;
    }
    // the radar on its mast, above the rotor
    const Vector3 mast = PositionModelToWorld(Vector3(0, GetShape() ? GetShape()->Max().Y() : 3.0f, 0));
    int found = 0;
    for (int i = 0; i < GWorld->NVehicles(); i++)
    {
        EntityAI* target = dyn_cast<EntityAI>(GWorld->GetVehicle(i));
        if (!target || target == this || dyn_cast<Person>(target) || target->IsDammageDestroyed() ||
            !center->IsEnemy(target->GetTargetSide()))
        {
            continue;
        }
        if (target->Position().Distance2(mast) > Square(reach))
        {
            continue;
        }
        // (millimetre wave: a forest or a thick canopy in the way stops it, thin
        // scrub weakens it (the clearer the line, the likelier a return); a vehicle
        // moving shows up more surely than one standing; weaker toward its reach)
        const float clear = GLandscape->Visible(mast, this, target, 1, ObjIntersectView);
        if (clear < 0.3f)
        {
            continue;
        }
        const float moving = target->Speed().SquareSize() > 1.0f ? 1.0f : 0.65f;
        const float far = std::clamp(1.0f - (target->Position().Distance(mast) - 0.75f * reach) / (0.5f * reach), 0.5f, 1.0f);
        if (GRandGen.RandomValue() > std::min(clear, 1.0f) * moving * far)
        {
            continue;
        }
        group->AddTarget(target, 1.0f, 1.0f, 0.0f);
        found++;
    }
    if (std::getenv("GPDBG_FCR") && found > 0)
    {
        LOG_INFO(AI, "GPDBG fcr {}: {} vehicles", static_cast<const char*>(GetDebugName()), found);
    }
}

void Helicopter::SimulateDownwash(float deltaT)
{
    // (its rotor turning, lifting: the air it drives down through its disc,
    // some 22 m/s at full lift, a good part of it as soon as it turns fast enough for dust)
    if (_isDead || _rotorSpeed < 0.3f || !GetShape() || !GLandscape)
    {
        return;
    }
    const float now = Glob.time.toFloat();
    const float lift = _rotorSpeed * std::clamp(0.55f + 0.45f * _mainRotor, 0.3f, 1.0f);
    const Vector3 lo = GetShape()->Min(), hi = GetShape()->Max();
    const float radius = 0.42f * std::max(hi.Z() - lo.Z(), hi.X() - lo.X());
    const Vector3 hub = PositionModelToWorld(Vector3(0, hi.Y() * 0.85f, 0));
    const float groundY = GLandscape->SurfaceYAboveWater(hub.X(), hub.Z());
    const float height = hub.Y() - groundY;
    Downwash::Note(this, hub, radius, 22.0f * std::pow(lift, 0.6f), groundY, now);

    // the trees and bushes under it bent out, a low one's the most (the one
    // nearest the camera, of those blowing this frame)
    const float reachDown = 35.0f;
    if (height < reachDown)
    {
        static float bestTime = -1, bestDist = 0;
        const float dist = GScene && GScene->GetCamera() ? GScene->GetCamera()->Position().Distance(hub) : 0;
        if (bestTime != now || dist < bestDist)
        {
            bestTime = now, bestDist = dist;
            GEngine->SetDownwash(hub.X(), groundY, hub.Z(), radius * 1.3f,
                                 1.6f * lift * std::clamp(1 - height / reachDown, 0.0f, 1.0f), now);
        }
    }

    // a little dust off dry ground under it, blown out along the ground
    const float reachDust = 30.0f;
    const bool water = GLandscape->SurfaceY(hub.X(), hub.Z()) < groundY - 0.05f;
    if (height >= reachDust || water)
    {
        _dustDue = 0;
        return;
    }
    static CloudletSource* dust = nullptr;
    if (!dust)
    {
        dust = new CloudletSource(); // (never freed, like the other effects' sources)
        dust->Load(Pars >> "CfgCloudlets" >> "Explosion");
        dust->SetShape(GLOB_SCENE->Preloaded(CloudletBasic));
        dust->ResetTemperatureTable();
        dust->SetColor(Color(0.62f, 0.56f, 0.46f));
        dust->SetTimes(3.5f, 0.5f);
        dust->SetFades(0.4f, 0.1f, 2.5f);
        dust->SetClimbRate(0.3f, -0.5f, 1.5f);
    }
    const float strength = lift * (1 - height / reachDust);
    _dustDue += deltaT * 30.0f * strength;
    for (; _dustDue >= 1; _dustDue -= 1)
    {
        const float a = GRandGen.RandomValue() * 2 * H_PI;
        const float r = radius * (0.4f + 0.8f * GRandGen.RandomValue());
        const Vector3 out(std::cos(a), 0, std::sin(a));
        const Vector3 at(hub.X() + out.X() * r, 0, hub.Z() + out.Z() * r);
        const Vector3 pos(at.X(), GLandscape->SurfaceYAboveWater(at.X(), at.Z()) + 0.6f, at.Z());
        dust->SetColor(GroundDustColor(pos) * 1.1f); // (the ground's own dust)
        dust->SetSize(2.0f + 2.5f * GRandGen.RandomValue());
        dust->SetAlpha(0.14f + 0.12f * strength);
        const Vector3 v = out * (6.0f + 6.0f * GRandGen.RandomValue()) * lift + VUp * (0.4f + 1.2f * GRandGen.RandomValue());
        GLOB_WORLD->AddCloudlet(dust->Drop(pos, v));
    }
}

void Helicopter::SimulateTrails(float deltaT, SimulationImportance prec)
{
    using namespace EffectTuning;
    if (!EnableVisualEffects(prec) || IsDammageDestroyed())
    {
        return;
    }
    if (!_trailsReady)
    {
        _trailsReady = true;
        for (SmokeSource* smoke : {&_leakSmoke, &_damageSmoke})
        {
            smoke->SetShape(GScene->Preloaded(CloudletBasic));
            smoke->SetInterval(0.06f);
            smoke->SetClimbRate(0.2f, -0.5f, 2.0f);
            smoke->SetTimes(4.0f, 2.0f);
            smoke->SetFades(1.5f, 0.2f, 3.0f);
        }
        _leakSmoke.SetColor(Color(0.85f, 0.85f, 0.85f, 0.35f));
        _leakSmoke.SetSize(0.8f, 0.3f);
        _damageSmoke.SetColor(Color(0.08f, 0.08f, 0.08f, 0.6f));
        _damageSmoke.SetSize(1.2f, 0.5f);
    }
    // a fuel leak: white
    if (GetHitCont(Type()->_hullHit) > 0.05f && _fuel > 0)
    {
        _leakSmoke.SetDensity(std::min(1.0f, GetHitCont(Type()->_hullHit) * 1.5f));
        _leakSmoke.Simulate(PositionModelToWorld(Vector3(0, 0, -GetRadius() * 0.3f)), Speed() * 0.6f, deltaT, prec);
    }
    // the player aboard: a damaged main rotor (out of balance), tail rotor or
    // engine shakes the airframe while it turns, the worse the harder
    if (GWorld->CameraOn() == this && _rotorSpeed > 0.2f && !_isDead)
    {
        // (a blade gone: violent, the more the worse; the owner 11-24)
        const float blades = BladeLoss();
        const float vibration = (0.007f * MainRotorLoss() + 0.004f * TailRotorLoss() +
                                 0.003f * GetHitCont(Type()->_engineHit) + (blades > 0 ? 0.025f + 0.035f * blades : 0.0f)) *
                                std::min(1.0f, _rotorSpeed);
        if (vibration > 0.0005f)
        {
            GWorld->HoldShake(vibration);
        }
    }
    // a part damaged past HeliSmokeFrom: black, thicker the worse
    const float worst = std::max({GetHitCont(Type()->_engineHit), MainRotorLoss(), GetHitCont(Type()->_rotorVHit),
                                  AvionicsLoss(), GetHitCont(Type()->_missiles)});
    if (worst > HeliSmokeFrom)
    {
        _damageSmoke.SetDensity((worst - HeliSmokeFrom) / (1 - HeliSmokeFrom));
        _damageSmoke.Simulate(PositionModelToWorld(Vector3(0, GetRadius() * 0.1f, -GetRadius() * 0.1f)), Speed() * 0.6f,
                              deltaT, prec);
    }
}

float Helicopter::DistantShare() const
{
    if (!GScene || !GScene->GetCamera())
    {
        return 0;
    }
    using namespace EffectTuning;
    const float d = Position().Distance(GScene->GetCamera()->Position());
    return std::clamp((d - HeliFarStart) / (HeliFarFull - HeliFarStart), 0.0f, 1.0f);
}

float Helicopter::GetEngineVol(float& freq) const
{
    freq = _rndFrequency * _rotorSpeed * (1 - _mainRotor * 0.1);
    return 1 - DistantShare();
}

float Helicopter::GetEnvironVol(float& freq) const
{
    freq = 1;
    return _speed.Size() / Type()->GetMaxSpeedMs();
}

Texture* Helicopter::GetCursorTexture(Person* person)
{
    return base::GetCursorTexture(person);
}

Texture* Helicopter::GetCursorAimTexture(Person* person)
{
    // check if target designator is active
    if (_laserTargetOn)
    {
        return GPreloadedTextures.New(CursorLocked);
    }
    return base::GetCursorAimTexture(person);
}

void Helicopter::Sound(bool inside, float deltaT)
{
    _turret.Sound(Type()->_turret, inside, deltaT, *this, Speed());
    base::Sound(inside, deltaT);
    // from afar: the sound of a distant helicopter in place of its own
    const float share = inside ? 0 : DistantShare();
    const float rotor = std::min(_rotorSpeed, 1.0f);
    const ParamEntry* config = Pars.FindEntry("CfgGRBullets");
    const ParamEntry* farEntry = config ? config->FindEntry("heliFar") : nullptr;
    if (farEntry && share > 0.01f && rotor > 0.2f && GScene && GScene->GetCamera())
    {
        using namespace EffectTuning;
        if (!_distantRotor)
        {
            _distantRotor = GSoundScene->OpenAndPlay2D(GetSoundName(RString(*farEntry)), 0, 1);
        }
        if (_distantRotor)
        {
            const float d = Position().Distance(GScene->GetCamera()->Position());
            _distantRotor->SetVolume(HeliFarVolume * share * rotor / (1 + Square(d / HeliFarFade)), 1);
        }
    }
    else
    {
        _distantRotor.Free();
    }
}

void Helicopter::UnloadSound()
{
    _distantRotor.Free();
    base::UnloadSound();
    _turret.UnloadSound();
}

bool Helicopter::HasFlares(CameraType camType) const
{
    return camType != CamInternal && camType != CamGunner;
}

Matrix4 Helicopter::InsideCamera(CameraType camType) const
{
    return base::InsideCamera(camType);
}

int Helicopter::InsideLOD(CameraType camType) const
{
    return base::InsideLOD(camType);
}

void Helicopter::InitVirtual(CameraType camType, float& heading, float& dive, float& fov) const
{
    base::InitVirtual(camType, heading, dive, fov);
    /*
        switch( camType )
        {
            case CamGunner:
                fov=0.50;
            break;
        }
    */
}

void Helicopter::LimitVirtual(CameraType camType, float& heading, float& dive, float& fov) const
{
    base::LimitVirtual(camType, heading, dive, fov);
    // (the cockpit's view held centred, on its screens and head-up display, the
    // head not swung about by the flying; looking about only with the free-look
    // key (Alt) held, back to the middle once it is let go; the owner 11-26)
    if (camType == CamInternal && !InputSubsystem::Instance().IsLookAroundEnabled())
    {
        float h, d, f;
        InitVirtual(camType, h, d, f);
        heading = h;
        dive = d;
    }
    /*
        switch( camType )
        {
            case CamGunner:
                saturate(fov,0.3,1.2);
                saturate(heading,-1.8,+1.8);
                saturate(dive,-0.7,+0.3);
            break;
        }
    */
}

Matrix4 Helicopter::ShootTransform() const
{
    return Type()->_fixedGun ? Matrix4(MIdentity) : GunTransform();
}

Matrix4 Helicopter::GunTransform() const
{
    /*
        return
        (
            Matrix4(MTranslation,Type()->_gunAxis)*
            Matrix4(MRotationY,_gunYRot)*
            Matrix4(MRotationX,-_gunXRot)*
            Matrix4(MTranslation,-Type()->_gunAxis)
        );
    */
    // animate matrix connected with selection Type()->_mainTurret._gun
    int memory = GetShape()->FindMemoryLevel();
    int sel = Type()->_turret._gun.GetSelection(memory);
    if (sel >= 0)
    {
        Matrix4 mat = MIdentity;
        AnimateMatrix(mat, memory, sel);
        return mat;
    }
    return MIdentity;
}

// Turned about the line through `at` along `along`, by `angle`: clockwise as seen from
// where `along` points to
static Matrix4 TurnedAbout(const Vector3& at, const Vector3& along, float angle)
{
    const float c = std::cos(angle), s = std::sin(angle);
    const auto turned = [&](const Vector3& v)
    { return v * c + along.CrossProduct(v) * s + along * (along.DotProduct(v) * (1 - c)); };
    Matrix3 turn;
    turn.SetDirectionAside(turned(VAside));
    turn.SetDirectionUp(turned(VUp));
    turn.SetDirection(turned(VForward));
    Matrix4 about;
    about.SetOrientation(turn);
    about.SetPosition(at - turn * at);
    return about;
}

Matrix4 Helicopter::SecondGunTransform() const
{
    const TurretType& type = Type()->_secondTurret;
    return _secondTurret.TurretTransform(type) * _secondTurret.GunTransform(type);
}

int Helicopter::CommanderGunSlot() const
{
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        if (CommandersWeapon(i))
        {
            return i;
        }
    }
    return -1;
}

bool Helicopter::CommandersWeapon(int weapon) const
{
    const RStringB& name = Type()->_secondWeapon;
    if (weapon < 0 || weapon >= NMagazineSlots() || name.GetLength() == 0)
    {
        return false;
    }
    const WeaponType* w = GetMagazineSlot(weapon)._weapon;
    return w && stricmp(w->GetName(), name) == 0;
}

// (the player at the second gun: along it; the others' eyes as they were)
Vector3 Helicopter::GetEyeDirection() const
{
    if (Type()->_secondWeapon.GetLength() > 0 && _commander && _commander == GWorld->PlayerOn())
    {
        return Transform().Rotate(SecondGunTransform().Rotate(Type()->_secondTurret._dir));
    }
    return base::GetEyeDirection();
}
Vector3 Helicopter::GetEyeDirectionWanted() const
{
    if (Type()->_secondWeapon.GetLength() > 0 && _commander && _commander == GWorld->PlayerOn())
    {
        const TurretType& type = Type()->_secondTurret;
        return Transform().Rotate(_secondTurret.GetAimWanted(type) * type._dir);
    }
    return base::GetEyeDirectionWanted();
}

bool Helicopter::IsAnimated(int level) const
{
    return true;
}
bool Helicopter::IsAnimatedShadow(int level) const
{
    // a stopped (unsimulated) vehicle cannot change pose
    return !ShadowPoseFrozen();
}

void Helicopter::AnimateMatrix(Matrix4& mat, int level, int selection) const
{
    // default proxy transform calculation
    // check which selection is the proxy in:

    _turret.AnimateMatrix(Type()->_turret, mat, this, level, selection);
    if (Type()->_secondWeapon.GetLength() > 0)
    {
        _secondTurret.AnimateMatrix(Type()->_secondTurret, mat, this, level, selection);
    }
}

Vector3 Helicopter::AnimatePoint(int level, int index) const
{
    // note: only turret/gun animation is done here
    // check which animations is this point in

    Shape* shape = _shape->Level(level);
    if (!shape)
    {
        return VZero;
    }
    shape->SaveOriginalPos();

    Vector3 pos = shape->OrigPos(index);

    _turret.AnimatePoint(Type()->_turret, pos, this, level, index);
    if (Type()->_secondWeapon.GetLength() > 0)
    {
        _secondTurret.AnimatePoint(Type()->_secondTurret, pos, this, level, index);
    }

    return pos;
}

inline float Helicopter::GetGlassBroken() const
{
    const HelicopterType* type = Type();
    float glassDammage = GetHitCont(type->_hullHit);
    saturateMax(glassDammage, GetTotalDammage());
    saturateMax(glassDammage, GetHitCont(type->_glassLHit));
    saturateMax(glassDammage, GetHitCont(type->_glassRHit));
    return glassDammage;
}

void Helicopter::DammageAnimation(int level)
{
    const HelicopterType* type = Type();
    // scan corresponding wound

    float glassDammage = GetGlassBroken();
    if (glassDammage >= 0.6)
    {
        type->_glassDammageFull.Apply(_shape, level);
    }
    else if (glassDammage >= 0.3)
    {
        type->_glassDammageHalf.Apply(_shape, level);
    }
}

void Helicopter::DammageDeanimation(int level)
{
    const HelicopterType* type = Type();
    // scan corresponding wound
    float glassDammage = GetGlassBroken();
    if (glassDammage >= 0.6)
    {
        type->_glassDammageFull.Restore(_shape, level);
    }
    else if (glassDammage >= 0.3)
    {
        type->_glassDammageHalf.Restore(_shape, level);
    }
}

void Helicopter::Animate(int level)
{
    Type()->_controls.Animate(_shape, level, _controlsShown);
    if (_rotorSpeed < 0.6)
    {
        Type()->_hRotorMove.Hide(_shape, level);
        Type()->_vRotorMove.Hide(_shape, level);
    }
    else
    {
        Type()->_hRotorStill.Hide(_shape, level);
        Type()->_vRotorStill.Hide(_shape, level);
    }
    // (its wreck's rotors thrown off: gone, still and blurred)
    for (size_t i = 0; _wreckShed && i < Type()->_wreckRotors.size(); i++)
    {
        if (_wreckShed & (1u << i))
        {
            if (!Type()->_wreckRotors[i].piece)
            {
                (Type()->_wreckRotors[i].main ? Type()->_hRotorStill : Type()->_vRotorStill).Hide(_shape, level);
                (Type()->_wreckRotors[i].main ? Type()->_hRotorMove : Type()->_vRotorMove).Hide(_shape, level);
            }
        }
    }
    if (Type()->_rotorH.GetSelection(level) >= 0)
    {
        Matrix4 rot;
        Type()->_rotorH.GetRotation(rot, _rotorPosition * Type()->_mainRotorSpeed, level);

        float diveAngle = _rotorDive + Type()->_neutralMainRotorDive;
        if (fabs(diveAngle) > 1e-3)
        {
            saturate(diveAngle, Type()->_minMainRotorDive, Type()->_maxMainRotorDive);
            Matrix4 dive(MRotationX, diveAngle);

            Matrix4 diveAxis(MTranslation, Type()->_mainRotorDiveAxis);
            Matrix4 diveAxisInv(MTranslation, -Type()->_mainRotorDiveAxis);

            Matrix4 comb = diveAxis * dive * diveAxisInv * rot;

            Type()->_rotorH.Transform(_shape, comb, level);
        }
        else
        {
            Type()->_rotorH.Transform(_shape, rot, level);
        }
    }

    if (Type()->_rotorV.GetSelection(level) >= 0)
    {
        Matrix4 rot;
        Type()->_rotorV.GetRotation(rot, _rotorPosition * Type()->_backRotorSpeed, level);

        float diveAngle = _rotorDive + Type()->_neutralBackRotorDive;

        if (fabs(diveAngle) > 1e-3)
        {
            saturate(diveAngle, Type()->_minBackRotorDive, Type()->_maxBackRotorDive);
            Matrix4 dive(MRotationX, diveAngle);

            Matrix4 diveAxis(MTranslation, Type()->_backRotorDiveAxis);
            Matrix4 diveAxisInv(MTranslation, -Type()->_backRotorDiveAxis);

            Matrix4 comb = diveAxis * dive * diveAxisInv * rot;

            Type()->_rotorV.Transform(_shape, comb, level);
        }
        else
        {
            Type()->_rotorV.Transform(_shape, rot, level);
        }
    }

    // indicators
    float value = fastFmod(Position().Y(), 304);
    Type()->_altRadarIndicator.SetValue(_shape, level, value);
    Type()->_altRadarIndicator2.SetValue(_shape, level, value);
    value = Position().Y() - GLandscape->SurfaceYAboveWater(Position().X(), Position().Z());
    Type()->_altBaroIndicator.SetValue(_shape, level, value);
    Type()->_altBaroIndicator2.SetValue(_shape, level, value);
    value = fabs(ModelSpeed()[2]);
    Type()->_speedIndicator.SetValue(_shape, level, value);
    Type()->_speedIndicator2.SetValue(_shape, level, value);
    value = _speed.Y();
    Type()->_vertSpeedIndicator.SetValue(_shape, level, value);
    Type()->_vertSpeedIndicator2.SetValue(_shape, level, value);
    float rpm = _rotorSpeed * (1 - _mainRotor * 0.1);
    value = 10.0 * rpm;
    Type()->_rpmIndicator.SetValue(_shape, level, value);
    Type()->_rpmIndicator2.SetValue(_shape, level, value);
    value = atan2(Direction().X(), Direction().Z());
    Type()->_compass.SetValue(_shape, level, value);
    Type()->_compass2.SetValue(_shape, level, value);
    Type()->_watch.SetTime(_shape, level, Glob.clock);
    Type()->_watch2.SetTime(_shape, level, Glob.clock);

    // vario
    {
        Vector3Val dir = Type()->_varioDirection[level];
        Matrix3 rot(MDirection, dir, VUp);
        Matrix3 invRot(MInverseRotation, rot);

        Vector3 up = InvTransform().DirectionUp();
        up[2] = -up[2];

        up = invRot * up;
        Matrix3 orient(MUpAndDirection, up, VForward);
        orient = rot * orient;

        Matrix4 trans;
        trans.SetPosition(VZero);
        trans.SetOrientation(orient);
        Type()->_vario.Apply(_shape, trans, level);
    }

    // vario2
    {
        Vector3Val dir = Type()->_vario2Direction[level];
        Matrix3 rot(MDirection, dir, VUp);
        Matrix3 invRot(MInverseRotation, rot);

        Vector3 up = InvTransform().DirectionUp();
        up[2] = -up[2];

        up = invRot * up;
        Matrix3 orient(MUpAndDirection, up, VForward);
        orient = rot * orient;

        Matrix4 trans;
        trans.SetPosition(VZero);
        trans.SetOrientation(orient);
        Type()->_vario2.Apply(_shape, trans, level);
    }

    if (_mGunFireFrames > 0 || Glob.uiTime < _mGunFireTime + 0.05)
    {
        Type()->_animFire.Unhide(_shape, level);
        Type()->_animFire.SetPhase(_shape, level, _mGunFirePhase);
        _mGunFireFrames--;
    }
    else
    {
        Type()->_animFire.Hide(_shape, level);
    }

    // a door gun's belt box gone while it is changed, its rounds as the belt runs out
    {
        const HelicopterType* type = Type();
        if (type->_beltRounds.Size() > 0 || type->_ammoBox.GetSelection(level) >= 0)
        {
            const int selected = SelectedWeapon() >= 0 ? SelectedWeapon() : 0;
            const Magazine* magazine = selected < NMagazineSlots() ? GetMagazineSlot(selected)._magazine.GetRef() : nullptr;
            const bool changing = !magazine || magazine->_reloadMagazine > 0;
            const int left = magazine ? static_cast<int>(magazine->_ammo) : 0;
            if (type->_ammoBox.GetSelection(level) >= 0)
            {
                changing ? type->_ammoBox.Hide(_shape, level) : type->_ammoBox.Unhide(_shape, level);
            }
            for (int i = 0; i < type->_beltRounds.Size(); i++)
            {
                changing || left < type->_beltRoundNumber[i] ? type->_beltRounds[i].Hide(_shape, level)
                                                              : type->_beltRounds[i].Unhide(_shape, level);
            }
        }
    }
    // the AH-64D gunner's engine page: the version for its engines (both
    // running, both out, the left or the right one out), the others hidden
    {
        const HelicopterType* type = Type();
        // (tests: GPDBG_ENGPAGE=1 logs, once a level, what the page finds there)
        if (static const bool diag = getenv("GPDBG_ENGPAGE") != nullptr; diag)
        {
            static std::set<std::pair<const void*, int>> logged;
            if (logged.insert({_shape, level}).second)
            {
                const Shape* shape = _shape->Level(level);
                LOG_INFO(AI, "GPDBG engpage {} level {} (resolution {}): faces {}, page selection {}",
                         (const char*)GetDebugName(), level, _shape->Resolution(level), shape ? shape->NFaces() : -1,
                         type->_engPages[0].GetSelection(level));
            }
        }
        static const bool noHide = getenv("GPDBG_ENGPAGE_NOHIDE") != nullptr; // (tests)
        if (type->_engPages[0].GetSelection(level) >= 0 && !noHide)
        {
            const float hit = GetHitCont(type->_engineHit); // (GetHit: 0 or 1)
            int page = 0;
            if (hit >= EnginePageBoth || EngineLost())
            {
                page = 1;
            }
            else if (hit >= EnginePageFailed)
            {
                const bool left = _failedEngineBox >= 0 && _failedEngineBox < static_cast<int>(type->_engineBoxes.size())
                                      ? type->_engineBoxes[_failedEngineBox].left
                                      : true;
                page = left ? 2 : 3;
            }
            for (int i = 0; i < 4; i++)
            {
                i == page ? type->_engPages[i].Unhide(_shape, level) : type->_engPages[i].Hide(_shape, level);
            }
        }
    }
    // set gun and turret to correct position
    // calculate animation transformation
    // turret transformation
    // (a fixed gun, the Mi-24P's: its mesh stays put, the gunner's sight alone turning)
    if (!Type()->_fixedGun)
    {
        _turret.Animate(Type()->_turret, this, level);
    }
    if (Type()->_secondWeapon.GetLength() > 0)
    {
        _secondTurret.Animate(Type()->_secondTurret, this, level);
    }
    if (Type()->_clockHands[0].GetSelection(level) >= 0)
    {
        const std::array<float, 3> hands = PanelClockHands(Glob.clock.GetTimeOfDay());
        for (int i = 0; i < 3; i++)
        {
            if (Type()->_clockHands[i].GetSelection(level) >= 0)
            {
                Type()->_clockHands[i].Transform(_shape, TurnedAbout(Type()->_clockAt, Type()->_clockOut, hands[i]), level);
            }
        }
    }
    // (the barrels: about their own axis, then with their gun)
    for (int i = 0; i < 2; i++)
    {
        const int barrels = Type()->_barrels[i].GetSelection(level);
        if (barrels < 0)
        {
            continue;
        }
        const Vector3 at = Type()->_barrelAxis[i], along = i ? Type()->_secondTurret._dir : Type()->_turret._dir;
        const Matrix4 about = TurnedAbout(at, along, _barrelSpin[i].angle);
        Matrix4 gun = MIdentity;
        AnimateMatrix(gun, level, barrels);
        Type()->_barrels[i].Transform(_shape, gun * about, level);
    }

    DammageAnimation(level);

    base::Animate(level);
    // (its wreck's rotors thrown off: shrunk away, after their own turning)
    for (size_t i = 0; _wreckShed && i < Type()->_wreckRotors.size(); i++)
    {
        if (_wreckShed & (1u << i))
        {
            Type()->_wreckRotors[i].section.TransformOver(_shape, Matrix4(MScale, 0.001f), level);
        }
    }
    //	SelectTexture(level,_rotorSpeed);
    // set minmax box and sphere
    Shape* shape = GetShape()->Level(level);
    float factor = 1.1;
    Vector3 min = shape->MinOrig();
    Vector3 max = shape->MaxOrig();
    Vector3 bCenter = shape->BSphereCenterOrig();
    float bRadius = shape->BSphereRadiusOrig();
    // enlarge twice to be sure soldier will fit it
    min = bCenter + (min - bCenter) * factor;
    max = bCenter + (max - bCenter) * factor;
    bRadius *= factor;
    shape->SetMinMax(min, max, bCenter, bRadius);
}

// one of its parts broken away (a rotor, the tail, a blade, a pod): a thing
// of its own, falling away or flung, hidden here; its tail takes its tail
// rotor with it. False if it had none
std::vector<FieldRepair::Fault> Helicopter::Faults() const
{
    using namespace FieldRepair;
    std::vector<Fault> faults = base::Faults();
    auto part = [&](Part p, float hurt)
    {
        if (hurt >= Worth)
        {
            faults.push_back(FaultOf(p, hurt));
        }
    };
    const HelicopterType* type = Type();
    part(Part::Engine, GetHitCont(type->_engineHit));
    part(Part::MainRotor, GetHitCont(type->_rotorHHit));
    part(Part::TailRotor, GetHitCont(type->_rotorVHit));
    part(Part::Avionics, GetHitCont(type->_avionicsHit));
    if (GetTotalDammage() <= 0.1f)
    {
        part(Part::Hull, GetHitCont(type->_hullHit));
    }
    // (an aircraft's sights are a repair crew's work)
    for (Fault& f : faults)
    {
        f.simple = false;
    }
    return faults;
}

bool Helicopter::ShedPart(size_t i)
{
    const auto& rotors = Type()->_wreckRotors;
    Shape* first = _shape->Level(0);
    if (i >= rotors.size() || i >= 32 || !first || !GWorld || (_wreckShed & (1u << i)))
    {
        return false;
    }
    const int sel = first->FindNamedSel(rotors[i].selection);
    if (sel < 0)
    {
        return false;
    }
    if (rotors[i].piece && strstr(static_cast<const char*>(rotors[i].selection), "tail"))
    {
        for (size_t k = 0; k < rotors.size() && k < 32; k++)
        {
            if (!rotors[k].piece && !rotors[k].main)
            {
                _wreckShed |= 1u << k; // (its tail rotor: on the tail, hidden here)
            }
        }
    }
    const NamedSelection& points = first->NamedSel(sel);
    if (points.Size() == 0)
    {
        return false;
    }
    Vector3 lo = first->Pos(points[0]), hi = lo;
    for (int k = 1; k < points.Size(); k++)
    {
        const Vector3 p = first->Pos(points[k]);
        lo = Vector3(std::min(lo.X(), p.X()), std::min(lo.Y(), p.Y()), std::min(lo.Z(), p.Z()));
        hi = Vector3(std::max(hi.X(), p.X()), std::max(hi.Y(), p.Y()), std::max(hi.Z(), p.Z()));
    }
    Ref<Entity> thing = NewNonAIVehicle(RString(rotors[i].thing), RString());
    if (!thing)
    {
        return false;
    }
    _wreckShed |= 1u << i;
    thing->SetTransform(Transform() * Matrix4(MTranslation, (lo + hi) * 0.5f));
    const float side = GRandGen.RandomValue() < 0.5f ? -1.0f : 1.0f;
    if (rotors[i].piece)
    {
        // (a part broken off: falling away from where it was, not flung)
        const Vector3 out = DirectionModelToWorld((lo + hi) * 0.5f).Normalized();
        thing->SetSpeed(Speed() + out * GRandGen.Gauss(1.0f, 3.0f, 6.0f) + VUp * GRandGen.Gauss(0.0f, 1.5f, 4.0f));
    }
    else
    {
        thing->SetSpeed(Speed() + VUp * GRandGen.Gauss(5.0f, 9.0f, 14.0f) + DirectionAside() * (side * GRandGen.Gauss(3.0f, 6.0f, 9.0f)) +
                        Vector3(GRandGen.RandomValue() * 4 - 2, 0, GRandGen.RandomValue() * 4 - 2));
    }
    if (Thing* part = dyn_cast<Thing>(thing.GetRef()))
    {
        part->IgnoreObjectsFor(0.8f);
    }
    if (Vehicle* body = dyn_cast<Vehicle>(thing.GetRef()))
    {
        const Vector3 axis = rotors[i].main ? DirectionUp() : DirectionAside();
        body->SetAngMomentum(MomentumFor(*body, axis * 4 + Vector3(GRandGen.RandomValue() - 0.5f, GRandGen.RandomValue() - 0.5f,
                                                                GRandGen.RandomValue() - 0.5f)));
    }
    GWorld->AddAnimal(thing);
    LOG_INFO(AI, "{}: its wreck sheds {}", (const char*)GetDebugName(), (const char*)rotors[i].thing);
    if (!_isDead)
    {
        LoseStoresOf(i);
    }
    return true;
}

void Helicopter::Destroy(EntityAI* killer, float overkill, float minExp, float maxExp)
{
    // (alive till now, though its tail may have gone already: the rest still to break)
    const bool wasAlive = !_isDead;
    base::Destroy(killer, overkill, minExp, maxExp);
    Shape* first = _shape->Level(0);
    if (!wasAlive || !first || !GWorld)
    {
        return;
    }
    // its rotors thrown off (the main one most often), flying on with what
    // speed it had and spinning
    const auto& rotors = Type()->_wreckRotors;
    // (the parts the user split off: not every one each time; the likelier the
    // worse the hit that killed it, the more that part had been hurt, and the
    // harder it struck the ground, a skid most by a fall, a pod or pylon by
    // speed; a blade not when its whole rotor goes)
    const float overkillShare = std::clamp(overkill, 0.0f, 1.0f);
    const float fall = std::max(-Speed().Y(), 0.0f), fast = Speed().SizeXZ();
    bool rotorGone = false;
    auto chance = [&](const HelicopterType::WreckRotor& r)
    {
        if (!r.piece)
        {
            // (a rotor: the harder it struck, the likelier it came apart; the owner 11-22,
            // blades off on impact)
            const float impact = std::min((fall + fast) / 15.0f, 1.0f);
            return r.main ? 0.7f + 0.3f * impact : 0.5f + 0.4f * impact;
        }
        const std::string n = static_cast<const char*>(r.selection);
        float p = 0.15f + 0.25f * overkillShare;
        if (n.find("tail") != std::string::npos)
        {
            p += 0.6f * TailRotorLoss() + 0.2f * std::min(fall / 10.0f, 1.0f);
        }
        else if (n.find("rotor") != std::string::npos)
        {
            p = rotorGone ? 0.0f : p + 0.5f * MainRotorLoss() + 0.25f * std::min(fast / 25.0f, 1.0f);
        }
        else if (n.find("skid") != std::string::npos)
        {
            p += 0.6f * std::min(fall / 8.0f, 1.0f);
        }
        else // (pods, pylons, hardpoints)
        {
            p += 0.3f * std::min((fast + fall) / 25.0f, 1.0f) + 0.3f * GetHitCont(Type()->_missiles);
        }
        return std::clamp(p, 0.0f, 0.95f);
    };
    // (its tail first: broken off, it takes its tail rotor with it, the rotor
    // not thrown on its own; else the rotor may come off by itself. the owner 11-22)
    std::vector<size_t> order;
    for (size_t i = 0; i < rotors.size() && i < 32; i++)
    {
        if (rotors[i].piece && strstr(static_cast<const char*>(rotors[i].selection), "tail"))
        {
            order.insert(order.begin(), i);
        }
        else
        {
            order.push_back(i);
        }
    }
    for (const size_t i : order)
    {
        if (_wreckShed & (1u << i))
        {
            continue; // (gone with its tail)
        }
        const int sel = first->FindNamedSel(rotors[i].selection);
        if (sel < 0 || (!std::getenv("GP_TEST_WRECKALL") && GRandGen.RandomValue() > chance(rotors[i])))
        {
            continue;
        }
        rotorGone = rotorGone || (rotors[i].main && !rotors[i].piece);
        ShedPart(i);
    }
    // pieces of it (its pylons' stores, its skin) flying off
    for (int k = 0; k < 6; k++)
    {
        Matrix4 at = Transform();
        at.SetPosition(Position() + Vector3(GRandGen.RandomValue() * 4 - 2, GRandGen.RandomValue() * 2, GRandGen.RandomValue() * 4 - 2));
        CreateThingEffect(TEArmor, at,
                          Speed() + Vector3(GRandGen.RandomValue() * 16 - 8, GRandGen.RandomValue() * 10, GRandGen.RandomValue() * 16 - 8));
    }
}

void Helicopter::Deanimate(int level)
{
    for (size_t i = 0; _wreckShed && i < Type()->_wreckRotors.size(); i++)
    {
        if (_wreckShed & (1u << i))
        {
            Type()->_wreckRotors[i].section.Restore(_shape, level);
            if (!Type()->_wreckRotors[i].piece)
            {
                (Type()->_wreckRotors[i].main ? Type()->_hRotorStill : Type()->_vRotorStill).Unhide(_shape, level);
                (Type()->_wreckRotors[i].main ? Type()->_hRotorMove : Type()->_vRotorMove).Unhide(_shape, level);
            }
        }
    }
    DammageDeanimation(level);

    base::Deanimate(level);
    Type()->_controls.Restore(_shape, level);
    Type()->_rotorH.Restore(_shape, level);
    Type()->_rotorV.Restore(_shape, level);
    //	SelectTexture(level,0);
    Type()->_hRotorStill.Unhide(_shape, level);
    Type()->_hRotorMove.Unhide(_shape, level);
    Type()->_vRotorStill.Unhide(_shape, level);
    Type()->_vRotorMove.Unhide(_shape, level);

    _turret.Deanimate(Type()->_turret, _shape, level);
    if (Type()->_secondWeapon.GetLength() > 0)
    {
        _secondTurret.Deanimate(Type()->_secondTurret, _shape, level);
    }
    for (const Animation& hand : Type()->_clockHands)
    {
        if (hand.GetSelection(level) >= 0)
        {
            hand.Restore(_shape, level);
        }
    }
    for (const Animation& barrels : Type()->_barrels)
    {
        if (barrels.GetSelection(level) >= 0)
        {
            barrels.Restore(_shape, level);
        }
    }
    for (int i = 0; i < Type()->_beltRounds.Size(); i++)
    {
        Type()->_beltRounds[i].Restore(_shape, level);
    }
    Type()->_ammoBox.Restore(_shape, level);
    for (const auto& page : Type()->_engPages)
    {
        page.Restore(_shape, level);
    }
}

void Helicopter::DoTransform(TLVertexTable& dst, const Shape& src, const Matrix4& posView, int from, int to) const
{
    // perform default transform
    base::DoTransform(dst, src, posView, from, to);
}

bool Helicopter::IsPossibleToGetIn() const
{
    if (GetHit(Type()->_engineHit) >= 0.5)
    {
        return false;
    }
    return base::IsPossibleToGetIn();
}

bool Helicopter::StaysAboard() const
{
    // a parachute, the V-80 (an ejection seat): out as ever
    static const EntityType* parachute = VehicleTypes.New("ParachuteBase");
    static const EntityType* kamov = VehicleTypes.New("Kamov");
    const EntityType* type = GetType();
    if ((parachute && type->IsKindOf(parachute)) || (kamov && type->IsKindOf(kamov)))
    {
        return false;
    }
    // in the air: well above the ground, still flying (not a wreck)
    if (_crashLanded || _landContact || _objectContact || _waterContact)
    {
        return false;
    }
    const float surfaceY = GLandscape->SurfaceYAboveWater(Position().X(), Position().Z());
    const float height = Position().Y() - surfaceY;
    // a wreck falling: out high enough for a parachute (HelicopterAuto::Eject),
    // lower than that ridden down (a jump from there kills as surely)
    if (_isDead)
    {
        return height > 3 && height <= 30;
    }
    return height > 3;
}

bool Helicopter::IsAbleToMove() const
{
    // in the air, the crew flies it down whatever is wrong with it
    if (StaysAboard() && !_isDead)
    {
        return true;
    }
    if (GetHit(Type()->_engineHit) >= 0.5 || TailRotorLoss() >= 0.9f || _crashLanded)
    {
        return false;
    }
    return base::IsAbleToMove();
}

void Helicopter::Draw(int level, ClipFlags clipFlags, const FrameBase& pos)
{
    base::Draw(level, clipFlags, pos);
    // (the AH-1F's head-up display is drawn by its sight: DrawPilotSight)
    if (Type()->PilotSight() == 3 || Type()->_noHud)
    {
        return;
    }

    Vector3 origin = Type()->_hudPosition;
    Vector3 right = Type()->_hudRight;
    Vector3 down = Type()->_hudDown;

    Vector3 normal = down.CrossProduct(right).Normalized();
    origin = origin - 0.002 * normal;

    if (right.SquareSize() < Square(0.001) || down.SquareSize() < Square(0.001))
    {
        return;
    }

    pos.PositionModelToWorld(origin, origin);
    pos.DirectionModelToWorld(right, right);
    pos.DirectionModelToWorld(down, down);

    PackedColor color(Color(0, 1, 0, 0.03));
    /*
        GEngine->DrawLine3D(origin, origin + right, color, 0);
        GEngine->DrawLine3D(origin + right, origin + right + down, color, 0);
        GEngine->DrawLine3D(origin + right + down, origin + down, color, 0);
        GEngine->DrawLine3D(origin + down, origin, color, 0);
    */
    Vector3 tl = origin + 0.25 * right;
    Vector3 tr = origin + 0.75 * right;
    Vector3 br = origin + 0.75 * right + down;
    Vector3 bl = origin + 0.25 * right + down;
    GEngine->DrawLine3D(tl, tr, color, 0);
    GEngine->DrawLine3D(tr, br, color, 0);
    GEngine->DrawLine3D(br, bl, color, 0);
    GEngine->DrawLine3D(bl, tl, color, 0);

    tl = origin + 0.25 * down;
    tr = origin + 0.25 * down + right;
    br = origin + 0.75 * down + right;
    bl = origin + 0.75 * down;
    GEngine->DrawLine3D(tl, tr, color, 0);
    GEngine->DrawLine3D(tr, br, color, 0);
    GEngine->DrawLine3D(br, bl, color, 0);
    GEngine->DrawLine3D(bl, tl, color, 0);

    // texts
    static Ref<Font> font;
    if (!font)
    {
        font = GEngine->LoadFont(GetFontID("tahomaB48"));
    }

    char text[256];
    PackedColor textColor(Color(0, 1, 0, 0.5));

    Vector3 textUp = -0.4 * 0.25 * down;
    Vector3 textRight = 0.75 * textUp.Size() * right.Normalized();
    float invRSize = 1.0 / textRight.Size();

    // fuel
    Vector3 textPos = origin + 0.6 * 0.25 * down;
    float value = 100.0f * GetFuel() / Type()->GetFuelCapacity();
    snprintf(text, sizeof(text), "%.0f%%", value);
    /*
    Vector3 width = GEngine->GetText3DWidth
    (
        textRight, font, text
    );
    */
    float x2c = 0.25 * right.Size() * invRSize;
    GEngine->DrawText3D(textPos, textUp, textRight, ClipAll | (static_cast<uint32_t>(MSShining) * ClipUserStep), font,
                        textColor, 0, text, 0, 0, x2c, 1);

    Target* target = GetFireTarget();
    if (target)
    {
        // target distance
        textPos = origin + 0.75 * right + 0.6 * 0.25 * down;
        value = target->AimingPosition().Distance(Position());
        snprintf(text, sizeof(text), "%.0f", value);
        x2c = 0.25 * right.Size() * invRSize;
        GEngine->DrawText3D(textPos, textUp, textRight, ClipAll | (static_cast<uint32_t>(MSShining) * ClipUserStep),
                            font, textColor, 0, text, 0, 0, x2c, 1);
    }

    // speed
    textPos = origin + 0.75 * down;
    value = 3.6 * fabs(ModelSpeed()[2]);
    snprintf(text, sizeof(text), "%.0f", value);
    x2c = 0.25 * right.Size() * invRSize;
    GEngine->DrawText3D(textPos, textUp, textRight, ClipAll | (static_cast<uint32_t>(MSShining) * ClipUserStep), font,
                        textColor, 0, text, 0, 0, x2c, 1);

    // height
    textPos = origin + 0.75 * right + 0.75 * down;
    value = Position().Y() + GetShape()->Min().Y() - GLandscape->SurfaceYAboveWater(Position().X(), Position().Z());
    snprintf(text, sizeof(text), "%d", toInt(value));
    x2c = 0.25 * right.Size() * invRSize;
    GEngine->DrawText3D(textPos, textUp, textRight, ClipAll | (static_cast<uint32_t>(MSShining) * ClipUserStep), font,
                        textColor, 0, text, 0, 0, x2c, 1);
}

HelicopterAuto::HelicopterAuto(VehicleType* name, Person* pilot)
    : Helicopter(name, pilot), _pilotHeading(0), _pilotSpeed(VZero), _pilotHeight(2.5), _pilotHeadingSet(false),
      _pilotDiveSet(false), _hoveringAutopilot(false), _dirCompensate(0.5), _defPilotHeight(50), _forceDive(1),
      _pilotDive(0), _pilotHeightHelper(true), _pilotSpeedHelper(true), _pilotDirHelper(true), _avoidBankJitter(false),
      _state(AutopilotNear), _pressedForward(false), _pressedBack(false), _pressedUp(false), _pressedDown(false),
      _sweepDelay(Glob.time), _sweepState(SweepDisengage), _stopMode(SMNone), _stopPosition(VZero)
{
}

void HelicopterAuto::Simulate(float deltaT, SimulationImportance prec)
{
    if (!_driver && !_isDead)
    {
        StopRotor();
    }

    SimulateUnits(deltaT);

    float massCoef = GetMass() * (1.0 / 3000);
    saturate(massCoef, 1, 3);

    float dirEstT = massCoef;
    const Matrix3& orientation = Orientation();

    Vector3Val avgAngVelocity = _angVelocity;
    Matrix3Val derOrientation = avgAngVelocity.Tilda() * orientation;

    Matrix3Val estOrientation = orientation + derOrientation * dirEstT;
    Vector3Val estDirection = estOrientation.Direction().Normalized();

    float bank = estOrientation.DirectionAside().Normalized().Y();
    float dive = estDirection.Y();

    float avoidGroundMRW = _mainRotorWanted;
    bool driverAlive = (_driver && _driver->Brain() && _driver && _driver->Brain()->GetLifeState() == AIUnit::LSAlive);
    if (_pilotHeightHelper && driverAlive)
    {
        // float estY=Position.Y()+_pilotSpeed*EST_DELTA+_acceleration*EST_DELTA*EST_DELTA*0.5;
        // estimate position after
        const float estT = 2;
        const float accPredict = 0.2; // estimate acceleration only partially
        Vector3 estPos = Position() + _speed * estT + 0.5 * accPredict * estT * estT * _acceleration;
        float estSurfaceY = GLOB_LAND->SurfaceYAboveWater(estPos.X(), estPos.Z());
        float estHeight = estPos.Y() - estSurfaceY;
        float minEstHeight = estHeight;
        if (_speed.SquareSizeXZ() > Square(5))
        {
            for (int t = 1; t < 3; t++)
            {
                float estT = t * 0.8;
                Vector3 estPos = Position() + _speed * estT + 0.5 * estT * estT * _acceleration;
                float estSurfaceY = GLOB_LAND->SurfaceYAboveWater(estPos.X(), estPos.Z());
                float estHeight = estPos.Y() - estSurfaceY;
                saturateMin(minEstHeight, estHeight);
            }
        }

        float changeAY = (_pilotHeight - minEstHeight) * 0.1;
        _mainRotorWanted = changeAY + _mainRotor;
        saturate(_mainRotorWanted, -1, 1);

        const float minHeight = 25;
        if (_pilotHeight >= minHeight)
        {
            float avoidGroundCAY = (_pilotHeight - minEstHeight) * 0.1;
            avoidGroundMRW = _mainRotor + avoidGroundCAY;
        }
    }

    const Vector3 relSpeed = ModelSpeed();
    float zPilotSpeed = _pilotSpeed[2];

    float estAccT = 3.0;
    if (_avoidBankJitter)
    {
        estAccT = 1.0;
    }
    Vector3 absSpeedWanted(VMultiply, DirModelToWorld(), _pilotSpeed);
    Vector3 changeAccel = (absSpeedWanted - _speed) * (1 / estAccT) - _acceleration;
    float bankLimit = 0.5;

    if (_pilotSpeedHelper && driverAlive)
    {
        DirectionWorldToModel(changeAccel, changeAccel);

        float minDive = -1, maxDive = +1;
        if (avoidGroundMRW >= 1.0)
        {
            float avoidW = floatMin(avoidGroundMRW - 1, 1);
            float speedDL = fabs(ModelSpeed()[2]) * (1.0 / 20);
            if (ModelSpeed()[2] > 5)
            {
                minDive = floatMin(+speedDL * avoidW, +0.5);
            }
            else if (ModelSpeed()[2] < -5)
            {
                maxDive = floatMax(-speedDL * avoidW, -0.5);
            }
            else
            {
                minDive = -0.2;
                maxDive = +0.2;
            }
            bankLimit = 1.0 - 0.8 * avoidW;
        }

        if (fabs(_forceDive) < 0.9)
        {
            _diveWanted = _forceDive;
        }
        else
        {
            float fastDive = fabs(zPilotSpeed) * (1.0 / 70);
            Limit(fastDive, 0.2, 0.7);
            float normalDive = (dive + changeAccel[2]) * (-0.2) * (1 - fastDive);
            _diveWanted = normalDive + zPilotSpeed * (-0.3 / 82) * fastDive;
        }
        saturate(_diveWanted, minDive, maxDive);
    }

    if (_pilotDirHelper && driverAlive)
    {
        float dirC = 1.0f;
        Vector3 direction = Direction() * (1 - dirC) + estDirection * dirC;
        float curHeading = atan2(direction[0], direction[2]);
        float changeHeading = AngleDifference(_pilotHeading, curHeading) * 8;
        Limit(changeHeading, -1, 1);
        // when slow, use back rotor
        float fastTurn = floatMax(fabs(relSpeed[2]) - 6, 0) * FAST_COEF;
        Limit(fastTurn, 0, 1);
        _backRotorWanted = -changeHeading * 2;
        saturate(_backRotorWanted, -1, +1);

        if (fabs(_forceBank) < 0.9)
        {
            _bankWanted = _forceBank;
        }
        else
        {
            float bankInTurn = fabs(zPilotSpeed) * FAST_COEF;
            saturateMin(bankInTurn, 1);

            float turnByBank = (fabs(relSpeed[2]) + fabs(_pilotSpeed[2]) - 4) * 0.05;
            saturate(turnByBank, 0, 1);
            saturateMax(turnByBank, bankInTurn);

            // when moving fast, turn by banking
            // float bankWantedFast=-changeHeading*2*turnByBank;
            // float bankWantedFast=-changeHeading*0.5f*turnByBank;
            float bankWantedFast = -changeHeading * turnByBank;

            if (_avoidBankJitter)
            {
                float thold = 0.1;
                if (fabs(bankWantedFast) < thold)
                {
                    bankWantedFast = 0;
                }
            }

            _bankWanted = bankWantedFast;
            if (_pilotSpeedHelper)
            {
                float bankWantedSlow = bank + changeAccel[0] * (-1.0 / 20);
                if (fabs(changeAccel[0]) < 1 && fabs(_pilotSpeed[0]) < 1)
                {
                    saturate(bankWantedSlow, -0.1, +0.1);
                }
                bankWantedSlow *= 1 - turnByBank;

                _bankWanted += bankWantedSlow;
            }

            saturate(_bankWanted, -0.5, 0.5);
        }
    }

    if (_pilotSpeedHelper && driverAlive)
    {
        // bank is limited
        // if( fabs(_diveWanted)>0.3 )
        // if diving, limit bank
        saturate(_diveWanted, -0.7, 0.6);
        float diveLimitBank = 0.5 - floatMax(fabs(_diveWanted), fabs(dive));
        saturate(diveLimitBank, 0.1, 0.8);
        saturateMin(bankLimit, diveLimitBank);

        saturate(_bankWanted, -bankLimit, +bankLimit);
    }

    if (!_driver || _driver->IsDammageDestroyed())
    {
        if (!_landContact)
        {
            _cyclicAsideWanted = -0.1;
            _cyclicForwardWanted = 0.1;
            _backRotorWanted = -0.1;
            _mainRotorWanted = 0.1;
        }
        else
        {
            _cyclicAsideWanted = 0;
            _cyclicForwardWanted = 0;
            _backRotorWanted = 0;
            _mainRotorWanted = 0;
        }
    }
    else
    {
        if (_rotorSpeed >= 0.3)
        {
            if (!_landContact)
            {
                _cyclicAsideWanted = +(_bankWanted - bank) * 1.0f;

                float minRotorDive = floatMin(Type()->_minMainRotorDive, Type()->_minBackRotorDive);
                float maxRotorDive = floatMax(Type()->_maxMainRotorDive, Type()->_maxBackRotorDive);

                float diveByRotor = _diveWanted;
                saturate(diveByRotor, minRotorDive, maxRotorDive);
                _rotorDiveWanted = -diveByRotor;

                float adjustedDive = _diveWanted - diveByRotor;
                _cyclicForwardWanted = -(adjustedDive - dive) * 16.0f;
                Limit(_cyclicForwardWanted, -1, +1);
            }
            else
            {
                _cyclicAsideWanted = 0;
                _cyclicForwardWanted = 0;
                _backRotorWanted = 0;
                _rotorDiveWanted = 0;
            }
        }
        else
        {
            // no controls available - no engine power
            _cyclicAsideWanted = 0;
            _cyclicForwardWanted = 0;
            _backRotorWanted = 0;
            _mainRotorWanted = 0.3;
            _rotorDiveWanted = 0;
        }

        if (_angVelocity.SquareSize() >= 10 * 10)
        { // if we are rotating fast, leave all controls in neutral position
            _cyclicAsideWanted = 0;
            _cyclicForwardWanted = 0;
            _backRotorWanted = 0;
            _mainRotorWanted = 0.3;
            _rotorDiveWanted = 0;
        }
    }

    MoveWeapons(deltaT);
    base::Simulate(deltaT, prec);
}

// The cockpit's screens: dark with the engine off; on once the rotor has been
// over half its speed with the engine running for ScreensWarmUp seconds
bool Helicopter::ScreensPowered() const
{
    const float now = Glob.time.toFloat();
    if (std::getenv("GPDBG_SCREENS"))
    {
        LOG_INFO(AI, "GPDBG screens engine {} rotor {:.2f} since {:.1f}", EngineIsOn(), _rotorSpeed, _screensOnAt);
    }
    if (!EngineIsOn() || _rotorSpeed < 0.5f || _isDead)
    {
        _screensOnAt = -1;
        return false;
    }
    if (_screensOnAt < 0 || now < _screensOnAt)
    {
        _screensOnAt = now;
    }
    return now - _screensOnAt > EffectTuning::ScreensWarmUp;
}

} // namespace Poseidon

namespace Poseidon
{
// A damaged engine burning (its hit box, the user's Engine_L or Engine_R,
// memory "gpc_engine..."): tongues of the upright flame sheet standing at its
// outer side, leaning down and out from it, as the cook-off's jets stand
// (never thinned or enlarged, no speed of their own but the aircraft's); one
// engine, the nearer the hits, till the aircraft is wrecked a while
void Helicopter::SimulateEngineFire(float deltaT)
{
    const HelicopterType* type = Type();
    // (the engine out, hit hard: one of the two, the same the fire burns at and
    // the gunner's engine page shows; mended, none)
    const int boxes = static_cast<int>(type->_engineBoxes.size());
    if (boxes > 0 && GetHitCont(type->_engineHit) >= EnginePageFailed && (_failedEngineBox < 0 || _failedEngineBox >= boxes))
    {
        _failedEngineBox = toIntFloor(GRandGen.RandomValue() * boxes) % boxes;
    }
    else if (GetHitCont(type->_engineHit) < EnginePageFailed && !_engineFireStarted)
    {
        _failedEngineBox = -1;
    }
    if (type->_engineBoxes.empty() || (GetHit(type->_engineHit) < 0.6f && !_engineFireStarted))
    {
        _engineFireBox = -1;
        return;
    }
    if (_engineFireBox < 0 || _engineFireBox >= static_cast<int>(type->_engineBoxes.size()))
    {
        _engineFireBox = _failedEngineBox >= 0 ? _failedEngineBox
                                               : toIntFloor(GRandGen.RandomValue() * boxes) % boxes;
    }
    static CloudletSource* jets = nullptr;
    if (!jets)
    {
        jets = new CloudletSource(GLOB_SCENE->Preloaded(CloudletFire)); // (never freed, as the others)
        jets->ResetTemperatureTable();
        jets->SetColor(EffectTuning::EmberColor);
        jets->SetAlpha(EffectTuning::EmberAlpha);
        jets->SetTimes(0.25f, 0.25f);
        jets->SetFades(0.03f, 0.03f, 0.15f);
        jets->SetClimbRate(0.0f, 0.0f, 0.0f);
    }
    const auto& box = type->_engineBoxes[_engineFireBox];
    const float side = (box.min.X() + box.max.X()) * 0.5f >= 0 ? 1.0f : -1.0f;
    for (_engineFireNext -= deltaT; _engineFireNext <= 0; _engineFireNext += 0.04f)
    {
        // (along the box's outer top edge, at random)
        const float t = GRandGen.RandomValue();
        const Vector3 base(side > 0 ? box.max.X() : box.min.X(), box.min.Y() + (box.max.Y() - box.min.Y()) * 0.6f,
                           box.min.Z() + (box.max.Z() - box.min.Z()) * (0.2f + 0.6f * t));
        const Vector3 lean = DirectionModelToWorld(Vector3(side * 0.6f, -0.75f, -0.25f)).Normalized();
        const float s = 0.9f * (0.85f + 0.3f * GRandGen.RandomValue());
        jets->SetSize(s);
        Cloudlet* flame = jets->Drop(PositionModelToWorld(base) + lean * s, Speed());
        flame->SetSideSpeed(0, 0, 0, 0);
        flame->SetClimbRate(0, 0, 0);
        flame->SetSpeed(Speed());
        flame->SetExact(true);
        flame->SetLean(lean);
        GLOB_WORLD->AddCloudlet(flame);
    }
}
} // namespace Poseidon

namespace Poseidon
{
// (the zoom keys setting the cockpit view's field, kept when let go; the owner 11-26)
bool Helicopter::IsContinuous(CameraType camType) const
{
    return camType == CamInternal || camType == CamGunner;
}
} // namespace Poseidon

namespace Poseidon
{
bool Helicopter::LaserDesignating(Vector3& from, Vector3& to) const
{
    static const EntityType* ah64 = (Pars >> "CfgVehicles").FindEntry("AH64") ? VehicleTypes.New("AH64") : nullptr;
    if (!ah64 || !GetType()->IsKindOf(ah64) || GetType()->HasRadar() || IsDammageDestroyed())
    {
        return false;
    }
    bool on = false;
    // (a Hellfire of its own on its way to what it designates)
    if (const Missile* missile = dyn_cast<const Missile>(_lastShot.GetLink());
        missile && missile->Target() && missile->Type() && (missile->Type()->laserLock || missile->Type()->irLock))
    {
        to = missile->Target()->AimingPosition();
        on = true;
    }
    // (its gunner holding a point, the Hellfires selected)
    else if (_sightTrack && SelectedWeapon() >= 0 && SelectedWeapon() < NMagazineSlots())
    {
        const WeaponModeType* mode = GetWeaponMode(SelectedWeapon());
        if (mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotMissile && (mode->_ammo->laserLock || mode->_ammo->irLock))
        {
            to = _sightTarget ? _sightTarget->AimingPosition() : _sightTrackPoint;
            on = true;
        }
    }
    if (!on)
    {
        return false;
    }
    from = Position();
    if (Shape* memory = _shape->MemoryLevel(); memory && Type()->GunnerOpticsPos() >= 0)
    {
        from = PositionModelToWorld(memory->Pos(memory->NamedSel(Type()->GunnerOpticsPos())[0]));
    }
    return from.Distance2(to) > 1;
}
} // namespace Poseidon
