#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Core/Application.hpp>

#include <Poseidon/World/Entities/Vehicles/Ground/Tank.hpp>
#include <Poseidon/AI/AI.hpp>

#include <Poseidon/World/Entities/Weapons/Shots.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/Dev/Diag/DiagModes.hpp>

#include <Random/randomGen.hpp>

#include <Poseidon/IO/ParamFile/ParamFile.hpp>

#include <Poseidon/Network/Network.hpp>
#include <Poseidon/Game/OperMap.hpp>

#include <Poseidon/Graphics/Rendering/Draw/SpecLods.hpp>
#include <cmath>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Containers/Array.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Math/MathOpt.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>

#define ARROWS 0

namespace Poseidon
{
TankType::TankType(const ParamEntry* param) : base(param)
{
    _scopeLevel = 1;

    // no dropdown for a cockpit
    _gunnerPilotPos = VZero;
}

void TankType::Load(const ParamEntry& par)
{
    base::Load(par);

    _mainTurret.Load(par >> "Turret");
    // (its gun's elevation raised for aircraft, turretMaxElev (degrees): the
    // static M2s' and the M113's 20 kept them off helicopters; Yev 11-26)
    if (const ParamEntry* elev = par.FindEntry("turretMaxElev"))
    {
        _mainTurret._maxElev = std::max(_mainTurret._maxElev, static_cast<float>(*elev) * (H_PI / 180)); // (never lowered: the mortars')
    }
    _comTurret.Load(par >> "ComTurret");
    if (const ParamEntry* era = par.FindEntry("reactiveArmour"); era && era->GetSize() >= 3)
    {
        const int turret = (*era)[0], glacis = (*era)[1], skirts = (*era)[2];
        _eraBlocks[0] = _eraBlocks[1] = turret;
        _eraBlocks[2] = glacis;
        _eraBlocks[3] = _eraBlocks[4] = skirts;
        _eraFactor = par.FindEntry("reactiveArmourFactor") ? static_cast<float>(par >> "reactiveArmourFactor") : 0.4f;
        if (const ParamEntry* coverage = par.FindEntry("reactiveArmourCoverage"))
        {
            _eraCoverage = *coverage;
        }
    }
    _hasCitv = par.FindEntry("CitvTurret") != nullptr;
    if (_hasCitv)
    {
        _citvTurret.Load(par >> "CitvTurret");
    }
    if (const ParamEntry* weapon = par.FindEntry("commanderWeapon"))
    {
        _commanderWeapon = *weapon;
    }
    if (const ParamEntry* entry = par.FindEntry("stabilization"))
    {
        _stabilization = *entry;
    }
    if (const ParamEntry* entry = par.FindEntry("commanderOverride"))
    {
        _commanderOverride = static_cast<int>(*entry);
    }
}

void TankType::InitShape()
{
    _scopeLevel = 2;
    base::InitShape();

    const ParamEntry& par = *_par;

    // turret animations
    _mainTurret.InitShape(par >> "Turret", _shape);
    _comTurret.InitShape(par >> "ComTurret", _shape);
    if (_hasCitv)
    {
        _citvTurret.InitShape(par >> "CitvTurret", _shape);
    }

    _comTurretOnMainTurret = true;
    {
        // check if commander turret is part of main turret
        // check in memory
        int level = _shape->FindMemoryLevel();
        Shape* shape = _shape->MemoryLevel();

        int mainBody = _mainTurret.GetBodySelection(level);
        int comBody = _comTurret.GetBodySelection(level);
        if (mainBody >= 0 && comBody >= 0)
        {
            const NamedSelection& mBody = shape->NamedSel(mainBody);
            const NamedSelection& cBody = shape->NamedSel(comBody);
            if (!mBody.IsSubset(cBody))
            {
                _comTurretOnMainTurret = false;
            }
        }
    }

    _radarIndicator.Init(_shape, par >> "IndicatorRadar");
    _turretIndicator.Init(_shape, par >> "IndicatorTurret");
    _watch.Init(_shape, par >> "IndicatorWatch");

    // track animations
    _leftOffset.Init(_shape, "PasOffsetP");
    _rightOffset.Init(_shape, "PasOffsetL");

    _hatchDriver.Init(_shape, par >> "HatchDriver");
    _hatchCommander.Init(_shape, par >> "HatchCommander");
    // the cupola turned round with the commander out at its NSV (cupola_out),
    // its hatch on its own axis
    _hatchCommanderOut.Init(_shape, "poklop_commander_out", "osa_poklop_commander_out",
                            float((par >> "HatchCommander") >> "angle"));
    _cupolaIn.Init(_shape, "cupola_in", nullptr);
    _cupolaOut.Init(_shape, "cupola_out", nullptr);
    _hatchGunner.Init(_shape, par >> "HatchGunner");

    _animFire.Init(_shape, "zasleh", nullptr);

    // a belt's rounds, in their order from the feed, and its box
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
    // a launcher loaded round by round (the TOW): its clamp, its round (its
    // length the longest side of its box, in the first LOD), its spent case
    _loadLockOpen.Init(_shape, "lock_open", nullptr);
    _loadLockClosed.Init(_shape, "lock_closed", nullptr);
    _loadRound.Init(_shape, "load_round", nullptr);
    _loadFired.Init(_shape, "fired_round", nullptr);
    _loadRoundClosed.Init(_shape, "load_round_closed", nullptr);
    _loadCasingSide = par.FindEntry("loadCasingSide") ? static_cast<int>(par >> "loadCasingSide") : 0;
    _loadRoundLength = 0;
    if (_shape->NLevels() > 0 && _loadRound.GetSelection(0) >= 0)
    {
        const Shape* first = _shape->Level(0);
        const NamedSelection& sel = first->NamedSel(_loadRound.GetSelection(0));
        Vector3 lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
        for (int i = 0; i < sel.Size(); i++)
        {
            const Vector3 p = first->Pos(sel[i]);
            lo = Vector3(std::min(lo.X(), p.X()), std::min(lo.Y(), p.Y()), std::min(lo.Z(), p.Z()));
            hi = Vector3(std::max(hi.X(), p.X()), std::max(hi.Y(), p.Y()), std::max(hi.Z(), p.Z()));
        }
        if (sel.Size() > 0)
        {
            _loadRoundLength = std::max(hi.X() - lo.X(), std::max(hi.Y() - lo.Y(), hi.Z() - lo.Z()));
            _loadRoundCentre = (lo + hi) * 0.5f;
        }
    }
    _highAngle = par.FindEntry("highAngle") && static_cast<bool>(par >> "highAngle");
    _charges.Clear();
    if (const ParamEntry* charges = par.FindEntry("mortarCharges"))
    {
        for (int i = 0; i < charges->GetSize(); i++)
        {
            _charges.Add(static_cast<float>((*charges)[i]));
        }
    }
    _dropFireDelay = par.FindEntry("dropFireDelay") ? (float)(par >> "dropFireDelay") : 0.0f;
    _dropRounds.Clear();
    _dropMagazines.Clear();
    _dropRoundLength = 0;
    if (const ParamEntry* drops = par.FindEntry("dropRounds"))
    {
        for (int i = 0; i + 1 < drops->GetSize(); i += 2)
        {
            AnimationSection round;
            round.Init(_shape, RStringB((*drops)[i + 1]), nullptr);
            _dropRounds.Add(round);
            _dropMagazines.Add(RStringB((*drops)[i]));
            if (_dropRoundLength <= 0 && _shape->NLevels() > 0 && round.GetSelection(0) >= 0)
            {
                const Shape* first = _shape->Level(0);
                const NamedSelection& sel = first->NamedSel(round.GetSelection(0));
                Vector3 lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
                for (int k = 0; k < sel.Size(); k++)
                {
                    const Vector3 p = first->Pos(sel[k]);
                    lo = Vector3(std::min(lo.X(), p.X()), std::min(lo.Y(), p.Y()), std::min(lo.Z(), p.Z()));
                    hi = Vector3(std::max(hi.X(), p.X()), std::max(hi.Y(), p.Y()), std::max(hi.Z(), p.Z()));
                }
                if (sel.Size() > 0)
                {
                    _dropRoundLength = std::max(hi.X() - lo.X(), std::max(hi.Y() - lo.Y(), hi.Z() - lo.Z()));
                }
            }
        }
    }
    if (const ParamEntry* casing = par.FindEntry("loadCasing"))
    {
        _loadCasing = *casing;
    }

    // the commander's machine gun's muzzle and bore; the infrared searchlights
    if (_shape->MemoryPointExists("usti nsv") && _shape->MemoryPointExists("konec nsv"))
    {
        const Vector3 beg = _shape->MemoryPoint("usti nsv"), end = _shape->MemoryPoint("konec nsv");
        _comGunPos = beg;
        _comGunDir = (beg - end).Normalized();
    }
    _nsvIn.Init(_shape, "nsv_in", nullptr);
    _nsvOut.Init(_shape, "nsv_out", nullptr);
    _irCommander = _shape->MemoryPointExists("ir commander");
    _irGunner = _shape->MemoryPointExists("ir gunner");
    _irCommanderPos = _irCommander ? _shape->MemoryPoint("ir commander") : VZero;
    _irGunnerPos = _irGunner ? _shape->MemoryPoint("ir gunner") : VZero;

    if (const ParamEntry* d = par.FindEntry("commanderBarrelRecoil"))
    {
        _comBarrel.Init(_shape, "barrel", nullptr);
        _comBarrelDistance = *d;
        if (const ParamEntry* t = par.FindEntry("commanderBarrelRecoilTime"))
        {
            _comBarrelTime = std::max(0.01f, static_cast<float>(*t));
        }
    }
    if (const ParamEntry* sel = par.FindEntry("barrelRecoilSelection"))
    {
        const RStringB name = *sel;
        _barrelRecoil.Init(_shape, name, nullptr);
        if (const ParamEntry* d = par.FindEntry("barrelRecoil"))
        {
            _barrelRecoilDistance = *d;
        }
        if (const ParamEntry* t = par.FindEntry("barrelRecoilTime"))
        {
            _barrelRecoilTime = std::max(0.01f, static_cast<float>(*t));
        }
    }
    // (a howitzer's breech and pistons: by their selections and points, if the model has them)
    _breech.Init(_shape, "breech", nullptr);
    _hasBreech = _barrelRecoilDistance > 0 && _shape->MemoryLevel() && _breech.GetSelection(0) >= 0;
    if (const ParamEntry* h = par.FindEntry("breechHold"))
    {
        _breechHold = std::max(0.0f, static_cast<float>(*h));
    }
    if (const ParamEntry* r = par.FindEntry("breechReturn"))
    {
        _breechReturn = std::max(0.05f, static_cast<float>(*r));
    }
    _pistonInner.Init(_shape, "piston_inner", nullptr);
    _pistonOuter.Init(_shape, "piston_outer", nullptr);
    _hasPistons = _shape->MemoryPointExists("piston_inner_axis") && _shape->MemoryPointExists("piston_outer_axis") &&
                  _pistonInner.GetSelection(0) >= 0 && _pistonOuter.GetSelection(0) >= 0;
    if (_hasPistons)
    {
        _pistonInnerAxis = _shape->MemoryPoint("piston_inner_axis");
        _pistonOuterAxis = _shape->MemoryPoint("piston_outer_axis");
    }

    // weapon directions and positions
    Point3 beg, end;
    beg = _shape->MemoryPoint("spice rakety", "usti hlavne");
    end = _shape->MemoryPoint("konec rakety", "konec hlavne");
    _missilePos = (beg + end) * 0.5f;
    _missileDir = (beg - end);
    _missileDir.Normalize();
    // (a launcher of its own, its stations: _launcher)
    _hasLauncher = false;
    _missileStations.Clear();
    if (Shape* mem = _shape->MemoryLevel(); mem && mem->PointIndex("osa launcher") >= 0)
    {
        _hasLauncher = true;
        _launcher.Init(_shape, "launcher", nullptr);
        _launcherAxis = _shape->MemoryPoint("osa launcher");
        for (int i = 1; i <= 16; i++)
        {
            const std::string name = "stinger" + std::to_string(i);
            if (mem->PointIndex(name.c_str()) < 0)
            {
                break;
            }
            _missileStations.Add(_shape->MemoryPoint(name.c_str()));
        }
        if (const ParamEntry* stowed = par.FindEntry("launcherStowed"))
        {
            _launcherStowed = static_cast<float>(*stowed) * (H_PI / 180);
        }
    }

    // its components: the memory LOD's boxes "gpc_<name>" (Tank::ComponentHit),
    // its reactive armour's blocks "gpe_<name>"
    _components.clear();
    _era.clear();
    _compositeLeak = par.FindEntry("compositeLeak") ? static_cast<float>(par >> "compositeLeak") : 0.0f;
    _carouselToss = par.FindEntry("carouselToss") ? static_cast<float>(par >> "carouselToss") : 0.0f;
    _readyRack = par.FindEntry("readyRack") ? static_cast<int>(par >> "readyRack") : 0;
    _spareRack = par.FindEntry("spareRack") ? static_cast<int>(par >> "spareRack") : 0;
    _rackRefill = par.FindEntry("rackRefill") ? static_cast<float>(par >> "rackRefill") : 180.0f;
    _fuelToss = par.FindEntry("fuelToss") && static_cast<int>(par >> "fuelToss") != 0;
    _blowoutPanels = !par.FindEntry("blowoutPanels") || static_cast<int>(par >> "blowoutPanels") != 0;
    if (Shape* mem = _shape->MemoryLevel())
    {
        static const std::pair<const char*, ComponentKind> kinds[] = {
            {"engine", ComponentKind::Engine},
            {"transmission", ComponentKind::Transmission},
            {"ammo_carousel", ComponentKind::Carousel},
            {"ammo_internal", ComponentKind::AmmoInternal},
            {"fuel_internal", ComponentKind::FuelInternal},
            {"fuel_external", ComponentKind::FuelExternal},
            {"turret_ring", ComponentKind::TurretRing},
            {"gun_mantle", ComponentKind::GunMantle},
            {"composite", ComponentKind::Composite},
            {"sight_gunner", ComponentKind::SightGunner},
            {"sight_commander", ComponentKind::SightCommander},
            {"track_l", ComponentKind::TrackL},
            {"track_r", ComponentKind::TrackR},
            {"crew_driver", ComponentKind::CrewDriver},
            {"crew_gunner", ComponentKind::CrewGunner},
            {"crew_commander", ComponentKind::CrewCommander},
            // (the M1's names)
            {"hull_composite", ComponentKind::Composite},
            {"cheek_composite", ComponentKind::Composite},
            {"gunmantlet", ComponentKind::GunMantle},
            {"bustle_ready", ComponentKind::ReadyRack},
            {"bustle_spare", ComponentKind::SpareRack},
            {"crew_loader", ComponentKind::CrewLoader},
            {"skirt", ComponentKind::Skirt},
            {"sight_citv", ComponentKind::SightCitv},
            // (the Luna IR searchlight)
            {"luna_ir_light", ComponentKind::IrLight}};
        int soakGlacis = 2, soakTurret = 3;
        if (const ParamEntry* soak = par.FindEntry("compositeHits"); soak && soak->IsArray() && soak->GetSize() >= 2)
        {
            soakGlacis = (*soak)[0];
            soakTurret = (*soak)[1];
        }
        const int turretSel = mem->FindNamedSel("otocvez");
        for (int s = 0; s < mem->NNamedSel(); s++)
        {
            const NamedSelection& sel = mem->NamedSel(s);
            RString lower = sel.Name();
            lower.Lower();
            const char* name = lower;
            if (strncmp(name, "gpe_", 4) == 0 && sel.Size() > 0)
            {
                EraBlock block;
                block.name = sel.Name();
                block.min = block.max = mem->Pos(sel[0]);
                for (int k = 1; k < sel.Size(); k++)
                {
                    const Vector3 p = mem->Pos(sel[k]);
                    block.min = Vector3(floatMin(block.min.X(), p.X()), floatMin(block.min.Y(), p.Y()), floatMin(block.min.Z(), p.Z()));
                    block.max = Vector3(floatMax(block.max.X(), p.X()), floatMax(block.max.Y(), p.Y()), floatMax(block.max.Z(), p.Z()));
                }
                block.turret = turretSel >= 0 && mem->NamedSel(turretSel).IsSelected(sel[0]);
                _era.push_back(block);
                _era.back().section.Init(_shape, sel.Name(), nullptr);
                continue;
            }
            if (strncmp(name, "gpc_", 4) != 0 || sel.Size() == 0)
            {
                continue;
            }
            name += 4;
            const auto* kind = std::find_if(std::begin(kinds), std::end(kinds), [&](const auto& k)
                                            { return strncmp(name, k.first, strlen(k.first)) == 0; });
            if (kind == std::end(kinds))
            {
                continue;
            }
            Component c;
            c.name = name;
            c.kind = kind->second;
            c.min = c.max = mem->Pos(sel[0]);
            for (int k = 1; k < sel.Size(); k++)
            {
                const Vector3 p = mem->Pos(sel[k]);
                c.min = Vector3(floatMin(c.min.X(), p.X()), floatMin(c.min.Y(), p.Y()), floatMin(c.min.Z(), p.Z()));
                c.max = Vector3(floatMax(c.max.X(), p.X()), floatMax(c.max.Y(), p.Y()), floatMax(c.max.Z(), p.Z()));
            }
            c.turret = turretSel >= 0 && mem->NamedSel(turretSel).IsSelected(sel[0]);
            c.soak = c.kind != ComponentKind::Composite                            ? 0
                     : strstr(name, "glacis") || strncmp(name, "hull", 4) == 0 ? soakGlacis
                                                                               : soakTurret;
            // (the hull's top over it: the first LOD's highest point within its
            // footprint, the turret's left out; none, its own top)
            c.deck = c.max.Y();
            const bool burns = c.kind == ComponentKind::Engine || c.kind == ComponentKind::FuelExternal || c.kind == ComponentKind::FuelInternal;
            if (const Shape* first = burns && _shape->NLevels() > 0 ? _shape->Level(0) : nullptr)
            {
                float top = -1e9f;
                const float mx = (c.max.X() - c.min.X()) * 0.1f, mz = (c.max.Z() - c.min.Z()) * 0.1f;
                for (int k = 0; k < first->NPos(); k++)
                {
                    const Vector3 p = first->Pos(k);
                    if (p.X() < c.min.X() + mx || p.X() > c.max.X() - mx || p.Z() < c.min.Z() + mz ||
                        p.Z() > c.max.Z() - mz || p.Y() < c.min.Y())
                    {
                        continue;
                    }
                    // (the turret's bustle over it higher: the deck within a hand's
                    // breadth or so of the box's top; the turret's selection lists
                    // hull points too)
                    if (p.Y() > c.max.Y() + 0.35f)
                    {
                        continue;
                    }
                    top = floatMax(top, p.Y());
                }
                if (top > -1e8f && top < c.max.Y() + 1.5f)
                {
                    c.deck = floatMax(c.deck, top);
                }
            }
            _components.push_back(c);
        }
    }

    _gunDir = _mainTurret._dir;
    _gunPos = _shape->MemoryPoint("kulas");
    if (_gunPos.SquareSize() < 0.1f)
    {
        _gunPos = _mainTurret._pos;
    }

    int level;
    level = _shape->FindLevel(VIEW_GUNNER);
    if (level >= 0)
    {
        Shape* cockpit = _shape->LevelOpaque(level);
        cockpit->MakeCockpit();
        if (_gunnerPilotPos.SquareSize() <= 1e-6)
        {
            _gunnerPilotPos = cockpit->NamedPosition("pilot");
        }
    }

    _cargoLightPos = VZero;
    Shape* memory = _shape->MemoryLevel();
    if (memory)
    {
        _cargoLightPos = memory->NamedPosition("cargo light");
    }

    DEF_HIT_CFG(_shape, _hullHit, par >> "HitHull", GetArmor());
    DEF_HIT_CFG(_shape, _turretHit, par >> "HitTurret", GetArmor());
    DEF_HIT_CFG(_shape, _gunHit, par >> "HitGun", GetArmor());

    DEF_HIT_CFG(_shape, _trackLHit, par >> "HitLTrack", GetArmor());
    DEF_HIT_CFG(_shape, _trackRHit, par >> "HitRTrack", GetArmor());

    // scan wheels - load from cfg
    const ParamEntry& wheels = par >> "Wheels";
    const ParamEntry& rotLWheels = wheels >> "rotL";
    const ParamEntry& rotRWheels = wheels >> "rotR";
    const ParamEntry& upDownRWheels = wheels >> "upDownR";
    const ParamEntry& upDownLWheels = wheels >> "upDownL";

    _wheelsRotL.Clear();
    _wheelsRotR.Clear();
    _wheelsUpDownL.Clear();
    _wheelsUpDownR.Clear();
    _tracksUpDownL.Clear();
    _tracksUpDownR.Clear();

    _wheelsRotL.Realloc(rotLWheels.GetSize());
    for (int i = 0; i < rotLWheels.GetSize(); i++)
    {
        RStringB wheel = rotLWheels[i];
        AnimationWithCenter& anim = _wheelsRotL.Append();
        anim.Init(_shape, wheel, nullptr, nullptr);
        // check if Animation is non-empty in some LOD
        if (anim.IsEmpty())
        {
            _wheelsRotL.Delete(_wheelsRotL.Size() - 1);
        }
    }
    _wheelsRotR.Compact();

    _wheelsRotR.Realloc(rotRWheels.GetSize());
    for (int i = 0; i < rotRWheels.GetSize(); i++)
    {
        RStringB wheel = rotRWheels[i];
        AnimationWithCenter& anim = _wheelsRotR.Append();
        anim.Init(_shape, wheel, nullptr, nullptr);
        // check if Animation is non-empty in some LOD
        if (anim.IsEmpty())
        {
            _wheelsRotR.Delete(_wheelsRotR.Size() - 1);
        }
    }
    _wheelsRotL.Compact();

    _wheelsUpDownL.Realloc(upDownLWheels.GetSize() / 2);
    _tracksUpDownL.Realloc(upDownLWheels.GetSize() / 2);
    for (int i = 0; i < upDownLWheels.GetSize() - 1; i += 2)
    {
        RStringB wheel = upDownLWheels[i];
        RStringB track = upDownLWheels[i + 1];
        AnimationWithCenter& animW = _wheelsUpDownL.Append();
        AnimationWithCenter& animT = _tracksUpDownL.Append();
        animW.Init(_shape, wheel, nullptr, nullptr);
        animT.Init(_shape, track, nullptr, nullptr);
        // check if Animation is non-empty in some LOD
        if (animW.IsEmpty() != animT.IsEmpty())
        {
            RptF("Model %s: selections not corresponding: %s<->%s", _shape->Name(), (const char*)wheel,
                 (const char*)track);
        }
        if (animW.IsEmpty())
        {
            _wheelsUpDownL.Delete(_wheelsUpDownL.Size() - 1);
        }
        if (animT.IsEmpty())
        {
            _tracksUpDownL.Delete(_tracksUpDownL.Size() - 1);
        }
    }
    _wheelsUpDownL.Compact();
    _tracksUpDownL.Compact();

    _wheelsUpDownR.Realloc(upDownRWheels.GetSize() / 2);
    _tracksUpDownR.Realloc(upDownRWheels.GetSize() / 2);
    for (int i = 0; i < upDownRWheels.GetSize() - 1; i += 2)
    {
        RStringB wheel = upDownRWheels[i];
        RStringB track = upDownRWheels[i + 1];
        AnimationWithCenter& animW = _wheelsUpDownR.Append();
        AnimationWithCenter& animT = _tracksUpDownR.Append();
        animW.Init(_shape, wheel, nullptr, nullptr);
        animT.Init(_shape, track, nullptr, nullptr);
        // check if Animation is non-empty in some LOD
        if (animW.IsEmpty() != animT.IsEmpty())
        {
            RptF("Model %s: selections not corresponding: %s<->%s", _shape->Name(), (const char*)wheel,
                 (const char*)track);
        }
        if (animW.IsEmpty())
        {
            _wheelsUpDownR.Delete(_wheelsUpDownR.Size() - 1);
        }
        if (animT.IsEmpty())
        {
            _tracksUpDownR.Delete(_tracksUpDownR.Size() - 1);
        }
    }
    _wheelsUpDownR.Compact();
    _tracksUpDownR.Compact();
}

TurretType::TurretType() = default;

void TurretType::Load(const ParamEntry& cfg)
{
    _minElev = (float)(cfg >> "minElev") * (H_PI / 180);
    _maxElev = (float)(cfg >> "maxElev") * (H_PI / 180);
    _minTurn = (float)(cfg >> "minTurn") * (H_PI / 180);
    _maxTurn = (float)(cfg >> "maxTurn") * (H_PI / 180);
    GetValue(_servoSound, cfg >> "soundServo");
}

void TurretType::InitShape(const ParamEntry& cfg, LODShape* shape)
{
    // get selection names
    RStringB gunAxis = cfg >> "gunAxis";       //"OsaHlavne";
    RStringB turretAxis = cfg >> "turretAxis"; //"OsaVeze";

    RStringB gunBeg = cfg >> "gunBeg"; // "usti hlavne"
    RStringB gunEnd = cfg >> "gunEnd"; // "konec hlavne"

    Shape* memory = shape->MemoryLevel();
    if (memory)
    {
        _yAxisIndex = memory->PointIndex(turretAxis);
        _xAxisIndex = memory->PointIndex(gunAxis);
        if (_xAxisIndex < 0)
        {
            _xAxisIndex = _yAxisIndex;
        }
    }
    else
    {
        _yAxisIndex = -1;
        _xAxisIndex = -1;
    }

    _yAxis = shape->MemoryPoint(turretAxis);
    if (shape->MemoryPointExists(gunAxis))
    {
        _xAxis = shape->MemoryPoint(gunAxis);
    }
    else
    {
        _xAxis = _yAxis;
    }

    if (shape->MemoryPointExists(gunBeg))
    {
        Vector3Val beg = shape->MemoryPoint(gunBeg);
        Vector3Val end = shape->MemoryPoint(gunEnd);
        _pos = (beg + end) * 0.5f;
        _dir = (beg - end);
        _dir.Normalize();
    }
    else
    {
        _pos = VZero;
        _dir = VForward;
    }

    _neutralXRot = atan2(_dir.Y(), _dir.SizeXZ());
    _neutralYRot = 0;
    // (a gun at rest pointing other than forward, a door gun: it turns and
    // elevates from where it points; config neutralFromGun=1)
    if (const ParamEntry* fromGun = cfg.FindEntry("neutralFromGun"); fromGun && int(*fromGun) != 0)
    {
        _neutralYRot = -atan2(_dir.X(), _dir.Z());
    }

    RString bodyName = cfg >> "body";
    RString gunName = cfg >> "gun";

    _body.Init(shape, bodyName, nullptr);
    _gun.Init(shape, gunName, nullptr);
}

Turret::Turret()
    : _yRot(0), _yRotWanted(0), _xRot(0), _xRotWanted(0), _xSpeed(0), _ySpeed(0), _servoVol(0), _gunStabilized(true)
{
}

LSError Turret::Serialize(ParamArchive& ar)
{
    SerializeBitBool(ar, "gunStabilized", _gunStabilized, 1, false) PARAM_CHECK(ar.Serialize("yRot", _yRot, 1, 0))
        PARAM_CHECK(ar.Serialize("xRot", _xRot, 1, 0)) PARAM_CHECK(ar.Serialize("yRotWanted", _yRotWanted, 1, 0))
            PARAM_CHECK(ar.Serialize("xRotWanted", _xRotWanted, 1, 0))
                PARAM_CHECK(ar.Serialize("xSpeed", _xSpeed, 1, 0)) PARAM_CHECK(ar.Serialize("ySpeed", _ySpeed, 1, 0))

                    return LSOK;
}

void Turret::Sound(const TurretType& type, bool inside, float deltaT, FrameBase& pos,
                   Vector3Val speed // parent position
)
{
    if (_servoVol > 0.001f)
    {
        const SoundPars& pars = type._servoSound;
        if (!_servoSound && pars.name.GetLength() > 0)
        {
            _servoSound = GSoundScene->OpenAndPlay(pars.name, pos.Position(), speed);
        }
        if (_servoSound)
        {
            float vol = pars.vol * _servoVol;
            float freq = pars.freq;
            _servoSound->SetVolume(vol, freq); // volume, frequency
            _servoSound->Set3D(!inside);
            _servoSound->SetPosition(pos.Position(), speed);
        }
    }
    else
    {
        _servoSound.Free();
    }
}

void Turret::UnloadSound()
{
    _servoSound.Free();
}

void Turret::Animate(const TurretType& type, const Object* obj, int level)
{
    int gunSel = type._gun.GetSelection(level);
    int bodySel = type._body.GetSelection(level);
    // check if there is something to animate
    if (bodySel < 0 && gunSel < 0)
    {
        return;
    }

    LODShape* lShape = obj->GetShape();
    Shape* shape = lShape->Level(level);

    if (bodySel >= 0 && shape->NamedSel(bodySel).Size() > 0)
    {
        Matrix4 mat = MIdentity;
        obj->AnimateMatrix(mat, level, bodySel);
        type._body.Transform(lShape, mat, level);
    }
    if (gunSel >= 0 && shape->NamedSel(gunSel).Size() > 0)
    {
        Matrix4 mat = MIdentity;
        obj->AnimateMatrix(mat, level, gunSel);
        type._gun.Transform(lShape, mat, level);
    }
}

void Turret::Deanimate(const TurretType& type, LODShape* shape, int level)
{
    if (type._body.GetSelection(level) >= 0)
    {
        type._body.Restore(shape, level);
    }
    if (type._gun.GetSelection(level) >= 0)
    {
        type._gun.Restore(shape, level);
    }
}

Matrix3 Turret::GetAimWanted() const
{
    return (Matrix3(MRotationY, _yRotWanted) * Matrix3(MRotationX, -_xRotWanted));
}

Matrix3 Turret::GetAimWanted(const TurretType& type) const
{
    return (Matrix3(MRotationY, _yRotWanted) * Matrix3(MRotationY, type._neutralYRot) * Matrix3(MRotationX, -_xRotWanted) *
            Matrix3(MRotationY, -type._neutralYRot));
}

bool Turret::Aim(const TurretType& type, Vector3Val relDir)
{
    _yRotWanted = AngleDifference(-atan2(relDir.X(), relDir.Z()), type._neutralYRot);
    // float neutralXRot=atan2(_missileDir.Y(),_missileDir.Z());
    float sizeXZ = relDir.SizeXZ();
    _xRotWanted = atan2(relDir.Y(), sizeXZ) - type._neutralXRot;

    if (type._maxTurn - type._minTurn < H_PI * 2)
    {
        // if turning is limited, saturate around turning midpoint
        float midTurn = (type._maxTurn + type._minTurn) * 0.5f;
        _yRotWanted = AngleDifference(_yRotWanted, midTurn) + midTurn;
    }
    else
    {
        _yRotWanted = AngleDifference(_yRotWanted, 0);
    }

    Limit(_xRotWanted, type._minElev, type._maxElev);
    Limit(_yRotWanted, type._minTurn, type._maxTurn);
    float xToAim = fabs(_xRotWanted - _xRot);
    float yToAim = fabs(_yRotWanted - _yRot);
    if (xToAim + yToAim > 1e-6)
    {
        return true; // enable simulation
    }
    return false;
}

void Turret::MoveWeapons(const TurretType& type, AIUnit* unit, float deltaT, float agility)
{
    float maxSpeed = 0;
    float ability = unit->GetAbility();
    float delta;
    float speed;

    speed = (_xRotWanted - _xRot) * 4 * agility;
    saturateMax(maxSpeed, fabs(speed));
    delta = speed - _xSpeed;
    Limit(delta, -1 * agility * deltaT, +1 * agility * deltaT);
    _xSpeed += delta;
    Limit(_xSpeed, -0.3f * ability * _elevFactor * agility, 0.3f * ability * _elevFactor * agility);
    _xRot += _xSpeed * deltaT;

    speed = AngleDifference(_yRotWanted, _yRot) * 4 * agility;
    saturateMax(maxSpeed, fabs(speed));
    delta = speed - _ySpeed;
    Limit(delta, -3 * agility * deltaT, +3 * agility * deltaT);
    _ySpeed += delta;
    Limit(_ySpeed, -1.2f * ability * agility, +1.2f * ability * agility);
    _yRot += _ySpeed * deltaT;
    if (type._maxTurn - type._minTurn < H_PI * 2)
    {
        // if turning is limited, saturate around turning midpoint
        float midTurn = (type._maxTurn + type._minTurn) * 0.5f;
        _yRot = AngleDifference(_yRot, midTurn) + midTurn;
    }
    else
    {
        _yRot = AngleDifference(_yRot, 0);
    }

    Limit(_xRot, type._minElev, type._maxElev);
    Limit(_yRot, type._minTurn, type._maxTurn);

    float servoVolWanted = 0;
    if (maxSpeed > 0.01f)
    {
        servoVolWanted = 1;
    }
    delta = servoVolWanted - _servoVol;
    Limit(delta, -2 * deltaT, +2 * deltaT);
    _servoVol += delta;
}

Matrix4 Turret::TurretTransform(const TurretType& type) const
{
    Vector3 yAxis = type._yAxis;
    return (Matrix4(MTranslation, yAxis) * Matrix4(MRotationY, _yRot) * Matrix4(MTranslation, -yAxis));
}

Matrix4 Turret::GunTransform(const TurretType& type) const
{
    Vector3 xAxis = type._xAxis;
    // (elevated across the way it points at rest: a door gun's, about the
    // model's fore and aft)
    return (Matrix4(MTranslation, xAxis) * Matrix4(MRotationY, type._neutralYRot) * Matrix4(MRotationX, -_xRot) *
            Matrix4(MRotationY, -type._neutralYRot) * Matrix4(MTranslation, -xAxis));
}

Vector3 Turret::GetCenter(const TurretType& type) const
{
    const Vector3& yAxis = type._yAxis; // rotate around this point
    const Vector3& xAxis = type._xAxis; // rotate around this point
    return Vector3(yAxis[0], xAxis[1], yAxis[2]);
}

void Turret::AnimatePoint(const TurretType& type, Vector3& pos, const Object* obj, int level, int index) const
{
    Shape* shape = obj->GetShape()->Level(level);
    int selI = type._gun.GetSelection(level);
    if (selI >= 0)
    {
        const NamedSelection& sel = shape->NamedSel(selI);
        if (sel.IsSelected(index))
        {
            // apply gun transformation
            Matrix4Val gunTransform = GunTransform(type);
            pos = gunTransform.FastTransform(pos);
        }
    }

    selI = type._body.GetSelection(level);
    if (selI >= 0)
    {
        const NamedSelection& sel = shape->NamedSel(selI);
        if (sel.IsSelected(index))
        {
            // apply turret transformation
            Matrix4Val turTransform = TurretTransform(type);
            pos = turTransform.FastTransform(pos);
        }
    }
}

void Turret::AnimateMatrix(const TurretType& type, Matrix4& mat, const Object* obj, int level, int selection) const
{
    if (selection < 0)
    {
        return;
    }
    Shape* shape = obj->GetShape()->Level(level);
    const NamedSelection& sel = shape->NamedSel(selection);

    int selI = type._gun.GetSelection(level);
    if (selI >= 0)
    {
        // check if sel is whole contained in particular selection
        const NamedSelection& tSel = shape->NamedSel(selI);
        if (tSel.IsSubset(sel))
        {
            // apply turret animation to this proxy
            Matrix4Val transform = GunTransform(type);
            mat = transform * mat;
        }
    }
    selI = type._body.GetSelection(level);
    if (selI >= 0)
    {
        // check if sel is whole contained in particular selection
        const NamedSelection& tSel = shape->NamedSel(selI);
        if (tSel.IsSubset(sel))
        {
            // apply turret animation to this proxy
            Matrix4Val transform = TurretTransform(type);
            mat = transform * mat;
        }
    }
}

void Turret::Stabilize(const Object* obj, const TurretType& type, Matrix3Val oldTrans, Matrix3Val newTrans, int planes)
{
    if (_gunStabilized && type._yAxisIndex >= 0 && planes > 0)
    {
        // (where the gun points: its way at rest, a door gun's out of the door,
        // elevated and turned)
        const Vector3 restDir = Matrix3(MRotationY, type._neutralYRot) * VForward;
        Vector3Val gunDir = TurretTransform(type).Rotate(GunTransform(type).Rotate(restDir));

        // move with _xRot, _yRot so that newDir is equal to oldDir

        // adjust newDir to be equal to oldDir

        Matrix3 invTrans = newTrans.InverseRotation();

        // assume oldDirection and newDirection are very near

        Vector3 gunDirNew = invTrans * (oldTrans * gunDir);

        float yRotNew = AngleDifference(-atan2(gunDirNew.X(), gunDirNew.Z()), type._neutralYRot);
        float xRotNew = atan2(gunDirNew.Y(), gunDirNew.SizeXZ());
        if (planes >= 2)
        {
            _yRot += AngleDifference(yRotNew, _yRot);
        }
        _xRot += AngleDifference(xRotNew, _xRot);

        Limit(_xRot, type._minElev, type._maxElev);
        Limit(_yRot, type._minTurn, type._maxTurn);
    }
}

void Turret::Stop(const TurretType& type)
{
    _gunStabilized = false;
    _servoVol = 0;
    _xSpeed = 0;
    _ySpeed = 0;
}

void Turret::GunBroken(const TurretType& type)
{
    _xRotWanted = type._minElev;
    _gunStabilized = false;
}

void Turret::TurretBroken(const TurretType& type)
{
    _yRotWanted = _yRot; // no rotation
    _gunStabilized = false;
}

class IndicesUpdateTurret : public NetworkMessageIndices
{
  public:
    int gunStabilized;
    int yRotWanted;
    int xRotWanted;

    IndicesUpdateTurret();
    NetworkMessageIndices* Clone() const override { return new IndicesUpdateTurret; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesUpdateTurret::IndicesUpdateTurret()
{
    gunStabilized = -1;
    yRotWanted = -1;
    xRotWanted = -1;
}

void IndicesUpdateTurret::Scan(NetworkMessageFormatBase* format)
{
    SCAN(gunStabilized) SCAN(yRotWanted) SCAN(xRotWanted)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesUpdateTurret()
{
    using namespace Poseidon;
    return new IndicesUpdateTurret();
}
namespace Poseidon
{

NetworkMessageFormat& Turret::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    format.Add("gunStabilized", NDTBool, NCTNone, DEFVALUE(bool, true), DOC_MSG("Gun is stabilized"), ET_NOT_EQUAL,
               ERR_COEF_MODE);
    format.Add("yRotWanted", NDTFloat, NCTFloatAngle, DEFVALUE(float, 0), DOC_MSG("Wanted rotation in y axis"),
               ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
    format.Add("xRotWanted", NDTFloat, NCTFloatAngle, DEFVALUE(float, 0), DOC_MSG("Wanted rotation in x axis"),
               ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
    return format;
}

TMError Turret::TransferMsg(NetworkMessageContext& ctx)
{
    PoseidonAssert(dynamic_cast<const IndicesUpdateTurret*>(ctx.GetIndices())) const IndicesUpdateTurret* indices =
        static_cast<const IndicesUpdateTurret*>(ctx.GetIndices());

    ITRANSF(gunStabilized)
    ITRANSF(yRotWanted)
    ITRANSF(xRotWanted)
    return TMOK;
}

float Turret::CalculateError(NetworkMessageContext& ctx)
{
    float error = 0;

    PoseidonAssert(dynamic_cast<const IndicesUpdateTurret*>(ctx.GetIndices())) const IndicesUpdateTurret* indices =
        static_cast<const IndicesUpdateTurret*>(ctx.GetIndices());

    ICALCERR_NEQ(bool, gunStabilized, ERR_COEF_MODE)
    ICALCERR_ABSDIF(float, yRotWanted, ERR_COEF_VALUE_MAJOR)
    ICALCERR_ABSDIF(float, xRotWanted, ERR_COEF_VALUE_MAJOR)
    return error;
}

Hatch::Hatch()
{
    _openAngle = 0;
}

void Hatch::Init(LODShape* shape, const ParamEntry& par)
{
    RString selection = par >> "selection";
    RString axis = par >> "axis";
    _animation.Init(shape, selection, nullptr, axis, nullptr);
    _openAngle = HDegree(par >> "angle");
}

void Hatch::Init(LODShape* shape, const char* selection, const char* axis, float angleDegrees)
{
    _animation.Init(shape, selection, nullptr, axis, nullptr);
    _openAngle = HDegree(angleDegrees);
}

void Hatch::Open(Matrix4Par parent, LODShape* shape, int level, float value) const
{
    if (_animation.GetSelection(level) < 0)
    {
        return;
    }
    float angle = value * _openAngle;
    Matrix4 rot;
    _animation.GetRotation(rot, angle, level);

    rot = parent * rot;
    _animation.Transform(shape, rot, level);
}

void Hatch::Restore(LODShape* shape, int level) const
{
    _animation.Restore(shape, level);
}

} // namespace Poseidon
