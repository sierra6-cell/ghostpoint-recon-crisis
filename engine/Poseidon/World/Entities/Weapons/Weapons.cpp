#include <Poseidon/Core/Application.hpp>

#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>
#include <Poseidon/World/Entities/Weapons/BipodPart.hpp>
#include <Poseidon/World/Entities/Weapons/ScopeEyepiece.hpp>

#include <algorithm>
#include <vector>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/AI/VehicleAI.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/Audio/SoundScene.hpp>
#include <Poseidon/Network/Network.hpp>
#include <Poseidon/Foundation/Algorithms/Qsort.hpp>
#include <Poseidon/Foundation/Containers/BankArray.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Memory/FastAlloc.hpp>
#include <Poseidon/Foundation/platform.hpp>

using namespace Poseidon;
void RandomSound::Load(const ParamEntry& entry, const char* name)
{
    const ParamEntry& list = entry >> name;
    _pars.Realloc(list.GetSize() / 2);
    _pars.Resize(0);
    for (int i = 0; i < list.GetSize(); i += 2)
    {
        RString singleName = list[i];
        // load single sound parameter
        SoundProbab extPars;
        const ParamEntry& single = entry >> singleName;
        GetValue(extPars, single);
        extPars._probability = list[i + 1];
        _pars.Add(extPars);
    }
    _pars.Compact();
}

const SoundPars& RandomSound::SelectSound(float probab) const
{
    PoseidonAssert(_pars.Size() > 0);
    if (_pars.Size() <= 0)
    {
        static const SoundPars nil = {};
        return nil;
    }
    int i;
    for (i = 0; i < _pars.Size() - 1; i++)
    {
        probab -= _pars[i]._probability;
        if (probab <= 0)
        {
            return _pars[i];
        }
    }
    return _pars[i];
}

void AmmoType::InitShape()
{
    base::InitShape();
    RStringB cartridge = ParClass() >> "cartridge";
    if (cartridge.GetLength() > 0)
    {
        VehicleNonAIType* type = VehicleTypes.New(cartridge);
        VehicleType* typeAI = dynamic_cast<VehicleType*>(type);
        if (typeAI)
        {
            _cartridgeType = typeAI;
            _cartridgeType->VehicleAddRef(); // force loading shape
        }
    }
    RStringB proxyShape = ParClass() >> "proxyShape";
    if (proxyShape.GetLength() > 0)
    {
        LODShapeWithShadow* pshape = Shapes.New(::GetShapeName(proxyShape), false, false);
        _proxyShape = pshape;
    }
}

void AmmoType::DeinitShape()
{
    if (_cartridgeType)
    {
        _cartridgeType->VehicleRelease(); // allow releasing shape
        _cartridgeType.Free();
    }
    _proxyShape.Free();
    base::DeinitShape();
}

void AmmoType::Load(const ParamEntry& par)
{
    base::Load(par);

#define GET_PAR(x) x = ParClass(#x)
    GET_PAR(cost);
    GET_PAR(hit);
    GET_PAR(indirectHit);
    GET_PAR(indirectHitRange);
    explosionScale = par.FindEntry("explosionScale") ? static_cast<float>(par >> "explosionScale") : 1.0f;
    proximityFuze = par.FindEntry("proximityFuze") ? static_cast<float>(par >> "proximityFuze") : 0.0f;
    slowAirLock = par.FindEntry("slowAirLock") ? static_cast<float>(par >> "slowAirLock") : 0.0f;
    GET_PAR(minRange), GET_PAR(minRangeProbab);
    GET_PAR(midRange), GET_PAR(midRangeProbab);
    GET_PAR(maxRange), GET_PAR(maxRangeProbab);
    GET_PAR(maxControlRange);
    GET_PAR(maneuvrability);
    GET_PAR(thrust);
    GET_PAR(thrustTime);
    GET_PAR(initTime);
    GET_PAR(maxSpeed);
    GET_PAR(sideAirFriction);
    exhaustPos.Clear(), exhaustDir.Clear();
    if (const ParamEntry* e = par.FindEntry("exhausts"); e && e->IsArray())
    {
        for (int i = 0; i + 5 < e->GetSize(); i += 6)
        {
            exhaustPos.Add(Vector3(float((*e)[i]), float((*e)[i + 1]), float((*e)[i + 2])));
            exhaustDir.Add(Vector3(float((*e)[i + 3]), float((*e)[i + 4]), float((*e)[i + 5])).Normalized());
        }
    }
    wobble = par.FindEntry("wobble") ? static_cast<float>(par >> "wobble") : 0.0f;
    launchSmoke = par.FindEntry("launchSmoke") && static_cast<int>(par >> "launchSmoke") != 0;
    for (const char* name : {"flightSpin", "corkscrew", "corkscrewSpin"})
    {
        if (const ParamEntry* e = par.FindEntry(name))
        {
            (name[0] == 'f' ? flightSpin : name[9] == 'S' ? corkscrewSpin : corkscrew) = float(*e);
        }
    }

    GET_PAR(simulationStep);

    GET_PAR(visibleFire);
    GET_PAR(audibleFire);
    GET_PAR(visibleFireTime);

    GET_PAR(irLock);
    GET_PAR(laserLock);

    GET_PAR(airLock);
    GET_PAR(manualControl);
    GET_PAR(explosive);
    if (const ParamEntry* e = par.FindEntry("mclos"))
    {
        mclos = int(*e) != 0;
    }

    if (const ParamEntry* pellets = par.FindEntry("pellets"))
    {
        _pellets = std::max(1, static_cast<int>(*pellets));
    }
    if (const ParamEntry* spread = par.FindEntry("pelletSpread"))
    {
        _pelletSpread = *spread;
    }
    const ParamEntry* entry = par.FindEntry("defaultMagazine");
    if (entry)
    {
        _defaultMagazine = *entry;
    }

    invMidRangeMinusMinRange = 1 / (midRange - minRange);
    invMidRangeMinusMaxRange = 1 / (midRange - maxRange);

    // premultiply with probabilities
    invMidRangeMinusMinRange *= (midRangeProbab - minRangeProbab);
    invMidRangeMinusMaxRange *= (midRangeProbab - maxRangeProbab);

    // ammo is by default reversed
    _shapeReversed = true;

    _texture = nullptr;
    _hitGround.Load(ParClass(), "hitGround");
    _hitMan.Load(ParClass(), "hitMan");
    _hitArmor.Load(ParClass(), "hitArmor");
    _hitBuilding.Load(ParClass(), "hitBuilding");
    GetValue(_soundFly, ParClass("soundFly"));
    GetValue(_soundEngine, ParClass("soundEngine"));

    _tracerColor = GetPackedColor(ParClass("tracerColor"));
    _tracerColorR = GetPackedColor(ParClass("tracerColorR"));

    RString simName = ParClass("simulation");
    _simulation = AmmoNone;
    if (!strcmpi(simName, "shotShell"))
    {
        _simulation = AmmoShotShell;
    }
    else if (!strcmpi(simName, "shotMissile"))
    {
        _simulation = AmmoShotMissile;
    }
    else if (!strcmpi(simName, "shotRocket"))
    {
        _simulation = AmmoShotMissile;
    }
    else if (!strcmpi(simName, "shotBullet"))
    {
        _simulation = AmmoShotBullet;
    }
    else if (!strcmpi(simName, "shotIlluminating"))
    {
        _simulation = AmmoShotIlluminating;
    }
    else if (!strcmpi(simName, "shotSmoke"))
    {
        _simulation = AmmoShotSmoke;
    }
    else if (!strcmpi(simName, "shotTimeBomb"))
    {
        _simulation = AmmoShotTimeBomb;
    }
    else if (!strcmpi(simName, "shotPipeBomb"))
    {
        _simulation = AmmoShotPipeBomb;
    }
    else if (!strcmpi(simName, "shotMine"))
    {
        _simulation = AmmoShotMine;
    }
    else if (!strcmpi(simName, "shotStroke"))
    {
        _simulation = AmmoShotStroke;
    }
    else if (!strcmpi(simName, "laserDesignate"))
    {
        _simulation = AmmoShotLaser;
    }
    else if (!strcmpi(simName, ""))
    {
        _simulation = AmmoNone;
    }
    else
    {
        LOG_ERROR(Physics, "{}: Bad ammo simulation {}", (const char*)GetName(), (const char*)simName);
    }
}

AmmoType::AmmoType(const ParamEntry* name) : VehicleNonAIType(name) {}

WeaponModeType::WeaponModeType() = default;

void WeaponModeType::Init(const ParamEntry& cls)
{
    _parClass = &cls;

    RStringB ammo = cls >> "ammo";
    if (ammo.GetLength() > 0)
    {
        VehicleNonAIType* type = VehicleTypes.New(ammo);
        if (!type)
        {
            LOG_ERROR(Physics, "No class {}", (const char*)ammo);
        }
        _ammo = dynamic_cast<AmmoType*>(type);
        if (!_ammo)
        {
            LOG_ERROR(Physics, "No ammo class {}", (const char*)ammo);
        }
    }
    else
    {
        _ammo = nullptr;
    }
    _displayName.Bind(cls >> "displayName");
    _mult = cls >> "multiplier";
    _burst = cls >> "burst";

    GetValue(_sound, cls >> "sound");
    _reloadTime = cls >> "reloadTime";
    _dispersion = cls >> "dispersion";
    _ffCount = cls >> "ffCount";
    _recoilName = cls >> "recoil";
    _autoFire = cls >> "autoFire";
    _aiRateOfFire = cls >> "aiRateOfFire";
    _aiRateOfFireDistance = cls >> "aiRateOfFireDistance";
    _soundContinuous = cls >> "soundContinuous";
    if (const ParamEntry* tail = cls.FindEntry("soundTail"))
    {
        GetValue(_soundTail, *tail);
    }
    const ParamEntry* gas = cls.FindEntry("gasEnergy");
    _gasEnergy = gas ? static_cast<float>(*gas) : 0.0f;
    const ParamEntry* once = cls.FindEntry("burstRecoilOnce");
    _burstRecoilOnce = once && static_cast<int>(*once) != 0;
    const ParamEntry* spin = cls.FindEntry("spinUpTime");
    _spinUpTime = spin ? std::clamp(static_cast<float>(*spin), 0.0f, 3.0f) : 0.0f;
    if (const ParamEntry* up = cls.FindEntry("soundSpinUp"))
    {
        GetValue(_spinUpSound, *up);
    }
    if (const ParamEntry* down = cls.FindEntry("soundSpinDown"))
    {
        GetValue(_spinDownSound, *down);
    }

    _useAction = cls >> "useAction";
    _useActionTitle = cls >> "useActionTitle";
}

MagazineType::MagazineType()
{
    _modelRefCount = 0;
    _magazineShapeRef = 0;
}

void MagazineType::InitShape() const
{
    for (int i = 0; i < _modes.Size(); i++)
    {
        WeaponModeType* mode = _modes[i];
        const AmmoType* ammo = mode->_ammo;
        if (ammo)
        {
            ammo->VehicleAddRef();
        }
    }

    RStringB wModelName = (*_parClass) >> "modelSpecial";
    if (wModelName.GetLength() > 0)
    {
        _model = Shapes.New(GetShapeName(wModelName), false, false);
        FixReversedNormals(_model, "Weapon");
        ComputeSnowRest(_model, true); // (its snow stays on the same parts as it is held; never caked like boots)
        if (_model)
        {
            _animFire.Init(_model, "zasleh", nullptr);
        }
    }
    else
    {
        _model.Free();
    }
}
void MagazineType::DeinitShape() const
{
    for (int i = 0; i < _modes.Size(); i++)
    {
        WeaponModeType* mode = _modes[i];
        const AmmoType* ammo = mode->_ammo;
        if (ammo)
        {
            ammo->VehicleRelease();
        }
    }
}

void MagazineType::AmmoAddRef() const
{
    if (_modelRefCount++ == 0)
    {
        InitShape();
    }
}

void MagazineType::AmmoRelease() const
{
    if (--_modelRefCount == 0)
    {
        DeinitShape();
    }
}

void MagazineType::InitMagazineShape() const
{
    RStringB wModelName = (*_parClass) >> "modelMagazine";
    if (wModelName.GetLength() > 0)
    {
        _modelMagazine = Shapes.New(GetShapeName(wModelName), false, false);
        FixReversedNormals(_modelMagazine, "Magazine");
        ComputeSnowRest(_modelMagazine, true); // (its snow stays on the same parts as it is held; never caked like boots)
    }
    else
    {
        _modelMagazine.Free();
    }
}

void MagazineType::DeinitMagazineShape() const
{
    _modelMagazine.Free();
}

void MagazineType::MagazineShapeAddRef() const
{
    if (_magazineShapeRef++ == 0)
    {
        InitMagazineShape();
    }
}

void MagazineType::MagazineShapeRelease() const
{
    if (--_magazineShapeRef == 0)
    {
        DeinitMagazineShape();
    }
}

RStringB MagazineType::GetPictureName() const
{
    return _picName.GetLength() > 0 ? _picName : GetName();
}

void MagazineType::Init(const char* name)
{
    const ParamEntry& cls = Pars >> "CfgWeapons" >> name;

    _parClass = &cls;

    _picName = cls >> "picture";
    _scope = cls >> "scopeMagazine";
    _displayName.Bind(cls >> "displayNameMagazine");
    _shortName = cls >> "shortNameMagazine";
    _nameSound = cls >> "nameSound";
    _magazineType = cls >> "magazineType";
    _maxAmmo = cls >> "count";
    _maxLeadSpeed = cls >> "maxLeadSpeed";
    _initSpeed = cls >> "initSpeed";
    _invInitSpeed = 1.0 / _initSpeed;
    _reloadAction = ManAction(int(cls >> "reloadAction"));
    const ParamEntry* cycles = cls.FindEntry("cyclesSuppressedOnly");
    _cyclesSuppressedOnly = cycles && static_cast<int>(*cycles) != 0;
    const ParamEntry* zeroAs = cls.FindEntry("zeroAs");
    _zeroAs = zeroAs ? RStringB(*zeroAs) : RStringB();

    const ParamEntry* entry = cls.FindEntry("valueMagazine");
    if (entry)
    {
        _value = *entry;
    }
    else
    {
        _value = 1;
    }

    int n = (cls >> "modes").GetSize();
    _modes.Resize(n);
    for (int i = 0; i < n; i++)
    {
        _modes[i] = new WeaponModeType();
        RStringB mode = (cls >> "modes")[i];
        if (stricmp(mode, "this") == 0)
        {
            _modes[i]->Init(cls);
        }
        else
        {
            _modes[i]->Init(cls >> mode);
        }
    }

    entry = cls.FindEntry("useAction");
    if (entry)
    {
        _useAction = *entry;
    }
    else
    {
        _useAction = false;
    }

    entry = cls.FindEntry("useActionTitle");
    if (entry)
    {
        _useActionTitle = *entry;
    }
    else
    {
        _useActionTitle = RString();
    }
}

LSError MagazineType::Serialize(ParamArchive& ar)
{
    if (ar.IsSaving())
    {
        RString name = GetName();
        PARAM_CHECK(ar.Serialize("name", name, 1));
    }
    return LSOK;
}

MagazineType* MagazineType::CreateObject(ParamArchive& ar)
{
    RString name;
    if (ar.Serialize("name", name, 1) != LSOK)
    {
        return nullptr;
    }
    return MagazineTypes.New(name);
}

MuzzleType::MuzzleType() = default;

MuzzleType::~MuzzleType() = default;

void MuzzleType::Init(const ParamEntry& cls, const WeaponType* weapon)
{
    _parClass = &cls;

    _displayName.Bind(cls >> "displayName");
    _magazineReloadTime = cls >> "magazineReloadTime";
    GetValue(_sound, cls >> "drySound");
    _soundContinuous = cls >> "soundContinuous";
    GetValue(_reloadSound, cls >> "reloadSound");
    GetValue(_reloadMagazineSound, cls >> "reloadMagazineSound");
    const ParamEntry* pump = cls.FindEntry("pumpAction");
    _pumpAction = pump && static_cast<bool>(*pump);
    for (auto [name, pars] : {std::pair{"magOutSound", &_magOutSound}, std::pair{"magInSound", &_magInSound},
                              std::pair{"pumpBackSound", &_pumpBackSound},
                              std::pair{"pumpForwardSound", &_pumpForwardSound}})
    {
        if (const ParamEntry* sound = cls.FindEntry(name))
        {
            GetValue(*pars, *sound);
        }
    }
    _reloadSoundDuration = _reloadMagazineSoundDuration = 0;
    if (_reloadSound.name.GetLength() > 0 && GSoundsys)
    {
        _reloadSoundDuration = GSoundsys->GetWaveDuration(_reloadSound.name);
    }
    if (_reloadMagazineSound.name.GetLength() > 0 && GSoundsys)
    {
        _reloadMagazineSoundDuration = GSoundsys->GetWaveDuration(_reloadMagazineSound.name);
    }
    _aiDispersionCoefX = cls >> "aiDispersionCoefX";
    _aiDispersionCoefY = cls >> "aiDispersionCoefY";

    _canBeLocked = cls >> "canLock";
    _enableAttack = cls >> "enableAttack";
    _optics = cls >> "optics";
    _primary = cls >> "primary";
    _showEmpty = cls >> "showEmpty";
    _autoReload = cls >> "autoReload";
    _backgroundReload = cls >> "backgroundReload";

    _opticsZoomMin = cls >> "opticsZoomMin";
    _opticsZoomMax = cls >> "opticsZoomMax";
    _distanceZoomMin = cls >> "distanceZoomMin";
    _distanceZoomMax = cls >> "distanceZoomMax";

    _opticsFlare = cls >> "opticsFlare";
    _forceOptics = cls >> "forceOptics";

    _muzzlePos = VZero;
    _muzzleDir = VForward;

    _cartridgeOutPosIndex = -1;
    _cartridgeOutEndIndex = -1;

    int n = (cls >> "magazines").GetSize();
    _magazines.Resize(n);
    for (int i = 0; i < n; i++)
    {
        RStringB magazine = (cls >> "magazines")[i];
        if (stricmp(magazine, "this") == 0)
        {
            _magazines[i] = MagazineTypes.New(GetName());
        }
        else
        {
            _magazines[i] = MagazineTypes.New(magazine);
        }
    }
    // (the M203's red smoke beside its white: a target marker for aircraft,
    // in config-final, the launchers' own lists in the addon; the owner 12-02)
    for (int i = 0; i < _magazines.Size(); i++)
    {
        if (_magazines[i] && stricmp(_magazines[i]->GetName(), "GR_M203Smoke") == 0 &&
            (Pars >> "CfgWeapons").FindEntry("GR_M203SmokeRed"))
        {
            bool listed = false;
            for (int j = 0; j < _magazines.Size(); j++)
            {
                listed = listed || (_magazines[j] && stricmp(_magazines[j]->GetName(), "GR_M203SmokeRed") == 0);
            }
            if (!listed)
            {
                _magazines.Add(MagazineTypes.New("GR_M203SmokeRed"));
            }
            break;
        }
    }
    if (_magazines.Size() > 0)
    {
        _typicalMagazine = _magazines[0];
    }

    _nModes = (cls >> "modes").GetSize();

    // its own firing modes' reports (a suppressed variant's): the modes come
    // from the magazine, which variants of a weapon share
    _modeSoundName.Clear();
    _modeSound.Clear();
    for (int i = 0; i < _nModes; i++)
    {
        RStringB name = (cls >> "modes")[i];
        const ParamEntry* mode = cls.FindEntry(name);
        const ParamEntry* sound = mode && mode->IsClass() ? mode->FindEntry("sound") : nullptr;
        // (its one mode its own class: a suppressed pistol's report in the class itself, the
        // Mk 23's with its suppressor, which went on with its magazine's, 12-27)
        if (!sound && stricmp(name, "this") == 0 && cls.FindEntry("suppressed"))
        {
            sound = cls.FindEntry("sound");
        }
        if (sound)
        {
            SoundPars pars;
            GetValue(pars, *sound);
            _modeSoundName.Add(name);
            _modeSound.Add(pars);
        }
    }
}

const SoundPars* MuzzleType::ModeSound(const char* mode) const
{
    for (int i = 0; i < _modeSoundName.Size(); i++)
    {
        // (its one mode, "this": the magazine's, whatever that is called)
        if (stricmp(_modeSoundName[i], mode) == 0 || stricmp(_modeSoundName[i], "this") == 0)
        {
            return &_modeSound[i];
        }
    }
    return nullptr;
}

LODShapeWithShadow* MuzzleType::OpticsModelAt(float range) const
{
    for (int i = 0; i < _opticsRanges.Size(); i++)
    {
        if (_opticsRanges[i] == range && _opticsRanged[i])
        {
            return _opticsRanged[i];
        }
    }
    return _opticsModel;
}

void MuzzleType::InitShape(const WeaponType* weapon)
{
    const ParamEntry& cls = *_parClass;

    _opticsRanges.Clear();
    {
        const ParamEntry* ranges = cls.FindEntry("opticsRanges");
        const ParamEntry* models = cls.FindEntry("modelOpticsRanges");
        if (ranges && models && ranges->IsArray() && models->IsArray())
        {
            const int n = std::min({ranges->GetSize(), models->GetSize(), 8});
            for (int i = 0; i < n; i++)
            {
                _opticsRanged[i] = Shapes.New(GetShapeName(RStringB((*models)[i])), true, false);
                if (_opticsRanged[i] && _opticsRanged[i]->NLevels() > 0)
                {
                    _opticsRanged[i]->LevelOpaque(0)->MakeCockpit();
                    _opticsRanged[i]->OrSpecial(BestMipmap | NoDropdown);
                }
                _opticsRanges.Add(float((*ranges)[i]));
            }
        }
    }

    RStringB oModelName = cls >> "modelOptics";
    _opticsModel = oModelName.GetLength() > 0 ? Shapes.New(GetShapeName(oModelName), true, false) : nullptr;
    if (_opticsModel && _opticsModel->NLevels() > 0)
    {
        _opticsModel->LevelOpaque(0)->MakeCockpit();
        _opticsModel->OrSpecial(BestMipmap | NoDropdown);
        _animFire.Init(_opticsModel, "zasleh", nullptr);
    }

    RStringB cursorName = cls >> "cursor";
    if (cursorName.GetLength() > 0)
    {
        _cursorTexture = GlobLoadTexture(GetPictureName(cursorName));
    }

    cursorName = cls >> "cursorAim";
    if (cursorName.GetLength() > 0)
    {
        _cursorAimTexture = GlobLoadTexture(GetPictureName(cursorName));
    }

    _muzzlePos = VZero;
    _muzzleDir = VForward;

    _cartridgeOutPosIndex = -1;
    _cartridgeOutEndIndex = -1;

    if (weapon->_model)
    {
        Shape* mem = weapon->_model->MemoryLevel();
        if (mem)
        {
            {
                RString pos = cls >> "muzzlePos";
                RString end = cls >> "muzzleEnd";
                _muzzlePos = mem->NamedPosition(pos);
                Vector3Val vEnd = mem->NamedPosition(end);
                _muzzleDir = (_muzzlePos - vEnd);
                _muzzleDir.Normalize();
            }
            _ventPos.Clear();
            _ventDir.Clear();
            for (const char* vent : {"smokeleft", "smokeright"})
            {
                if (mem->PointIndex(vent) < 0)
                {
                    continue;
                }
                const Vector3 at = mem->NamedPosition(vent);
                // across the bore, out from its axis through the muzzle
                Vector3 out = at - _muzzlePos;
                out -= _muzzleDir * (out * _muzzleDir);
                if (out.SquareSize() < 1e-8f)
                {
                    continue;
                }
                _ventPos.Add(at);
                _ventDir.Add(out.Normalized());
            }
            {
                RString pos = cls >> "cartridgePos";
                RString end = cls >> "cartridgeVel";

                _cartridgeOutPosIndex = mem->PointIndex(pos);
                _cartridgeOutEndIndex = mem->PointIndex(end);

                _cartridgeOutPos = mem->NamedPosition(pos);
                Vector3 vEnd = mem->NamedPosition(end);
                _cartridgeOutVel = (vEnd - _cartridgeOutPos) * 50;
            }
        }
    }
}

void MuzzleType::DeinitShape()
{
    _opticsModel.Free();
    for (Ref<LODShapeWithShadow>& ranged : _opticsRanged)
    {
        ranged.Free();
    }
    _opticsRanges.Clear();
    _cursorTexture.Free();
    _cursorAimTexture.Free();
    _animFire.Deinit();
}

const WeaponModeType* MagazineType::ModeFor(int mode, const MuzzleType* muzzle) const
{
    if (_modes.Size() == 0 || mode < 0)
    {
        return _modes.Size() > 0 ? _modes[0] : nullptr;
    }
    const MagazineType* own = muzzle ? muzzle->_typicalMagazine.GetRef() : nullptr;
    // (another gun's magazine of the same rounds, an AK-74's in an AN-94, 12-31: the gun's own modes,
    // its burst and their names, not the other's; a magazine of other rounds, the AKM's subsonic
    // ones, keeps its own)
    if (own && own != this && mode < own->_modes.Size())
    {
        const WeaponModeType* mine = _modes[std::min(mode, _modes.Size() - 1)];
        if (mine && own->_modes[mode] && mine->_ammo == own->_modes[mode]->_ammo)
        {
            return own->_modes[mode];
        }
    }
    if (mode < _modes.Size())
    {
        return _modes[mode];
    }
    if (own && own != this && mode < own->_modes.Size())
    {
        return own->_modes[mode];
    }
    return _modes[_modes.Size() - 1];
}

bool MuzzleType::CanUse(const MagazineType* type) const
{
    for (int i = 0; i < _magazines.Size(); i++)
    {
        if (_magazines[i] == type)
        {
            return true;
        }
    }
    return false;
}

WeaponType::WeaponType()
{
    _shapeRef = 0;
    _shotFromTurret = false;
    _handling = WeaponHandling::HandlingClass::Rifle;
    _bipod = false;
    _suppressed = false;
    _recoilAutoCoef = 1;
    _doubleMagazine = false;
    _laser = false;
    _flashlight = 0;
    _handheld = false;
}

void WeaponType::InitShape() const
{
    RStringB wModelName = (*_parClass) >> "model";
    const_cast<WeaponType*>(this)->_handForward =
        !stricmp(GetName(), "Tokarev") ? 0.10f : 0.0f; // (the Makarov now the owner's model, set in the hand by his Grip point)

    const ParamEntry* handBack = _parClass->FindEntry("leftHandBack");
    const_cast<WeaponType*>(this)->_leftHandBack = handBack ? static_cast<float>(*handBack) : 0.0f;
    const ParamEntry* handDrop = _parClass->FindEntry("leftHandDrop");
    const_cast<WeaponType*>(this)->_leftHandDrop = handDrop ? static_cast<float>(*handDrop) : 0.0f;

    if (wModelName.GetLength() > 0)
    {
        bool shadow = true;
        _model = Shapes.New(GetShapeName(wModelName), false, shadow);
        _buffered = false;
        FixReversedNormals(_model, "Weapon");
        ComputeSnowRest(_model, true); // (its snow stays on the same parts as it is held; never caked like boots)
        // (modelCollapsedFor: classes deriving from this one, with models of their own, have no collapsed form)
        const ParamEntry* collapsed = _parClass->FindEntry("modelCollapsed");
        const ParamEntry* collapsedFor = _parClass->FindEntry("modelCollapsedFor");
        if (collapsed && collapsedFor && !stricmp(static_cast<RStringB>(*collapsedFor), wModelName))
        {
            _modelCollapsed = Shapes.New(GetShapeName(static_cast<RStringB>(*collapsed)), false, shadow);
            FixReversedNormals(_modelCollapsed, "Weapon");
            ComputeSnowRest(_modelCollapsed, true);
            if (_modelCollapsed)
            {
                _modelCollapsed->SetAutoCenter(false);
                _modelCollapsed->CalculateMinMax();
            }
        }
        if (_model)
        {
            _model->SetAutoCenter(false);
            _model->CalculateMinMax();
            _hasBoltCatch = _model->MemoryPointExists("bolt_catch");
            _boltCatch = _hasBoltCatch ? Vector3(_model->MemoryPoint("bolt_catch")) : VZero;
            _hasBoltHandle = _hasBolt = _hasCocking = _boltStaysBack = false;
            _chargingSide = false;
            if (Shape* mem = _model->MemoryLevel(); mem && mem->PointIndex("usti hlavne") >= 0 &&
                                                    mem->PointIndex("konec hlavne") >= 0)
            {
                Vector3 back = mem->NamedPosition("konec hlavne") - mem->NamedPosition("usti hlavne");
                back = Vector3(back.X(), 0, back.Z());
                if (back.SquareSize() > 1e-6f)
                {
                    _boltHandleBack = back.Normalized();
                    _hasBoltHandle = mem->PointIndex("bolt_handle_tip") >= 0;
                    _boltHandleOver = _hasBoltHandle && mem->PointIndex("bolt_handle_over") >= 0;
                    _boltHandleUpright = _hasBoltHandle && mem->PointIndex("bolt_handle_upright") >= 0;
                    if (_hasBoltHandle)
                    {
                        _boltHandleTip = mem->NamedPosition("bolt_handle_tip");
                        _boltStaysBack = mem->PointIndex("bolt_stays_back") >= 0;
                        _boltHandleTravel = _boltHandleOver ? MagazineGripping::OverTop::Travel
                                                            : MagazineGripping::BoltHandle::Travel;
                        if (mem->PointIndex("bolt_handle_rear") >= 0)
                        {
                            _boltHandleTravel = std::clamp(
                                (mem->NamedPosition("bolt_handle_rear") - _boltHandleTip) * _boltHandleBack, 0.02f, 0.2f);
                        }
                    }
                    _hasCocking = mem->PointIndex("cocking_front") >= 0 && mem->PointIndex("cocking_rear") >= 0 &&
                                  mem->PointIndex("bolt_catch") >= 0;
                    if (_hasCocking)
                    {
                        _cockingFront = mem->NamedPosition("cocking_front");
                        _cockingRear = mem->NamedPosition("cocking_rear");
                    }
                    _hasBolt = mem->PointIndex("bolt_axis") >= 0 && mem->PointIndex("bolt_knob") >= 0;
                    if (_hasBolt)
                    {
                        _boltAxis = mem->NamedPosition("bolt_axis");
                        _boltKnob = mem->NamedPosition("bolt_knob");
                    }
                }
            }
            _hasSlide = _hasHammer = _hasSelector = _hasRifleGrenade = _hasBarrelTilt = false;
            _boltAlone = _hasDustCover = _hasChargingHandle = false;
            _magazineWay = -VUp;
            if (Shape* mem = _model->MemoryLevel(); mem && _boltHandleBack.SquareSize() > 0.5f)
            {
                if (mem->PointIndex("bolt_front") >= 0 && mem->PointIndex("bolt_rear") >= 0 && !_hasBolt)
                {
                    _boltAlone = true;
                    _boltAloneTravel = std::clamp(
                        (mem->NamedPosition("bolt_rear") - mem->NamedPosition("bolt_front")) * _boltHandleBack, 0.0f, 0.2f);
                }
                if (mem->PointIndex("dustcover_axis") >= 0)
                {
                    _hasDustCover = true;
                    _dustCoverAxis = mem->NamedPosition("dustcover_axis");
                }
                if (mem->PointIndex("charging_handle_tip") >= 0 && mem->PointIndex("charging_handle_rear") >= 0)
                {
                    _hasChargingHandle = true;
                    _chargingTip = mem->NamedPosition("charging_handle_tip");
                    // (out of the side, not on top: about level with the bore, out to its left)
                    if (mem->PointIndex("usti hlavne") >= 0 && _boltHandleBack.SquareSize() > 0.5f)
                    {
                        const Vector3 off = _chargingTip - mem->NamedPosition("usti hlavne");
                        const Vector3 right = _boltHandleBack.CrossProduct(VUp);
                        _chargingSide = std::fabs(off.Y()) < 0.02f && off.DotProduct(right) < -0.02f;
                    }
                    _chargingTravel = std::clamp(
                        (mem->NamedPosition("charging_handle_rear") - _chargingTip) * _boltHandleBack, 0.02f, 0.2f);
                }
                if (mem->PointIndex("hammer_axis") >= 0)
                {
                    _hasHammer = true;
                    _hammerAxis = mem->NamedPosition("hammer_axis");
                }
                if (mem->PointIndex("barrel_pivot") >= 0)
                {
                    _hasBarrelTilt = true;
                    _barrelPivot = mem->NamedPosition("barrel_pivot");
                }
                if (mem->PointIndex("selector_axis") >= 0)
                {
                    _hasSelector = true;
                    _selectorAxis = mem->NamedPosition("selector_axis");
                }
                if (mem->PointIndex("magazine_top") >= 0 && mem->PointIndex("magazine_foot") >= 0)
                {
                    const Vector3 way = mem->NamedPosition("magazine_foot") - mem->NamedPosition("magazine_top");
                    _magazineWay = way.SquareSize() > 1e-6f ? way.Normalized() : _magazineWay;
                }
            }
            _animFire.Init(_model, "zasleh", nullptr);
            _hasLaserPos = false;
            if (Shape* mem = _model->MemoryLevel(); mem && mem->PointIndex("laserorigin") >= 0)
            {
                _laserPos = mem->NamedPosition("laserorigin");
                _hasLaserPos = true;
            }
            _hasFlashlightPos = false;
            // (Flashlight_Origin, or FlashlightOrigin on the AKs, VSS)
            for (const char* name : {"flashlight_origin", "flashlightorigin"})
            {
                if (Shape* mem = _model->MemoryLevel(); !_hasFlashlightPos && mem && mem->PointIndex(name) >= 0)
                {
                    _flashlightPos = mem->NamedPosition(name);
                    _hasFlashlightPos = true;
                }
            }

            if (_parClass->FindEntry("revolving") && _parClass->FindEntry("revolvingAxis"))
            {
                RStringB selection = (*_parClass) >> "revolving";
                RStringB axis = (*_parClass) >> "revolvingAxis";
                _revolving.Init(_model, selection, nullptr, axis, nullptr, true);

                _model->AllowAnimation();
            }
            if (_barrelRecoil > 0)
            {
                _barrel.Init(_model, "barrel", nullptr);
                _barrelBack = VZero;
                Shape* mem = _model->MemoryLevel();
                if (mem && mem->PointIndex("usti hlavne") >= 0 && mem->PointIndex("konec hlavne") >= 0)
                {
                    const Vector3 back = mem->NamedPosition("konec hlavne") - mem->NamedPosition("usti hlavne");
                    if (back.SquareSize() > 0)
                    {
                        _barrelBack = back.Normalized();
                    }
                }
            }
            _launcherFound = _hasLauncher = false;
            _beltFound = _hasFeedCover = _beltMoved = false;
            if (const ParamEntry* spent = _parClass->FindEntry("cartridge"); spent && !_cartridgeType)
            {
                if (VehicleType* type = dynamic_cast<VehicleType*>(VehicleTypes.New(RStringB(*spent))))
                {
                    _cartridgeType = type;
                    _cartridgeType->VehicleAddRef();
                }
            }
            if (const ParamEntry* casing = _parClass->FindEntry("launchCasing"); casing && !_launchCasing)
            {
                if (VehicleType* type = dynamic_cast<VehicleType*>(VehicleTypes.New(RStringB(*casing))))
                {
                    _launchCasing = type;
                    _launchCasing->VehicleAddRef();
                }
            }
            if (const ParamEntry* parts = _parClass->FindEntry("partSelections"))
            {
                const ParamEntry* hidden = _parClass->FindEntry("hiddenSelections");
                const int n = parts->GetSize();
                _parts.Resize(n);
                _partHidden.Resize(n);
                _partKind.Resize(n);
                _partMode.Resize(n);
                _partMagazines.Resize(n);
                _casingPart = -1;
                _opticFitted = false;
                _swingParts.clear();
                const ParamEntry* magazines = _parClass->FindEntry("partMagazines");
                for (int i = 0; i < n; i++)
                {
                    RStringB name = (*parts)[i];
                    _partMagazines[i] = RString();
                    for (int m = 0; magazines && m + 1 < magazines->GetSize(); m += 2)
                    {
                        if (stricmp(RStringB((*magazines)[m]), name) == 0)
                        {
                            RString cls = RStringB((*magazines)[m + 1]);
                            cls.Lower();
                            _partMagazines[i] = (_partMagazines[i].GetLength() > 0 ? _partMagazines[i] : RString(";")) +
                                                cls + RString(";");
                        }
                    }
                    _parts[i].Init(_model, name, nullptr);
                    _partHidden[i] = 0;
                    RString lower = RString(name);
                    lower.Lower();
                    const char* s = lower;
                    int round = 0;
                    if (const int bipod = BipodPart::Of(s))
                    {
                        _partKind[i] = bipod == BipodPart::Open ? PartBipodOpen : PartBipodFolded;
                    }
                    else if (strncmp(s, "ammo_pouch", 10) == 0)
                    {
                        _partKind[i] = PartPouch;
                    }
                    else if (strcmp(s, "feedcover") == 0)
                    {
                        _partKind[i] = PartFeedCover;
                    }
                    else if (strncmp(s, "att_optic", 9) == 0)
                    {
                        _partKind[i] = PartCoverSight;
                    }
                    else if (strncmp(s, "ammobox", 7) == 0)
                    {
                        _partKind[i] = PartAmmoBox;
                    }
                    else if (strncmp(s, "emergencymag", 12) == 0)
                    {
                        _partKind[i] = PartSpareMagazine;
                    }
                    else if (strncmp(s, "gasselector", 11) == 0 && s[11])
                    {
                        _partKind[i] = PartModeSwitch;
                        _partMode[i] = RString(s + 11);
                    }
                    else if (strstr(s, "masterkey_pump"))
                    {
                        _partKind[i] = PartPump;
                    }
                    else if (strstr(s, "m203_barrel"))
                    {
                        _partKind[i] = PartLaunchBarrel;
                    }
                    else if (strstr(s, "m203_leafsight"))
                    {
                        _partKind[i] = PartLaunchSight;
                    }
                    else if (strstr(s, "m203_round_casing"))
                    {
                        _partKind[i] = PartLaunchCase;
                    }
                    else if (strstr(s, "m203_round"))
                    {
                        _partKind[i] = PartLaunchRound;
                    }
                    else if (strcmp(s, "riflegrenade") == 0)
                    {
                        _partKind[i] = PartRifleGrenade;
                        _hasRifleGrenade = true;
                    }
                    else if (strcmp(s, "bolt") == 0)
                    {
                        _partKind[i] = PartBolt;
                    }
                    else if (strcmp(s, "bolt_slide") == 0)
                    {
                        _partKind[i] = PartBoltSlide;
                    }
                    else if (strcmp(s, "bolt_handle") == 0)
                    {
                        _partKind[i] = PartBoltHandle;
                    }
                    else if (strcmp(s, "slide") == 0)
                    {
                        _partKind[i] = PartSlide;
                        _hasSlide = true;
                    }
                    else if (strcmp(s, "hammer") == 0)
                    {
                        _partKind[i] = PartHammer;
                    }
                    else if (strcmp(s, "pistol_barrel") == 0)
                    {
                        _partKind[i] = PartPistolBarrel;
                    }
                    else if (strcmp(s, "fire_selector") == 0)
                    {
                        _partKind[i] = PartSelector;
                    }
                    else if (strcmp(s, "dustcover") == 0)
                    {
                        _partKind[i] = PartDustCover;
                    }
                    else if (strcmp(s, "cockinghandle") == 0)
                    {
                        _partKind[i] = PartChargingHandle;
                    }
                    else if (strcmp(s, "charginghandleforward") == 0)
                    {
                        _partKind[i] = PartChargingForward;
                    }
                    else if (strcmp(s, "charginghandlerear") == 0)
                    {
                        _partKind[i] = PartChargingRear;
                    }
                    else if (strcmp(s, "charginghandleopen") == 0)
                    {
                        _partKind[i] = PartChargingOpen;
                    }
                    else if (strcmp(s, "belt_tab") == 0)
                    {
                        _partKind[i] = PartBeltTab;
                    }
                    else if (_loadSequence && strcmp(s, "venturiclosed") == 0)
                    {
                        _partKind[i] = PartVenturiClosed;
                    }
                    else if (_loadSequence && strcmp(s, "venturiopen") == 0)
                    {
                        _partKind[i] = PartVenturiOpen;
                    }
                    else if (_loadSequence && strcmp(s, "casing") == 0)
                    {
                        _partKind[i] = PartCasing;
                        _casingPart = i;
                    }
                    else if (strncmp(s, "magazine", 8) == 0 && strstr(s, "_position1"))
                    {
                        _partKind[i] = PartMagazineFirst;
                    }
                    else if (strncmp(s, "magazine", 8) == 0 && strstr(s, "_position2"))
                    {
                        _partKind[i] = PartMagazineSecond;
                    }
                    else if (strncmp(s, "magazine", 8) == 0 || _partMagazines[i].GetLength() > 0 ||
                             (strlen(s) > 4 && strcmp(s + strlen(s) - 4, "_mag") == 0))
                    {
                        _partKind[i] = PartMagazine;
                    }
                    else if (sscanf(s, "link%d", &round) == 1 && round > 0 && round <= BeltReload::Links)
                    {
                        _partKind[i] = -round;
                    }
                    else if (strcmp(s, "linkportcover") == 0)
                    {
                        _partKind[i] = PartLinkPort;
                    }
                    else if (sscanf(s, "round%d", &round) == 1 && round > 0)
                    {
                        _partKind[i] = PartRound + round;
                    }
                    else
                    {
                        _partKind[i] = PartPlain;
                    }
                    for (int h = 0; hidden && h < hidden->GetSize(); h++)
                    {
                        if (stricmp(RStringB((*hidden)[h]), name) == 0)
                        {
                            _partHidden[i] = 1;
                        }
                    }
                    _opticFitted = _opticFitted ||
                                   (!_partHidden[i] && (strncmp(s, "sight_", 6) == 0 || strncmp(s, "pso", 3) == 0));
                    if (strncmp(s, "sight_", 6) == 0 || strcmp(s, "sightmounttop") == 0)
                    {
                        _swingParts.push_back(i);
                    }
                }
                // a belt (its rounds fed from a box or a pouch, not a magazine's):
                // its rounds from the feed outward, for ShiftBelt
                _beltRounds.Clear();
                bool belt = false;
                for (int i = 0; i < n; i++)
                {
                    belt = belt || _partKind[i] == PartAmmoBox || _partKind[i] == PartPouch;
                }
                for (int next = PartRound + 1; belt && next < PartRound + 1000 && _beltRounds.Size() < 64; next++)
                {
                    for (int i = 0; i < n; i++)
                    {
                        if (_partKind[i] == next)
                        {
                            _beltRounds.Add(&_parts[i]);
                        }
                    }
                }
                _beltLinks.Clear();
                for (int next = 1; next <= BeltReload::Links; next++)
                {
                    for (int i = 0; i < n; i++)
                    {
                        if (_partKind[i] == -next)
                        {
                            _beltLinks.Add(&_parts[i]);
                        }
                    }
                }
                // a loaded weapon's venturi's hinge and its spent case's way out
                if (_loadSequence)
                {
                    _venturi.Init(_model, "venturiclosed", nullptr, "osa venturi", nullptr, true);
                    _casingOut = VZero;
                    Shape* mem = _model->MemoryLevel();
                    if (mem && mem->PointIndex("casing start") >= 0 && mem->PointIndex("casing end") >= 0)
                    {
                        _casingStart = mem->NamedPosition("casing start");
                        _casingOut = mem->NamedPosition("casing end") - _casingStart;
                    }
                    // (thrown out as a thing of its own, where it has one)
                    _loadCasing.Free();
                    const RStringB casing = _parClass->FindEntry("loadCasing") ? RStringB((*_parClass) >> "loadCasing")
                                                                               : RStringB();
                    if (casing.GetLength() > 0 && _casingOut.SquareSize() > 0)
                    {
                        if (VehicleType* type = dynamic_cast<VehicleType*>(VehicleTypes.New(casing)))
                        {
                            _loadCasing = type;
                            _loadCasing->VehicleAddRef();
                        }
                    }
                    // the new round's places (round1 to round4) and the seated one's part
                    _loadFramesValid = mem != nullptr;
                    for (int n = 0; n < 4 && _loadFramesValid; n++)
                    {
                        char name[3][24];
                        snprintf(name[0], sizeof(name[0]), "load round%d", n + 1);
                        snprintf(name[1], sizeof(name[1]), "load round%d x", n + 1);
                        snprintf(name[2], sizeof(name[2]), "load round%d y", n + 1);
                        for (int k = 0; k < 3 && _loadFramesValid; k++)
                        {
                            _loadFramesValid = mem->PointIndex(name[k]) >= 0;
                            if (_loadFramesValid)
                            {
                                _loadFrames[n][k] = mem->NamedPosition(name[k]);
                            }
                        }
                    }
                    _seatPart = -1;
                    for (int i = 0; i < n; i++)
                    {
                        _seatPart = _partKind[i] == PartRound + 4 ? i : _seatPart;
                    }
                    _model->AllowAnimation();
                }
            }
            FindScopeEyepiece();
            FindBinocularRear();
        }
    }
    else
    {
        _model = nullptr;
    }
}

// The eyepiece of the magnified scope it is fitted with: the rear end of the
// scope's part, its middle the model's memory point "eyepiece" where it has one.
void WeaponType::FindScopeEyepiece() const
{
    _scopeRadius = 0;
    Shape* mem = _model->MemoryLevel();
    if (!mem || _model->NLevels() <= 0 || mem->PointIndex("usti hlavne") < 0 || mem->PointIndex("konec hlavne") < 0)
    {
        return;
    }
    Vector3 back = mem->NamedPosition("konec hlavne") - mem->NamedPosition("usti hlavne");
    back = Vector3(back.X(), 0, back.Z());
    if (back.SquareSize() < 1e-6f)
    {
        return;
    }
    _scopeBack = back.Normalized();
    const ParamEntry* parts = _parClass->FindEntry("partSelections");
    const Shape* shape = _model->LevelOpaque(0);
    auto take = [this](const ScopeEyepiece::Eyepiece& found, const char* name)
    {
        const float glass = ScopeEyepiece::GlassOf(name);
        const ScopeEyepiece::Look look = ScopeEyepiece::LookOf(name);
        _scopeShadowBy = ScopeEyepiece::ShadowBy(look);
        _scopeMoveBy = ScopeEyepiece::MoveBy(look);
        _scopeRadius = found.radius;
        _scopeEyepiece = found.centre - Vector3(0, ScopeEyepiece::LensDropOf(name), 0);
        _scopeGlass = glass;
        _scopeRing = ScopeEyepiece::Ring(glass, found);
    };
    bool named = false;
    for (int i = 0; i < shape->NNamedSel() && _scopeRadius <= 0; i++)
    {
        const NamedSelection& sel = shape->NamedSel(i);
        RString name = sel.Name();
        name.Lower();
        bool fitted = ScopeEyepiece::IsScope(name);
        named = named || fitted;
        for (int p = 0; fitted && parts && p < parts->GetSize() && p < _partHidden.Size(); p++)
        {
            fitted = stricmp(RStringB((*parts)[p]), name) != 0 || !_partHidden[p];
        }
        if (!fitted)
        {
            continue;
        }
        std::vector<Vector3> points;
        for (int p = 0; p < sel.Size(); p++)
        {
            points.push_back(shape->Pos(sel[p]));
        }
        ScopeEyepiece::Eyepiece found =
            ScopeEyepiece::Find(points.data(), static_cast<int>(points.size()), _scopeBack);
        if (found.radius <= 0)
        {
            // (an eyepiece turned aside, the CWS's)
            found = ScopeEyepiece::FindTurned(points.data(), static_cast<int>(points.size()), _scopeBack);
        }
        found.shown = ScopeEyepiece::CupOf(name);
        take(found, name);
    }
    // (a sight built into the weapon, the G36's in its carry handle: its eyepiece's middle and
    // a point on its rim marked in the model, "fixed_eyepiece" and "fixed_eyepiece_edge")
    if (_scopeRadius <= 0 && mem->PointIndex("fixed_eyepiece") >= 0 && mem->PointIndex("fixed_eyepiece_edge") >= 0)
    {
        ScopeEyepiece::Eyepiece found;
        found.centre = mem->NamedPosition("fixed_eyepiece");
        found.radius = (mem->NamedPosition("fixed_eyepiece_edge") - found.centre).Size();
        take(found, "fixed");
        return;
    }
    // (the hunting rifle's scope: no part of its own)
    if (_scopeRadius <= 0 && !named)
    {
        std::vector<Vector3> points;
        for (int p = 0; p < shape->NPos(); p++)
        {
            points.push_back(shape->Pos(p));
        }
        take(ScopeEyepiece::FindFixed(points.data(), static_cast<int>(points.size()), _scopeBack,
                                      mem->NamedPosition("usti hlavne").Y()),
             "scope");
    }
    if (_scopeRadius > 0 && mem->PointIndex("eyepiece") >= 0)
    {
        _scopeEyepiece = mem->NamedPosition("eyepiece");
    }
}

// Binoculars' rear (the scopes' eyepiece's like): where they are before the eye. A laser
// device's one eyepiece shows the picture as a scope's does, of the 10x40s' look.
void WeaponType::FindBinocularRear() const
{
    _binocularAcross = 0;
    if (!IsBinocular() || !_model || _model->NLevels() <= 0)
    {
        return;
    }
    const Shape* shape = _model->LevelOpaque(0);
    if (!shape)
    {
        return;
    }
    std::vector<Vector3> points;
    for (int p = 0; p < shape->NPos(); p++)
    {
        points.push_back(shape->Pos(p));
    }
    const ScopeEyepiece::BinocularRear rear =
        ScopeEyepiece::FindBinocularRear(points.data(), static_cast<int>(points.size()));
    _binocularRear = rear.centre;
    _binocularAcross = rear.across;
    if (_opticsMonocular)
    {
        _scopeGlass = ScopeEyepiece::GlassOf("");
        _scopeShadowBy = ScopeEyepiece::ShadowBy(ScopeEyepiece::LookOf(""));
        _scopeMoveBy = ScopeEyepiece::MoveBy(ScopeEyepiece::LookOf(""));
    }
}

void WeaponType::DeinitShape() const
{
    _model.Free();
    _modelCollapsed.Free();
    _animFire.Deinit();
    _revolving.Deinit();
    for (int i = 0; i < _parts.Size(); i++)
    {
        _parts[i].Deinit();
    }
    _parts.Clear();
    _partHidden.Clear();
    _heatShieldFound = -1;
    _partKind.Clear();
    _partMode.Clear();
    _partMagazines.Clear();
    _barrel.Deinit();
    _venturi.Deinit();
    if (_loadCasing)
    {
        _loadCasing->VehicleRelease();
        _loadCasing.Free();
    }
    if (_cartridgeType)
    {
        _cartridgeType->VehicleRelease();
        _cartridgeType.Free();
    }
    if (_launchCasing)
    {
        _launchCasing->VehicleRelease();
        _launchCasing.Free();
    }
    _beltRounds.Clear();
    _beltLinks.Clear();
}

namespace
{
// A loaded weapon's reload (loadSequence), by its progress 0 to 1: the venturi
// swung open (to LoadOpened), the spent case slid out (LoadEjectFrom to
// LoadEjectTo), the new round through its places 1 to 4 (from LoadRoundFrom,
// LoadRoundEach apart), seated in the last (LoadSeat), the venturi swung shut
// (from LoadClosing)
constexpr float LoadOpened = 0.12f;
constexpr float LoadEjectFrom = 0.15f;
constexpr float LoadEjectTo = 0.35f;
constexpr float LoadRoundFrom = 0.35f;
constexpr float LoadRoundEach = 0.12f;
constexpr int LoadSeat = 4;
constexpr float LoadClosing = 0.8f;

// the new round's place (1 to LoadSeat; 0: not yet in)
int LoadRoundPlace(float p)
{
    if (p < LoadRoundFrom)
    {
        return 0;
    }
    return std::min(LoadSeat, 1 + static_cast<int>((p - LoadRoundFrom) / LoadRoundEach));
}

// how far open the venturi is (0 shut, 1 open)
float LoadVenturiOpen(float p)
{
    if (p < 0 || p >= 1)
    {
        return 0;
    }
    if (p < LoadOpened)
    {
        return p / LoadOpened;
    }
    if (p < LoadClosing)
    {
        return 1;
    }
    return (1 - p) / (1 - LoadClosing);
}
} // namespace

float WeaponType::LoadEjectProgress()
{
    return LoadEjectFrom;
}

void WeaponType::AnimateLoad(LODShape* shape, int level, float progress) const
{
    if (!_loadSequence || !shape)
    {
        return;
    }
    // (always: a shut venturi and the case in place put the model back)
    if (_venturi.GetSelection(level) >= 0)
    {
        _venturi.Rotate(shape, _venturiAngle * LoadVenturiOpen(progress), level);
    }
    if (_casingPart >= 0 && _casingPart < _parts.Size() && _parts[_casingPart].GetSelection(level) >= 0)
    {
        const float out = progress >= LoadEjectFrom && progress < LoadEjectTo
                              ? (progress - LoadEjectFrom) / (LoadEjectTo - LoadEjectFrom)
                              : 0.0f;
        _parts[_casingPart].Transform(shape, Matrix4(MTranslation, _casingOut * out), level);
    }
    // the new round slid from its first place through the others into its seat
    if (_loadFramesValid && _seatPart >= 0 && _seatPart < _parts.Size() &&
        _parts[_seatPart].GetSelection(level) >= 0)
    {
        // a place's frame: its origin, its axes from the points along them
        auto frameOf = [](const Vector3& o, const Vector3& x, const Vector3& y)
        {
            const Vector3 aside = (x - o).Normalized();
            Vector3 up = y - o;
            up = (up - aside * (up * aside)).Normalized();
            Matrix4 m(MIdentity);
            m.SetDirectionAside(aside);
            m.SetDirectionUp(up);
            m.SetDirection(aside.CrossProduct(up));
            m.SetPosition(o);
            return m;
        };
        const float span = LoadRoundEach * (LoadSeat - 1);
        const float along = progress >= LoadRoundFrom && progress < 1
                                ? std::clamp((progress - LoadRoundFrom) / span, 0.0f, 1.0f) * (LoadSeat - 1)
                                : static_cast<float>(LoadSeat - 1);
        const int from = std::min(static_cast<int>(along), LoadSeat - 2);
        const float f = along - from;
        Vector3 at[3];
        for (int k = 0; k < 3; k++)
        {
            at[k] = _loadFrames[from][k] + (_loadFrames[from + 1][k] - _loadFrames[from][k]) * f;
        }
        const Matrix4 seat =
            frameOf(_loadFrames[LoadSeat - 1][0], _loadFrames[LoadSeat - 1][1], _loadFrames[LoadSeat - 1][2]);
        const Matrix4 now = frameOf(at[0], at[1], at[2]);
        _parts[_seatPart].Transform(shape, now * seat.InverseGeneral(), level);
    }
}

// the magazine whose part shows: the one loaded, if a part is it; else the
// weapon's own (an empty weapon, or another weapon's magazine in it)
RString WeaponType::ShownMagazine(const RString& loaded) const
{
    RString shown = ";" + loaded + ";";
    bool loadedHasPart = false;
    for (int i = 0; i < _partMagazines.Size() && loaded.GetLength() > 0; i++)
    {
        loadedHasPart = loadedHasPart || strstr(_partMagazines[i], shown) != nullptr;
    }
    if (!loadedHasPart && _muzzles.Size() > 0 && _muzzles[0]->_typicalMagazine)
    {
        RString own = RString(_muzzles[0]->_typicalMagazine->GetName());
        own.Lower();
        shown = ";" + own + ";";
    }
    return shown;
}

void WeaponType::ShowParts(const PartState& state) const
{
    if (!_model)
    {
        return;
    }
    // (a gun picked or come by after the mission loaded missed ShapeBank::OptimizeAll:
    // without its buffers the processor draws it, and its covers hang still)
    if (!_buffered)
    {
        _buffered = true;
        for (LODShapeWithShadow* model : {_model.GetRef(), _modelCollapsed.GetRef()})
        {
            if (model && !model->HasVBuffer())
            {
                model->OptimizeRendering();
            }
        }
    }
    const RString shown = ShownMagazine(state.magazine);
    // a charging handle: pulled back at the reload's start, the magazine out
    // only after it is (ChargingMagazineOut of the reload's animation) and in
    // again before its end, when the handle goes forward
    constexpr float ChargingMagazineOut = 0.15f, ChargingMagazineIn = 0.85f;
    bool charging = false;
    for (int i = 0; i < _partKind.Size(); i++)
    {
        charging = charging || _partKind[i] == PartChargingForward;
    }
    const bool magazineOut =
        state.magazineByHand ? state.magazineAway :
        state.reloading && (!charging || state.reloadPhase < 0 ||
                            (state.reloadPhase >= ChargingMagazineOut && state.reloadPhase < ChargingMagazineIn));
    for (int i = 0; i < _parts.Size(); i++)
    {
        const bool otherMagazine =
            _partMagazines[i].GetLength() > 0 && strstr(_partMagazines[i], shown) == nullptr;
        for (int level = 0; level < _model->NLevels(); level++)
        {
            const int kind = _partKind[i];
            const bool off = (kind == PartBipodFolded && state.bipodOpen) ||
                             (kind == PartBipodOpen && !state.bipodOpen) ||
                             (kind == PartPouch && (state.beltByHand ? !state.boxShown : state.reloading)) ||
                             (kind == PartAmmoBox &&
                              (state.foreignMagazine || (state.beltByHand ? !state.boxShown : state.reloading))) ||
                             (kind == PartSpareMagazine && (!state.foreignMagazine || state.reloading)) ||
                             ((kind == PartMagazine || kind == PartMagazineFirst || kind == PartMagazineSecond) &&
                              magazineOut) ||
                             (kind == PartMagazineFirst && state.magazineFlipped) ||
                             (kind == PartMagazineSecond && !state.magazineFlipped) ||
                             (kind == PartChargingForward && (state.cockingBack >= 0 ? state.cockingBack > 0 || state.cockingOpen : state.reloading)) ||
                             (kind == PartChargingOpen && (state.cockingBack != 0 || !state.cockingOpen)) ||
                             (kind == PartBeltTab && !state.tabShown) ||
                             (kind == PartChargingRear && (state.cockingBack >= 0 ? state.cockingBack == 0 : !state.reloading)) ||
                             (kind == PartModeSwitch && state.mode.GetLength() > 0 && stricmp(state.mode, _partMode[i]) != 0) ||
                             ((kind == PartLaunchRound || kind == PartRifleGrenade) && !state.launchRound) ||
                             (kind == PartLaunchCase && !state.launchCase) ||
                             (kind == PartLinkPort && !state.portOpen) ||
                             (kind < 0 && (state.beltByHand ? !state.link[-kind].shown
                                                            : -kind > state.links ||
                                                                  -kind + state.linksFallen > _beltLinks.Size() + 0.5f)) ||
                             (kind > PartRound && state.beltByHand && kind <= PartRound + BeltReload::Most &&
                              !state.rounds[kind - PartRound].shown) ||
                             (kind > PartRound && !state.beltByHand &&
                              (state.foreignMagazine || (state.ammo >= 0 && state.ammo < kind - PartRound)));
            if (_loadSequence)
            {
                // a loaded weapon's reload's stages (LoadStage)
                const float p = state.loadProgress;
                const bool loading = p >= 0 && p < 1;
                bool hide = false;
                if (kind == PartVenturiOpen)
                {
                    hide = true; // (the closed one turned open instead)
                }
                else if (kind == PartCasing)
                {
                    // the spent case in the tube from the shot until the venturi is
                    // open; then thrown out as a thing of its own (Man), or slid out
                    const bool inTube = loading ? p < LoadEjectFrom : state.ammo == 0;
                    const bool sliding = _loadCasing.GetRef() == nullptr && loading && p >= LoadEjectFrom && p < LoadEjectTo;
                    hide = !inTube && !sliding;
                }
                else if (kind > PartRound)
                {
                    // the new round in its place, the last its seat: there loaded
                    const int place = kind - PartRound;
                    hide = loading ? LoadRoundPlace(p) != place : !(place == LoadSeat && state.ammo > 0);
                    // (with its places known, the seated round alone, slid through
                    // them from the first: AnimateLoad)
                    if (_loadFramesValid)
                    {
                        hide = place != LoadSeat || (loading ? p < LoadRoundFrom : state.ammo <= 0);
                    }
                }
                if (_partHidden[i] || hide)
                {
                    _parts[i].Hide(_model, level);
                }
                else
                {
                    _parts[i].Unhide(_model, level);
                }
                continue;
            }
            if (_partHidden[i] || off || otherMagazine)
            {
                _parts[i].Hide(_model, level);
            }
            else
            {
                _parts[i].Unhide(_model, level);
            }
        }
    }
    MoveLauncher(state);
    MovePump(state);
    MoveBelt(state);
    // a loaded weapon's venturi and spent case, as far as its reload is
    for (int level = 0; _loadSequence && level < _model->NLevels(); level++)
    {
        AnimateLoad(_model, level, state.loadProgress);
    }
}

bool WeaponType::HeatShielded() const
{
    if (_heatShieldFound >= 0)
    {
        return _heatShieldFound > 0;
    }
    if (!_model || !_parClass)
    {
        return false; // (not loaded yet: asked again once it is)
    }
    _heatShieldFound = 0;
    const Shape* shape = _model->LevelOpaque(0);
    if (!shape)
    {
        return false;
    }
    const ParamEntry* parts = _parClass->FindEntry("partSelections");
    for (int i = 0; i < shape->NNamedSel() && _heatShieldFound == 0; i++)
    {
        RString name = shape->NamedSel(i).Name();
        name.Lower();
        const char* s = name;
        if (!strstr(s, "heatshield") && !strstr(s, "heat_shield") && !strstr(s, "m60_barrel_standard"))
        {
            continue;
        }
        bool shown = true;
        for (int p = 0; parts && p < parts->GetSize() && p < _partHidden.Size(); p++)
        {
            shown = shown && (stricmp(RStringB((*parts)[p]), name) != 0 || !_partHidden[p]);
        }
        _heatShieldFound = shown ? 1 : 0;
    }
    return _heatShieldFound > 0;
}

const WeaponHold::Stock& WeaponType::HeldStock() const
{
    if (!_stockFound && _model && _boltHandleBack.SquareSize() > 0.5f)
    {
        _stockFound = true;
        // (a grip of its own there: the hand round it, as round a foregrip)
        if (_stockGripPoint.GetLength() > 0 && _model->MemoryPointExists(_stockGripPoint))
        {
            _stock.found = _stock.grip = true;
            _stock.under = _model->MemoryPoint(_stockGripPoint);
            return _stock;
        }
        if (_model->MemoryPointExists("understock"))
        {
            _stock.found = true;
            _stock.under = _model->MemoryPoint("understock") + VUp * (WeaponHold::HandHalf + _underStockRaise);
            return _stock;
        }
        Shape* shape = _model->Level(0);
        shape->SaveOriginalPos();
        std::vector<Vector3> points;
        for (int i = 0; i < shape->NPos(); i++)
        {
            points.push_back(shape->OrigPos(i));
        }
        _stock = WeaponHold::FindStock(points.data(), static_cast<int>(points.size()), _boltHandleBack);
    }
    return _stock;
}

void WeaponType::FindPalmRest() const
{
    if (_palmFound)
    {
        return;
    }
    _palmFound = true;
    Shape* shape = _model && _model->NLevels() > 0 ? _model->Level(0) : nullptr;
    Shape* mem = _model ? _model->MemoryLevel() : nullptr;
    if (!shape || _boltHandleBack.SquareSize() < 0.5f)
    {
        return;
    }
    const Vector3 back = _boltHandleBack, right = back.CrossProduct(VUp);
    _palmSide = mem && mem->PointIndex("usti hlavne") >= 0 ? mem->NamedPosition("usti hlavne").DotProduct(right) : 0;
    {
        RString model = _model->GetName();
        model.Lower();
        _palmLower = strstr(model, "asval") || strstr(model, "vss") ? PalmRest::SilencedLower : 0.0f;
        const char* file = std::max(strrchr(model, '\\'), strrchr(model, '/'));
        file = file ? file + 1 : (const char*)model;
        _palmOut = !strncmp(file, "m4", 2) || !strncmp(file, "m16", 3) ? PalmRest::ShieldOut : 0.0f;
    }
    // (what is not under the hand: parts it is not fitted with, magazines, bipods, sights,
    // the muzzle flash; and for the rifle's own, its launcher)
    std::vector<char> off(shape->NPos(), 0), launcher(shape->NPos(), 0);
    for (int i = 0; i < shape->NNamedSel(); i++)
    {
        const NamedSelection& sel = shape->NamedSel(i);
        RString name = sel.Name();
        name.Lower();
        const char* n = name;
        bool hidden = false;
        for (int p = 0; p < _parts.Size() && p < _partHidden.Size(); p++)
        {
            hidden = hidden || (_partHidden[p] && _parts[p].GetSelection(0) == i);
        }
        // (a folded bipod under the fore-end is under the hand too, as a launcher is: 12-26, the M82's
        // hand went through it; one folded out is not)
        const bool folded = strncmp(n, "bipod", 5) == 0 && !strstr(n, "open");
        const bool skip = hidden || strncmp(n, "magazine", 8) == 0 || strncmp(n, "emergencymag", 12) == 0 ||
                          (strncmp(n, "bipod", 5) == 0 && !folded) || strncmp(n, "att_optic", 9) == 0 ||
                          strncmp(n, "sight_", 6) == 0 || strstr(n, "zasleh") != nullptr;
        const bool gl = strstr(n, "m203") || strstr(n, "ag36") || strstr(n, "gp25") || strstr(n, "launcher") || folded;
        for (int v = 0; v < sel.Size(); v++)
        {
            const int at = sel[v];
            if (at >= 0 && at < shape->NPos())
            {
                off[at] = off[at] || skip;
                launcher[at] = launcher[at] || gl;
            }
        }
    }
    std::vector<std::vector<Vector3>> bare, fitted;
    float from = 1e9f, to = -1e9f;
    for (Offset o = shape->BeginFaces(), e = shape->EndFaces(); o < e; shape->NextFace(o))
    {
        const Poly& face = shape->Face(o);
        std::vector<Vector3> ring;
        bool skip = face.N() < 3, gl = false;
        for (int v = 0; v < face.N() && !skip; v++)
        {
            const int at = face.GetVertex(v);
            skip = at < 0 || at >= shape->NPos() || off[at];
            if (!skip)
            {
                gl = gl || launcher[at];
                ring.push_back(shape->Pos(at));
                from = std::min(from, ring.back().DotProduct(back));
                to = std::max(to, ring.back().DotProduct(back));
            }
        }
        if (!skip)
        {
            if (!gl)
            {
                bare.push_back(ring);
            }
            fitted.push_back(std::move(ring));
        }
    }
    if (from < to)
    {
        _palmBare = PalmRest::Make(bare, back, _palmSide, from, to);
        _palmFitted = PalmRest::Make(fitted, back, _palmSide, from, to);
    }
}

void WeaponType::FindFeedCover() const
{
    if (_beltFound || !_model)
    {
        return;
    }
    _beltFound = true;
    _hasFeedCover = false;
    // (the HK21's: no bolt handle, its charging handle in front, the belt's tab)
    bool tab = false;
    for (int i = 0; i < _parts.Size(); i++)
    {
        tab = tab || (_partKind[i] == PartBeltTab && _parts[i].GetSelection(0) >= 0);
    }
    _beltHk = tab && _hasCocking && !_hasBoltHandle;
    if (_boltHandleBack.SquareSize() < 0.5f || (!_hasBoltHandle && !_beltHk) ||
        !_model->MemoryPointExists("feedcover_hinge"))
    {
        return;
    }
    BeltReload::Place place;
    place.back = _boltHandleBack;
    place.tip = _boltHandleTip;
    place.upright = _boltHandleUpright;
    place.hinge = _model->MemoryPoint("feedcover_hinge");
    const Vector3 right = place.back.CrossProduct(VUp);
    // a part's reach: forward to back, down to up, left to right
    auto reachOf = [&](int kind, Vector3& low, Vector3& high)
    {
        low = Vector3(1e6f, 1e6f, 1e6f), high = -low;
        for (int i = 0; i < _parts.Size(); i++)
        {
            if (_partKind[i] != kind || _parts[i].GetSelection(0) < 0)
            {
                continue;
            }
            Shape* shape = _model->Level(0);
            shape->SaveOriginalPos();
            const NamedSelection& sel = shape->NamedSel(_parts[i].GetSelection(0));
            for (int k = 0; k < sel.Size(); k++)
            {
                const Vector3 p = shape->OrigPos(sel[k]);
                const float at[3] = {p.DotProduct(place.back), p.Y(), p.DotProduct(right)};
                for (int a = 0; a < 3; a++)
                {
                    low[a] = std::min(low[a], at[a]), high[a] = std::max(high[a], at[a]);
                }
            }
        }
        return high[0] >= low[0];
    };
    Vector3 low, high;
    _beltBoxKind = PartPouch;
    if (!reachOf(PartPouch, low, high))
    {
        _beltBoxKind = PartAmmoBox;
        if (!reachOf(PartAmmoBox, low, high))
        {
            return;
        }
    }
    Vector3 middle = (low + high) * 0.5f;
    place.box = place.To(middle[0], middle[1], middle[2]);
    place.boxHalf = (high[2] - low[2]) / 2;
    const float boxFront = low[0];
    place.boxLow = low[1];
    if (!reachOf(PartFeedCover, low, high))
    {
        return;
    }
    // (taken by its left rear corner)
    place.cover = place.To(high[0] - 0.028f, (low[1] + high[1]) / 2 - 0.006f, low[2] + 0.011f);
    // (the HK21's from below, at its rear end; its tab's middle, its handle's ends)
    _beltHkPlace.coverRear = place.To(high[0] - 0.012f, low[1], (low[2] + high[2]) / 2);
    _beltHkPlace.handleFront = _cockingFront;
    _beltHkPlace.handleRear = _cockingRear;
    if (_beltHk)
    {
        Vector3 tabLow, tabHigh;
        if (!reachOf(PartBeltTab, tabLow, tabHigh))
        {
            return;
        }
        _beltHkPlace.tab = place.To((tabLow[0] + tabHigh[0]) / 2, (tabLow[1] + tabHigh[1]) / 2, (tabLow[2] + tabHigh[2]) / 2);
    }
    const float coverRight = high[2];
    place.rounds = 0;
    for (int n = 1; n <= BeltReload::Most && reachOf(PartRound + n, low, high); n++)
    {
        place.rounds = n;
        middle = (low + high) * 0.5f;
        place.round[n] = place.To(middle[0], middle[1], middle[2]);
    }
    if (place.rounds < BeltReload::Least)
    {
        return;
    }
    // a belt from the right, its empty links out of the gun on the left
    place.links = _beltLinks.Size();
    place.fromRight = place.links >= 2 && (place.round[place.rounds] - place.round[1]).DotProduct(right) > 0;
    if (place.fromRight)
    {
        place.boxFront = boxFront;
        place.cover = place.To(place.cover.DotProduct(place.back), place.cover.Y(), coverRight - 0.011f);
        const int last = place.rounds + place.links - 1;
        for (int i = 0; i <= last; i++)
        {
            BeltReload::Spot& spot = place.spot[i];
            spot.axis = -place.back;
            if (i < place.rounds)
            {
                spot.at = place.round[place.rounds - i];
                continue;
            }
            // (a link's: its middle, and the way it is longest)
            Shape* shape = _model->Level(0);
            const int at = _beltLinks[i - place.rounds]->GetSelection(0);
            if (at < 0 || shape->NamedSel(at).Size() == 0)
            {
                return;
            }
            const NamedSelection& sel = shape->NamedSel(at);
            Vector3 sum = VZero;
            for (int k = 0; k < sel.Size(); k++)
            {
                sum += shape->OrigPos(sel[k]);
            }
            spot.at = sum / static_cast<float>(sel.Size());
            spot.axis = place.spot[i - 1].axis;
            for (int turn = 0; turn < 12; turn++)
            {
                Vector3 next = VZero;
                for (int k = 0; k < sel.Size(); k++)
                {
                    const Vector3 v = shape->OrigPos(sel[k]) - spot.at;
                    next += v * v.DotProduct(spot.axis);
                }
                spot.axis = next.SquareSize() > 0 ? next.Normalized() : spot.axis;
            }
        }
        for (int i = 0; i <= last; i++)
        {
            BeltReload::Spot& spot = place.spot[i];
            const Vector3 on = place.spot[std::min(i + 1, last)].at - place.spot[std::max(i - 1, 0)].at;
            spot.out = (on - spot.axis * on.DotProduct(spot.axis)).Normalized();
        }
    }
    if (_feedCoverAngle > 0)
    {
        place.open = _feedCoverAngle * (3.14159265f / 180);
    }
    // (the sight it is fitted with, on the cover, not into the barrel)
    _takesMagazines = false;
    for (int i = 0; i < _parts.Size(); i++)
    {
        const bool there = _parts[i].GetSelection(0) >= 0;
        _takesMagazines = _takesMagazines || (there && _partKind[i] == PartSpareMagazine);
        if (!there || _partKind[i] != PartCoverSight || _partHidden[i] || _beltHk) // (the HK21's on the receiver)
        {
            continue;
        }
        Shape* shape = _model->Level(0);
        const NamedSelection& sel = shape->NamedSel(_parts[i].GetSelection(0));
        for (int k = 0; k < sel.Size(); k++)
        {
            place.open = BeltReload::Opens(place, shape->OrigPos(sel[k]), place.open);
        }
    }
    _beltPlace = place;
    _hasFeedCover = true;
    // (a sight on a bracket hinged beside the cover: its axis along the gun, turned so that
    // its top goes out to the hinge's side, away from the bore)
    _sightSwings = false;
    if (!_swingParts.empty() && _model->MemoryPointExists("sightmounthinge"))
    {
        _sightHinge = _model->MemoryPoint("sightmounthinge");
        const Vector3 along = place.back.Normalized();
        Vector3 out = _sightHinge - place.hinge;
        out = out - along * out.DotProduct(along) - VUp * out.Y();
        if (out.SquareSize() > 1e-8f)
        {
            out = out.Normalized();
            // (a turn about `axis` takes up to up*cos + (axis x up)*sin: out when that is out)
            _sightAxis = along.CrossProduct(VUp).DotProduct(out) > 0 ? along : -along;
            _sightSwings = true;
        }
    }
    _model->AllowAnimation();
}

// (every level, as the launcher's; left alone while nothing of it has moved)
void WeaponType::MoveBelt(const PartState& state) const
{
    if ((!state.beltByHand && !_beltMoved) || !HasFeedCover())
    {
        return;
    }
    _beltMoved = state.beltByHand;
    const Matrix4 cover = BeltReload::Turned(_beltPlace, state.coverAngle);
    for (int i = 0; i < _parts.Size(); i++)
    {
        const int kind = _partKind[i], round = kind - PartRound;
        const bool belt = round > 0 && round <= BeltReload::Most;
        const bool link = kind < 0 && -kind <= BeltReload::Links;
        if (!belt && !link && kind != PartFeedCover && (kind != PartCoverSight || _beltHk) && kind != _beltBoxKind &&
            kind != PartBeltTab)
        {
            continue;
        }
        if (_sightSwings && std::find(_swingParts.begin(), _swingParts.end(), i) != _swingParts.end())
        {
            continue;
        }
        const Matrix4& moved = belt ? state.rounds[round].moved : link ? state.link[-kind].moved : kind == _beltBoxKind ? state.boxMoved : kind == PartBeltTab ? state.tabMoved : cover;
        for (int level = 0; level < _model->NLevels(); level++)
        {
            if (_parts[i].GetSelection(level) >= 0)
            {
                _parts[i].Transform(_model, moved, level);
            }
        }
    }
    if (_sightSwings)
    {
        const float swing = BeltReload::SightSwing(state.coverAngle, _beltPlace.open) * _sightSwingAngle * (3.14159265f / 180);
        const Matrix4 out = BeltReload::TurnedAbout(_sightHinge, _sightAxis, swing);
        for (const int i : _swingParts)
        {
            for (int level = 0; level < _model->NLevels(); level++)
            {
                if (_parts[i].GetSelection(level) >= 0)
                {
                    _parts[i].Transform(_model, out, level);
                }
            }
        }
    }
}

// Its pump, and where the hand is round it: near its rear end, so that the arm
// reaches it.
void WeaponType::FindPump() const
{
    _hasPump = false;
    if (_boltHandleBack.SquareSize() < 0.5f)
    {
        return;
    }
    for (int i = 0; i < _parts.Size() && !_hasPump; i++)
    {
        const int at = _parts[i].GetSelection(0);
        if (_partHidden[i] || at < 0 || _partKind[i] != PartPump)
        {
            continue;
        }
        Shape* shape = _model->Level(0);
        shape->SaveOriginalPos();
        const NamedSelection& sel = shape->NamedSel(at);
        Vector3 low(1e6f, 1e6f, 1e6f), high = -low;
        for (int k = 0; k < sel.Size(); k++)
        {
            const Vector3 p = shape->OrigPos(sel[k]);
            for (int a = 0; a < 3; a++)
            {
                low[a] = std::min(low[a], p[a]), high[a] = std::max(high[a], p[a]);
            }
            _hasPump = true;
        }
        if (_hasPump)
        {
            _pump = (low + high) * 0.5f;
            const float half = fabs((high - low).DotProduct(_boltHandleBack)) / 2;
            _pump += _boltHandleBack * std::max(half - PumpAction::Rear, 0.0f);
            _pumpHalf = (high[1] - low[1]) / 2;
            _model->AllowAnimation();
        }
    }
}

void WeaponType::MovePump(const PartState& state) const
{
    if ((state.pumpBack <= 0 && !_pumpMoved) || !HasPump())
    {
        return;
    }
    _pumpMoved = state.pumpBack > 0;
    const Matrix4 moved(MTranslation, _boltHandleBack * (PumpAction::Travel * state.pumpBack));
    for (int i = 0; i < _parts.Size(); i++)
    {
        for (int level = 0; _partKind[i] == PartPump && level < _model->NLevels(); level++)
        {
            if (_parts[i].GetSelection(level) >= 0)
            {
                _parts[i].Transform(_model, moved, level);
            }
        }
    }
}

bool WeaponType::HasUnderLauncher() const
{
    if (_underLauncher < 0 && _model) // (a rifle grenade is known from the model's parts)
    {
        _underLauncher = FindUnderLauncher() ? 1 : 0;
    }
    return _underLauncher < 0 ? FindUnderLauncher() : _underLauncher > 0;
}

bool WeaponType::FindUnderLauncher() const
{
    if (_muzzles.Size() < 2 || !_muzzles[1] || !_muzzles[1]->_parClass)
    {
        return false;
    }
    const ParamEntry& second = *_muzzles[1]->_parClass;
    if (stricmp(second.GetName(), "M203Muzzle") == 0)
    {
        return true;
    }
    if (_hasRifleGrenade || (_muzzles[0] && _muzzles[0]->_parClass && stricmp(_muzzles[0]->_parClass->GetName(), "RiffleMuzzle") == 0))
    {
        return false;
    }
    const ParamEntry* launcher = Pars.FindEntry("CfgWeapons");
    launcher = launcher ? launcher->FindEntry("GrenadeLauncher") : nullptr;
    return launcher && second.IsClass() && launcher->IsClass() &&
           (&second == launcher ||
            static_cast<const ParamClass&>(second).IsDerivedFrom(static_cast<const ParamClass&>(*launcher)));
}

// A GP-25 under it, loaded from its muzzle (the owner 12-26): the middle of the front of its tube,
// from the points of "gp25" (as long as it is shown) at its front, under the rifle's own bore.
Vector3 WeaponType::SlideGrip() const
{
    if (_slideGripFound || !_model)
    {
        return _slideGrip;
    }
    _slideGripFound = true;
    Shape* shape = _model->Level(0);
    int sel = -1;
    for (int i = 0; i < _parts.Size() && i < _partKind.Size(); i++)
    {
        sel = _partKind[i] == PartSlide ? _parts[i].GetSelection(0) : sel;
    }
    if (!shape || sel < 0)
    {
        return _slideGrip;
    }
    const Vector3 back = _boltHandleBack;
    shape->SaveOriginalPos();
    const NamedSelection& points = shape->NamedSel(sel);
    float rear = -1e6f, top = -1e6f;
    for (int k = 0; k < points.Size(); k++)
    {
        rear = std::max(rear, shape->OrigPos(points[k]).DotProduct(back));
    }
    Vector3 sum = VZero;
    int n = 0;
    for (int k = 0; k < points.Size(); k++)
    {
        const Vector3 p = shape->OrigPos(points[k]);
        if (p.DotProduct(back) > rear - 0.025f)
        {
            sum += p, n++, top = std::max(top, p.Y());
        }
    }
    if (n > 0)
    {
        sum = sum / static_cast<float>(n);
        // (1.2 cm in from its back, at its top)
        _slideGrip = sum + back * (rear - 0.012f - sum.DotProduct(back));
        _slideGrip[1] = top;
    }
    if (getenv("GR_HAND_LOG"))
    {
        LOG_INFO(Graphics, "slide grip {}: back {:.2f} {:.2f} {:.2f} grip {:.3f} {:.3f} {:.3f} rear {:.3f} n {}", GetName().Data(),
                 back.X(), back.Y(), back.Z(), _slideGrip.X(), _slideGrip.Y(), _slideGrip.Z(), rear, n);
    }

    return _slideGrip;
}

void WeaponType::FindMuzzleLoader() const
{
    Shape* shape = _model->Level(0);
    Shape* mem = _model->MemoryLevel();
    const int sel = shape ? shape->FindNamedSel("gp25") : -1;
    if (sel < 0 || !HasUnderLauncher())
    {
        return;
    }
    for (int i = 0; i < _parts.Size() && i < _partHidden.Size(); i++)
    {
        if (_partHidden[i] && _parts[i].GetSelection(0) == sel)
        {
            return;
        }
    }
    const Vector3 back = _boltHandleBack;
    const float bore = mem && mem->PointIndex("usti hlavne") >= 0 ? mem->NamedPosition("usti hlavne").Y() : 1e6f;
    shape->SaveOriginalPos();
    const NamedSelection& points = shape->NamedSel(sel);
    float front = 1e6f;
    for (int k = 0; k < points.Size(); k++)
    {
        const Vector3 p = shape->OrigPos(points[k]);
        if (p.Y() < bore - 0.02f)
        {
            front = std::min(front, p.DotProduct(back));
        }
    }
    Vector3 sum = VZero;
    int n = 0;
    for (int k = 0; k < points.Size(); k++)
    {
        const Vector3 p = shape->OrigPos(points[k]);
        if (p.Y() < bore - 0.02f && p.DotProduct(back) < front + 0.02f)
        {
            sum += p;
            n++;
        }
    }
    if (n == 0)
    {
        return;
    }
    sum = sum / static_cast<float>(n);
    _launchMuzzle = true;
    _launchFront = sum + back * (front - sum.DotProduct(back));
    // (its grip and trigger under its rear: the lowest 3 cm of its last 6)
    float rear = -1e6f, lowest = 1e6f;
    for (int k = 0; k < points.Size(); k++)
    {
        rear = std::max(rear, shape->OrigPos(points[k]).DotProduct(back));
    }
    for (int k = 0; k < points.Size(); k++)
    {
        const Vector3 p = shape->OrigPos(points[k]);
        lowest = p.DotProduct(back) > rear - 0.06f ? std::min(lowest, p.Y()) : lowest;
    }
    Vector3 grip = VZero;
    int m = 0;
    for (int k = 0; k < points.Size(); k++)
    {
        const Vector3 p = shape->OrigPos(points[k]);
        if (p.DotProduct(back) > rear - 0.06f && p.Y() < lowest + 0.03f)
        {
            grip += p;
            m++;
        }
    }
    // (its trigger is ahead of that: 12-26, the hand sat behind it, at the magazine)
    _launchGrip = (m > 0 ? grip / static_cast<float>(m) : _launchFront) - back * 0.04f;
}

void WeaponType::FindLauncher() const
{
    if (_launcherFound || !_model)
    {
        return;
    }
    _launcherFound = true;
    _hasLauncher = false;
    if (_boltHandleBack.SquareSize() < 0.5f)
    {
        return;
    }
    const Vector3 back = _boltHandleBack, side = VUp.CrossProduct(back);
    // a part's reach: forward to back, down to up, across
    auto reachOf = [&](int kind, Vector3& low, Vector3& high)
    {
        low = Vector3(1e6f, 1e6f, 1e6f), high = -low;
        for (int i = 0; i < _parts.Size(); i++)
        {
            if (_partKind[i] != kind || _partHidden[i] || _parts[i].GetSelection(0) < 0)
            {
                continue;
            }
            Shape* shape = _model->Level(0);
            shape->SaveOriginalPos();
            const NamedSelection& sel = shape->NamedSel(_parts[i].GetSelection(0));
            for (int k = 0; k < sel.Size(); k++)
            {
                const Vector3 p = shape->OrigPos(sel[k]);
                const float at[3] = {p.DotProduct(back), p.Y(), p.DotProduct(side)};
                for (int a = 0; a < 3; a++)
                {
                    low[a] = std::min(low[a], at[a]), high[a] = std::max(high[a], at[a]);
                }
            }
        }
        return high[0] >= low[0];
    };
    auto point = [&](float along, float height, float across)
    { return back * along + Vector3(0, height, 0) + side * across; };
    Vector3 low, high;
    if (!reachOf(PartLaunchBarrel, low, high))
    {
        FindMuzzleLoader();
        return;
    }
    _hasLauncher = true;
    const float across = (low[2] + high[2]) / 2, height = (low[1] + high[1]) / 2;
    _launchRear = point(high[0], height, across);
    // (held near the breech: as far as his arm goes)
    _launchHold = point(high[0] - (high[0] - low[0]) * 0.1f, low[1], across);
    _launchRound = point(high[0] - 0.033f, height, across);
    if (reachOf(PartLaunchRound, low, high))
    {
        _launchRound = point((low[0] + high[0]) / 2, (low[1] + high[1]) / 2, (low[2] + high[2]) / 2);
    }
    if (reachOf(PartLaunchSight, low, high))
    {
        _launchHinge = point((low[0] + high[0]) / 2, low[1], (low[2] + high[2]) / 2);
    }
    _launchSwings = _model->MemoryPointExists("launcher_pivot");
    _launchPivot = _launchSwings ? Vector3(_model->MemoryPoint("launcher_pivot")) : VZero;
}

Matrix4 WeaponType::LauncherOpened(float slid) const
{
    if (!_launchSwings)
    {
        return Matrix4(MTranslation, -_boltHandleBack * slid);
    }
    DoubleMagazine::Move swing; // (to the left: VUp x back, as LauncherReload::Opened)
    swing.turns = true;
    swing.from = swing.to = _launchPivot;
    swing.axis = VUp;
    swing.angle = LauncherReload::SwingAngle;
    return swing.At(std::clamp(slid / LauncherReload::Travel, 0.0f, 1.0f));
}

// (every time: the model is shared, and as modelled its sight stands up)
void WeaponType::MoveLauncher(const PartState& state) const
{
    if (!HasLauncher())
    {
        return;
    }
    const Matrix4 slid = LauncherOpened(state.launchSlid);
    DoubleMagazine::Move fold; // (its top forward, down onto its base)
    fold.turns = true;
    fold.from = _launchHinge;
    fold.to = _launchHinge + VUp * 0.008f; // (the base's floor is above the hinge)
    fold.axis = VUp.CrossProduct(_boltHandleBack);
    fold.angle = -H_PI / 2;
    const Matrix4 sight = fold.At(1 - state.launchSight);
    for (int i = 0; i < _parts.Size(); i++)
    {
        const int kind = _partKind[i];
        if (_partHidden[i] || (kind != PartLaunchBarrel && kind != PartLaunchSight && kind != PartLaunchRound))
        {
            continue;
        }
        const Matrix4& moved = kind == PartLaunchBarrel ? slid
                               : kind == PartLaunchSight ? sight
                                                         : state.launchRoundMoved;
        for (int level = 0; level < _model->NLevels(); level++)
        {
            if (_parts[i].GetSelection(level) >= 0)
            {
                _parts[i].Transform(_model, moved, level);
            }
        }
    }
}

bool WeaponType::HasMagazinePart() const
{
    for (int i = 0; i < _parts.Size(); i++)
    {
        if (!_partHidden[i] && (_partKind[i] == PartMagazine || _partKind[i] == PartMagazineFirst))
        {
            return true;
        }
    }
    return false;
}

void WeaponType::ShiftMagazine(LODShape* shape, int level, const Matrix4& moved) const
{
    const bool shift = moved.Position().SquareSize() > 0 || moved.DirectionUp().Distance2(VUp) > 1e-8f ||
                       moved.Direction().Distance2(VForward) > 1e-8f;
    if (!shift && !_magazineShifted)
    {
        return;
    }
    _magazineShifted = true; // (another level may still be out of place: from now on always set)
    for (int i = 0; i < _parts.Size(); i++)
    {
        const int kind = _partKind[i];
        if ((kind == PartMagazine || kind == PartMagazineFirst || kind == PartMagazineSecond) &&
            _parts[i].GetSelection(level) >= 0)
        {
            _parts[i].Transform(shape, moved, level);
        }
    }
}

void WeaponType::ShiftBoltHandle(LODShape* shape, int level, float pulled) const
{
    if (pulled <= 0 && !_boltHandleShifted)
    {
        return;
    }
    _boltHandleShifted = true; // (as the magazine's)
    for (int i = 0; i < _parts.Size(); i++)
    {
        if (_partKind[i] == PartBoltHandle && _parts[i].GetSelection(level) >= 0)
        {
            Matrix4 moved = MIdentity;
            moved.SetPosition(_boltHandleBack * pulled);
            _parts[i].Transform(shape, moved, level);
        }
    }
}

void WeaponType::PoseAction(LODShape* shape, int level, float slide, float hammer, float selector) const
{
    if (!_hasSlide && !_hasHammer && !_hasSelector)
    {
        return;
    }
    for (int i = 0; i < _parts.Size(); i++)
    {
        const int kind = _partKind[i];
        if ((kind != PartSlide && kind != PartHammer && kind != PartSelector && kind != PartPistolBarrel) ||
            _parts[i].GetSelection(level) < 0)
        {
            continue;
        }
        // (always: another man's may have it otherwise)
        Matrix4 moved = MIdentity;
        if (kind == PartSlide)
        {
            moved.SetPosition(_boltHandleBack * slide);
        }
        else if (kind == PartHammer && _hasHammer)
        {
            moved = PistolAction::Turn(_boltHandleBack, _hammerAxis, hammer);
        }
        else if (kind == PartSelector && _hasSelector)
        {
            moved = PistolAction::Turn(_boltHandleBack, _selectorAxis, selector);
        }
        else if (kind == PartPistolBarrel && _hasBarrelTilt)
        {
            moved = PistolAction::Barrel(_boltHandleBack, _barrelPivot, slide);
        }
        _parts[i].Transform(shape, moved, level);
    }
}

void WeaponType::PoseRifleAction(LODShape* shape, int level, float back, float open, float handle) const
{
    for (int i = 0; i < _parts.Size(); i++)
    {
        // (always: another man's may have it otherwise)
        if (_parts[i].GetSelection(level) < 0)
        {
            continue;
        }
        if (_boltAlone && _partKind[i] == PartBolt)
        {
            _parts[i].Transform(shape, Matrix4(MTranslation, _boltHandleBack * back), level);
        }
        else if (_hasDustCover && _partKind[i] == PartDustCover)
        {
            _parts[i].Transform(shape, RifleAction::Cover(_boltHandleBack, _dustCoverAxis, open), level);
        }
        else if (_hasChargingHandle && _partKind[i] == PartChargingHandle)
        {
            _parts[i].Transform(shape, Matrix4(MTranslation, _boltHandleBack * handle), level);
        }
    }
}

void WeaponType::DrawCocking(LODShape* shape, int level, float drawn) const
{
    if (drawn <= 0 && !_cockingDrawn)
    {
        return;
    }
    _cockingDrawn = true; // (as the magazine's)
    const Matrix4 moved(MTranslation, _boltHandleBack * drawn);
    for (int i = 0; i < _parts.Size(); i++)
    {
        if ((_partKind[i] == PartChargingForward || _partKind[i] == PartChargingOpen) &&
            _parts[i].GetSelection(level) >= 0)
        {
            _parts[i].Transform(shape, moved, level);
        }
    }
}

void WeaponType::TurnBolt(LODShape* shape, int level, const Matrix4& moved, const Matrix4& slid) const
{
    const bool turned = moved.Position().SquareSize() > 0 || moved.DirectionUp().Distance2(VUp) > 1e-8f;
    if (!turned && !_boltTurned)
    {
        return;
    }
    _boltTurned = true; // (as the magazine's)
    for (int i = 0; i < _parts.Size(); i++)
    {
        if (_partKind[i] == PartBolt && _parts[i].GetSelection(level) >= 0)
        {
            _parts[i].Transform(shape, moved, level);
        }
        else if (_partKind[i] == PartBoltSlide && _parts[i].GetSelection(level) >= 0)
        {
            _parts[i].Transform(shape, slid, level);
        }
    }
}

void WeaponType::FindMagazines() const
{
    if (_magazinesFound || !_model)
    {
        return;
    }
    _magazinesFound = true;
    std::vector<Vector3> points[2]; // (the magazine it has, a double one's first; a double one's second)
    // (a double one before any other it can take: the RPK's drum is listed first)
    bool isDouble = false;
    for (int i = 0; i < _parts.Size(); i++)
    {
        isDouble = isDouble || (!_partHidden[i] && _partKind[i] == PartMagazineFirst && _parts[i].GetSelection(0) >= 0);
    }
    for (int i = 0; i < _parts.Size(); i++)
    {
        const int which = _partHidden[i]                        ? -1
                          : _partKind[i] == PartMagazineSecond ? 1
                          : _partKind[i] == PartMagazineFirst || (!isDouble && _partKind[i] == PartMagazine) ? 0
                                                                                               : -1;
        if (which < 0 || !points[which].empty() || _parts[i].GetSelection(0) < 0)
        {
            continue;
        }
        Shape* shape = _model->Level(0);
        shape->SaveOriginalPos();
        const NamedSelection& sel = shape->NamedSel(_parts[i].GetSelection(0));
        for (int k = 0; k < sel.Size(); k++)
        {
            points[which].push_back(shape->OrigPos(sel[k]));
        }
    }
    auto holdOf = [&](const std::vector<Vector3>& all, MagazineHold& hold)
    {
        if (all.empty())
        {
            return;
        }
        float foot = all[0].Y();
        for (const Vector3& p : all)
        {
            foot = std::min(foot, p.Y());
        }
        // cut across at the height it is held (a curved one's foot and head
        // stand well forward and back of there)
        // (one in the pistol grip, the right hand round it: by its foot)
        const bool inGrip = _leftHandBack > 0;
        const float height = foot + (inGrip ? 0.004f : MagazineGripHeight);
        Vector3 low(1e6f, height, 1e6f), high(-1e6f, height, -1e6f);
        for (const Vector3& under : all)
        {
            for (const Vector3& over : all)
            {
                if (under.Y() > height || over.Y() <= height)
                {
                    continue;
                }
                const Vector3 cut = under + (over - under) * ((height - under.Y()) / (over.Y() - under.Y()));
                low[0] = std::min(low[0], cut[0]), high[0] = std::max(high[0], cut[0]);
                low[2] = std::min(low[2], cut[2]), high[2] = std::max(high[2], cut[2]);
            }
        }
        if (high[0] >= low[0])
        {
            hold.spot = (low + high) * 0.5f;
            hold.half = (high[2] - low[2]) / 2;
            if (inGrip)
            {
                hold.spot -= Vector3(0, 0.02f, 0);
            }
        }
    };
    holdOf(points[0], _magazineHold[0]);
    holdOf(points[1], _magazineHold[1]);
    // each of those that show with their own magazine loaded
    _partMagazineHold.Resize(_parts.Size());
    for (int i = 0; i < _parts.Size(); i++)
    {
        _partMagazineHold[i] = MagazineHold();
        _partMagazineHold[i].half = -1;
        if (_partHidden[i] || _partKind[i] != PartMagazine || _partMagazines[i].GetLength() == 0 ||
            _parts[i].GetSelection(0) < 0)
        {
            continue;
        }
        Shape* shape = _model->Level(0);
        shape->SaveOriginalPos();
        const NamedSelection& sel = shape->NamedSel(_parts[i].GetSelection(0));
        std::vector<Vector3> all;
        for (int k = 0; k < sel.Size(); k++)
        {
            all.push_back(shape->OrigPos(sel[k]));
        }
        holdOf(all, _partMagazineHold[i]);
    }
    _doubleMagazineMove = DoubleMagazine::Find(points[0], points[1]);
    _hasForegrip = _foregripPoint.GetLength() > 0 && _model->MemoryPointExists(_foregripPoint);
    if (_hasForegrip)
    {
        _foregrip = _model->MemoryPoint(_foregripPoint);
    }
    for (int i = 0; i < _parts.Size() && !_hasForegrip; i++)
    {
        const int at = _parts[i].GetSelection(0);
        if (_partHidden[i] || at < 0 || strnicmp(_model->Level(0)->NamedSel(at).Name(), "att_ub_foregrip", 15) != 0)
        {
            continue;
        }
        Shape* shape = _model->Level(0);
        shape->SaveOriginalPos();
        const NamedSelection& sel = shape->NamedSel(at);
        float foot = 1e6f;
        for (int k = 0; k < sel.Size(); k++)
        {
            foot = std::min(foot, shape->OrigPos(sel[k]).Y());
        }
        Vector3 low(1e6f, 0, 1e6f), high(-1e6f, 0, -1e6f);
        for (int k = 0; k < sel.Size(); k++)
        {
            const Vector3 p = shape->OrigPos(sel[k]);
            if (p.Y() < foot + MagazineGripping::Foregrip::Column)
            {
                low[0] = std::min(low[0], p[0]), high[0] = std::max(high[0], p[0]);
                low[2] = std::min(low[2], p[2]), high[2] = std::max(high[2], p[2]);
                _hasForegrip = true;
            }
        }
        _foregrip = (low + high) * 0.5f;
        _foregrip[1] = foot + MagazineGripping::Foregrip::Height;
    }
    FindPump();
}

const DoubleMagazine::Move& WeaponType::DoubleMagazineMove() const
{
    FindMagazines();
    return _doubleMagazineMove;
}

const WeaponType::MagazineHold& WeaponType::HoldOfMagazine(bool second, const RString& loaded) const
{
    FindMagazines();
    const RString shown = second ? RString() : ShownMagazine(loaded);
    for (int i = 0; !second && i < _partMagazineHold.Size(); i++)
    {
        if (_partMagazineHold[i].half >= 0 && strstr(_partMagazines[i], shown) != nullptr)
        {
            return _partMagazineHold[i];
        }
    }
    return _magazineHold[second ? 1 : 0];
}

// Recoil by the round (docs/WEAPON-TUNING.md, the owner 12-31): the kick up as the round's
// impulse goes, against a 5.56's, rising less than in step (to the 0.6th power) and held
// between 0.55 and 2.5 times; the gun's weight takes its share in KickOf
float WeaponType::RecoilUp() const
{
    if (_recoilImpulse <= 0)
    {
        return 1;
    }
    return std::clamp(std::pow(_recoilImpulse / 5.0f, 0.6f), 0.55f, 2.5f) * _recoilDesignUp;
}

// and the most the aim is thrown to one side (degrees) by each shot: as its impulse goes (the
// Barrett's, 50 N s, 0.8), or its own recoilShiftSide where more; half on an open bipod, or the
// bipod's own
float WeaponType::RecoilSide(bool bipod) const
{
    const float rule = _recoilImpulse > 0 ? 0.0765f * std::pow(_recoilImpulse, 0.6f) * _recoilDesignSide : 0.0f;
    if (bipod)
    {
        return _recoilShiftSideBipodSet ? _recoilShiftSideBipod : std::max(_recoilShiftSide, rule) * 0.5f;
    }
    return std::max(_recoilShiftSide, rule);
}

void WeaponType::KickBarrel(LODShape* shape, int level, float sinceShot) const
{
    if (_barrelRecoil <= 0 || _barrel.GetSelection(level) < 0)
    {
        return;
    }
    // all the way back at the shot, forward again over barrelReturn
    const float back = sinceShot >= 0 && sinceShot < _barrelReturn ? _barrelRecoil * (1 - sinceShot / _barrelReturn) : 0;
    _barrel.Transform(shape, Matrix4(MTranslation, _barrelBack * back), level);
}

void WeaponType::ShiftBelt(LODShape* shape, int level, float sinceShot, const BeltReload::Shots& shots,
                           float fallen) const
{
    if (_beltRounds.Size() < 2)
    {
        return;
    }
    // (quicker than the fastest gun fires: each round in place before the next shot)
    constexpr float BeltPullTime = 0.05f;
    const float progress = sinceShot >= 0 ? sinceShot / BeltPullTime : 1.0f;
    using namespace BeltReload;
    const int rounds = _beltRounds.Size();
    const auto jump = [&](int n, int still, int last)
    { return Vector3(0, Jump(n, still, last, shots), 0); };
    if (HasFeedCover() && _beltPlace.fromRight && _beltPlace.rounds == rounds)
    {
        // (its empty links go with its rounds, out of the gun)
        const float back = progress < 1 ? progress - 1 : 0;
        const auto shift = [&](const Animation* part, int place, float slide, const Vector3& up)
        {
            if (part->GetSelection(level) >= 0)
            {
                part->Transform(shape, Moved(BeltRight::Moved(_beltPlace, place, slide), up), level);
            }
        };
        for (int n = 1; n <= rounds; n++)
        {
            shift(_beltRounds[n - 1], BeltRight::RoundPlace(_beltPlace, n), back, jump(n, StillRounds, rounds));
        }
        for (int n = 1; n <= _beltPlace.links; n++)
        {
            shift(_beltLinks[n - 1], BeltRight::LinkPlace(_beltPlace, n), fallen > 0 ? fallen : back,
                  jump(n, StillLinks, _beltPlace.links));
        }
        return;
    }
    Vector3 up[64];
    for (int n = 1; n <= std::min(rounds, 64); n++)
    {
        up[n - 1] = jump(n, StillRounds, rounds);
    }
    Poseidon::ShiftBelt(shape, level, _beltRounds.Data(), rounds, progress, false, up);
}

void WeaponType::ShapeAddRef() const
{
    if (_shapeRef++ == 0)
    {
        InitShape();
        for (int j = 0; j < _muzzles.Size(); j++)
        {
            MuzzleType* muzzle = _muzzles[j];
            muzzle->InitShape(this);
        }
    }
}

void WeaponType::ShapeRelease() const
{
    if (--_shapeRef == 0)
    {
        DeinitShape();
        for (int j = 0; j < _muzzles.Size(); j++)
        {
            MuzzleType* muzzle = _muzzles[j];
            muzzle->DeinitShape();
        }
    }
}

RStringB WeaponType::GetPictureName() const
{
    return _picName.GetLength() > 0 ? _picName : GetName();
}

bool WeaponType::IsBinocular() const
{
    // (or one used as they are, config binocular: the SOFLAM, the MELIOS)
    return (_weaponType & MaskSlotBinocular) != 0 && (_binocularLike || stricmp(GetName(), "binocular") == 0);
}

// The hand proxies carry any item in the binocular slot. Several classes can
// occupy it at once, so the Binocular takes precedence over the others.
const WeaponType* Poseidon::FindBinocularWeapon(const RefArray<WeaponType>& weapons)
{
    const WeaponType* slotItem = nullptr;
    for (int i = 0; i < weapons.Size(); i++)
    {
        const WeaponType* weapon = weapons[i];
        if (!weapon || (weapon->_weaponType & MaskSlotBinocular) == 0)
        {
            continue;
        }
        if (weapon->IsBinocular())
        {
            return weapon;
        }
        if (!slotItem)
        {
            slotItem = weapon;
        }
    }
    return slotItem;
}

void WeaponType::Init(const char* name)
{
    const ParamEntry& cls = Pars >> "CfgWeapons" >> name;

    _parClass = &cls;

    _scope = cls >> "scopeWeapon";
    _displayName.Bind(cls >> "displayName");
    _weaponType = cls >> "weaponType";
    _picName = cls >> "picture";

    const ParamEntry* entry = cls.FindEntry("shotFromTurret");
    if (entry)
    {
        _shotFromTurret = *entry;
    }
    else
    {
        _shotFromTurret = false;
    }

    RString picture;
    entry = cls.FindEntry("uiPicture");
    if (entry)
    {
        picture = *entry;
    }
    if (picture.GetLength() > 0)
    {
        _picture = GlobLoadTexture(::GetPictureName(picture));
    }

    entry = cls.FindEntry("canDrop");
    if (entry)
    {
        _canDrop = *entry;
    }
    else
    {
        _canDrop = true;
    }

    entry = cls.FindEntry("suppressed");
    _suppressed = entry && static_cast<int>(*entry) != 0;
    entry = cls.FindEntry("autoFirst");
    _autoFirst = entry && static_cast<int>(*entry) != 0;
    entry = cls.FindEntry("recoilAutoCoef");
    _recoilAutoCoef = entry ? static_cast<float>(*entry) : 1.0f;
    entry = cls.FindEntry("handheldSwayCoef");
    _handheldSwayCoef = entry ? static_cast<float>(*entry) : 1.0f;
    entry = cls.FindEntry("proneSwayCoef");
    _proneSwayCoef = entry ? static_cast<float>(*entry) : 1.0f;
    entry = cls.FindEntry("boltMagazine");
    _boltMagazine = entry && static_cast<int>(*entry) != 0;
    entry = cls.FindEntry("boltLift");
    _boltLift = entry ? static_cast<float>(*entry) * (3.14159265f / 180) : 1.5707963f;
    entry = cls.FindEntry("stockHold");
    _stockHold = entry && static_cast<int>(*entry) != 0;
    entry = cls.FindEntry("stockGripPoint");
    _stockGripPoint = entry ? RString(static_cast<RStringB>(*entry)) : RString();
    entry = cls.FindEntry("proneUp");
    _proneUp = entry ? std::clamp(static_cast<float>(*entry), 0.0f, 0.1f) : 0.0f;
    entry = cls.FindEntry("handheldRecoilCoef");
    _handheldRecoilCoef = entry ? static_cast<float>(*entry) : 1.0f;
    entry = cls.FindEntry("slideTravel");
    _slideTravel = entry ? std::clamp(static_cast<float>(*entry), 0.0f, 0.1f) : PistolAction::Travel;
    entry = cls.FindEntry("hammerAngle");
    _hammerAngle = entry ? static_cast<float>(*entry) * H_PI / 180 : 0.0f;
    entry = cls.FindEntry("selectorAngles");
    for (int i = 0; i < PistolAction::Selects; i++)
    {
        _selectorAngles[i] = entry && i < entry->GetSize() ? static_cast<float>((*entry)[i]) * H_PI / 180 : 0.0f;
    }
    entry = cls.FindEntry("clearStoppage");
    _clearStoppage = entry && static_cast<int>(*entry) != 0;
    entry = cls.FindEntry("stoppageRounds");
    _stoppageRounds = entry ? std::max(0.0f, static_cast<float>(*entry)) : 0.0f;
    entry = cls.FindEntry("heatRate");
    _heatRate = entry ? std::clamp(static_cast<float>(*entry), 0.1f, 5.0f) : 1.0f;
    entry = cls.FindEntry("foulRate");
    _foulRate = entry ? std::clamp(static_cast<float>(*entry), 0.1f, 5.0f) : 1.0f;
    entry = cls.FindEntry("cookOffHeat");
    _cookOffHeat = entry ? std::clamp(static_cast<float>(*entry), 0.0f, 5.0f) : 0.0f;
    entry = cls.FindEntry("openBolt");
    _openBolt = entry && static_cast<int>(*entry) != 0;
    entry = cls.FindEntry("feedCoverAngle");
    _feedCoverAngle = entry ? static_cast<float>(*entry) : 0.0f;
    entry = cls.FindEntry("sightSwingAngle");
    _sightSwingAngle = entry ? static_cast<float>(*entry) : 100.0f;
    entry = cls.FindEntry("foregripPoint");
    _foregripPoint = entry ? RString(static_cast<RStringB>(*entry)) : RString();
    entry = cls.FindEntry("foregripLean");
    _foregripLean = entry ? static_cast<float>(*entry) : 0.0f;
    entry = cls.FindEntry("doubleMagazine");
    _doubleMagazine = entry && static_cast<int>(*entry) != 0;
    if (const ParamEntry* sound = cls.FindEntry("boltCatchSound"))
    {
        GetValue(_boltCatchSound, *sound);
    }
    for (auto [name, pars] : {std::pair{"boltOpenSound", &_boltOpenSound}, std::pair{"boltCloseSound", &_boltCloseSound},
                              std::pair{"boltRoundSound", &_boltRoundSound}, std::pair{"selectorSound", &_selectorSound}, std::pair{"beltCockSound", &_beltCockSound},
                              std::pair{"coverOpenSound", &_coverOpenSound}, std::pair{"coverShutSound", &_coverShutSound},
                              std::pair{"beltBoxSound", &_beltBoxSound}, std::pair{"beltLinkSound", &_beltLinkSound},
                              std::pair{"drawSound", &_drawSound}})
    {
        if (const ParamEntry* sound = cls.FindEntry(name))
        {
            GetValue(*pars, *sound);
        }
    }
    entry = cls.FindEntry("laser");
    _laser = entry && static_cast<int>(*entry) != 0;
    entry = cls.FindEntry("binocular");
    _binocularLike = entry && static_cast<int>(*entry) != 0;
    entry = cls.FindEntry("opticsMonocular");
    _opticsMonocular = entry && static_cast<int>(*entry) != 0;
    entry = cls.FindEntry("laserRangeMax");
    _laserRangeMax = entry ? static_cast<float>(*entry) : 0.0f;
    entry = cls.FindEntry("laserReadout");
    if (entry && entry->IsArray() && entry->GetSize() >= 2)
    {
        _laserReadoutAt = (*entry)[0];
        _laserReadoutHeight = (*entry)[1];
    }
    entry = cls.FindEntry("flashlight");
    _flashlight = entry ? std::clamp(static_cast<int>(*entry), 0, 3) : 0;

    entry = cls.FindEntry("dexterity");
    if (entry)
    {
        _dexterity = *entry;
    }
    else
    {
        _dexterity = 1;
    }

    entry = cls.FindEntry("valueWeapon");
    if (entry)
    {
        _value = *entry;
    }
    else
    {
        _value = 1;
    }

    int n = (cls >> "muzzles").GetSize();
    _muzzles.Resize(n);
    for (int i = 0; i < n; i++)
    {
        _muzzles[i] = new MuzzleType();
        RStringB muzzle = (cls >> "muzzles")[i];
        if (stricmp(muzzle, "this") == 0)
        {
            _muzzles[i]->Init(cls, this);
        }
        else
        {
            _muzzles[i]->Init(cls >> muzzle, this);
        }
    }

    if (const ParamEntry* entry = cls.FindEntry("barrelRecoil"))
    {
        _barrelRecoil = *entry;
    }
    if (const ParamEntry* entry = cls.FindEntry("barrelReturn"))
    {
        _barrelReturn = std::max(static_cast<float>(*entry), 0.01f);
    }
    if (const ParamEntry* entry = cls.FindEntry("recoilShiftSide"))
    {
        _recoilShiftSide = *entry;
    }
    if (const ParamEntry* entry = cls.FindEntry("recoilShiftAny"))
    {
        _recoilShiftAny = *entry;
    }
    _recoilShiftSideBipod = _recoilShiftSide * 0.5f;
    for (auto [key, value] : {std::pair{"recoilImpulse", &_recoilImpulse}, std::pair{"recoilDesignUp", &_recoilDesignUp},
                              std::pair{"recoilDesignSide", &_recoilDesignSide}})
    {
        if (const ParamEntry* entry = cls.FindEntry(key))
        {
            *value = *entry;
        }
    }
    _recoilShiftSideBipodSet = cls.FindEntry("recoilShiftSideBipod") != nullptr;
    if (const ParamEntry* entry = cls.FindEntry("recoilShiftSideBipod"))
    {
        _recoilShiftSideBipod = *entry;
    }
    _loadSequence = false;
    if (const ParamEntry* entry = cls.FindEntry("loadSequence"))
    {
        _loadSequence = static_cast<int>(*entry) != 0;
    }
    if (const ParamEntry* entry = cls.FindEntry("venturiAngle"))
    {
        _venturiAngle = *entry;
    }

    WeaponHandling::WeaponTraits traits;
    traits.handGun = (_weaponType & MaskSlotHandGun) != 0;
    // M60 and PK take the primary and secondary slots; they are not launchers
    traits.launcher = (_weaponType & MaskSlotSecondary) != 0 && (_weaponType & MaskSlotPrimary) == 0;
    traits.muzzles = n;
    for (int i = 0; i < n; i++)
    {
        const MuzzleType* muzzle = _muzzles[i];
        if (i == 0 && muzzle->_typicalMagazine)
        {
            traits.magazineAmmo = muzzle->_typicalMagazine->_maxAmmo;
            traits.magazineSlots = GetItemSlotsCount(muzzle->_typicalMagazine->_magazineType);
            traits.initSpeed = muzzle->_typicalMagazine->_initSpeed;
        }
        if (muzzle->_optics && muzzle->_opticsZoomMin < traits.minOpticsZoom)
        {
            traits.minOpticsZoom = muzzle->_opticsZoomMin;
        }
    }
    _handling = WeaponHandling::Classify(traits);
    entry = cls.FindEntry("handling");
    if (entry)
    {
        RStringB handling = *entry;
        WeaponHandling::ParseHandling(handling, _handling);
    }
    // (kilograms, loaded, with its attachments: the gr tool's; else what such a one weighs)
    entry = cls.FindEntry("weight");
    _weight = entry ? static_cast<float>(*entry) : WeaponHandling::TypicalWeight(traits, _handling);
    // (metres its middle is ahead of the pistol grip, loaded; and held by a foregrip)
    entry = cls.FindEntry("balance");
    _balance = entry ? static_cast<float>(*entry) : WeaponHandling::UsualBalance;
    entry = cls.FindEntry("underStockRaise");
    _underStockRaise = entry ? static_cast<float>(*entry) : 0;
    entry = cls.FindEntry("foregrip");
    _steadied = entry && static_cast<int>(*entry) != 0;
    _handheld = (_weaponType & (MaskSlotPrimary | MaskSlotHandGun)) != 0;
    _sightRangeMax = 0;
    if (const ParamEntry* range = cls.FindEntry("sightRangeMax"))
    {
        _sightRangeMax = *range;
    }
    _sightRanges.Clear();
    if (const ParamEntry* ranges = cls.FindEntry("sightRanges"); ranges && ranges->IsArray() && _sightRangeMax > 0)
    {
        for (int i = 0; i < ranges->GetSize(); i++)
        {
            _sightRanges.Add(float((*ranges)[i]));
        }
    }
    _bipod =WeaponHandling::HasBipod(traits, _handling);
    entry = cls.FindEntry("bipod");
    if (entry)
    {
        _bipod = *entry;
    }
    _heavySway = _handling == WeaponHandling::HandlingClass::MachineGun;
    if (const ParamEntry* heavy = cls.FindEntry("heavySway"))
    {
        _heavySway = *heavy;
    }
}

LSError WeaponType::Serialize(ParamArchive& ar)
{
    if (ar.IsSaving())
    {
        RString name = GetName();
        PARAM_CHECK(ar.Serialize("name", name, 1));
    }
    return LSOK;
}

WeaponType* WeaponType::CreateObject(ParamArchive& ar)
{
    RString name;
    if (ar.Serialize("name", name, 1) != LSOK)
    {
        return nullptr;
    }
    if (name.GetLength() == 0)
    {
        return nullptr;
    }
    return WeaponTypes.New(name);
}

DEFINE_FAST_ALLOCATOR(Magazine)

Magazine::Magazine(const MagazineType* type) : _type(const_cast<MagazineType*>(type))
{
    _ammo = 0;
    _reload = 0;
    _reloadMagazine = 0;
    _burstLeft = 0;

    _creator = GetNetworkManager().GetPlayer();
    _id = GWorld->GetMagazineID();
    if (_type)
    {
        _type->AmmoAddRef();
    }
}

Magazine::~Magazine()
{
    if (_type)
    {
        _type->AmmoRelease();
    }
}

Magazine* Magazine::CreateObject(ParamArchive& ar)
{
    MagazineType* type = nullptr;
    RString name;
    if (ar.Serialize("type", name, 1) != LSOK)
    {
        return nullptr;
    }
    if (name.GetLength() > 0)
    {
        type = MagazineTypes.New(name);
    }
    return new Magazine(type);
};

LSError Magazine::Serialize(ParamArchive& ar)
{
    if (ar.IsSaving())
    {
        RString name = _type ? _type->GetName() : "";
        PARAM_CHECK(ar.Serialize("type", name, 1));
    }
    {
        int ammo = _ammo;
        PARAM_CHECK(ar.Serialize("ammo", ammo, 1, 0));
        _ammo = ammo;
    }
    PARAM_CHECK(ar.Serialize("burstLeft", _burstLeft, 1, 0));
    PARAM_CHECK(ar.Serialize("reload", _reload, 1, 0));
    PARAM_CHECK(ar.Serialize("reloadMagazine", _reloadMagazine, 1, 0));
    if (!IS_UNIT_STATUS_BRANCH(ar.GetArVersion()))
    {
        // for SaveStatus / LoadStatus leave id unchanged (avoid collision with existing id)
        PARAM_CHECK(ar.Serialize("creator", _creator, 1, 0));
        PARAM_CHECK(ar.Serialize("id", _id, 1, 0));
    }
    return LSOK;
}

IndicesMagazine::IndicesMagazine()
{
    type = -1;
    ammo = -1;
    burstLeft = -1;
    reload = -1;
    reloadMagazine = -1;
    creator = -1;
    id = -1;
}

void IndicesMagazine::Scan(NetworkMessageFormatBase* format){SCAN(type) SCAN(ammo) SCAN(burstLeft) SCAN(reload)
                                                                 SCAN(reloadMagazine) SCAN(creator) SCAN(id)}

NetworkMessageIndices* GetIndicesMagazine()
{
    return new IndicesMagazine();
}

NetworkMessageFormat& Magazine::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    format.Add("type", NDTString, NCTDefault, DEFVALUE(RString, ""), DOC_MSG("Magazine type"));
    format.Add("ammo", NDTInteger, NCTSmallUnsigned, DEFVALUE(int, 0), DOC_MSG("Ammo count"));
    format.Add("burstLeft", NDTInteger, NCTSmallUnsigned, DEFVALUE(int, 0),
               DOC_MSG("How many shots are there in the burst (auto fired)"));
    format.Add("reload", NDTFloat, NCTNone, DEFVALUE(float, 0), DOC_MSG("Time rest to reload shot"));
    format.Add("reloadMagazine", NDTFloat, NCTNone, DEFVALUE(float, 0), DOC_MSG("Time rest to reload magazine"));
    format.Add("creator", NDTInteger, NCTNone, DEFVALUE(int, 0), DOC_MSG("Network ID of magazine"));
    format.Add("id", NDTInteger, NCTSmallUnsigned, DEFVALUE(int, 0), DOC_MSG("Network ID of magazine"));
    return format;
}

Magazine* Magazine::CreateObject(NetworkMessageContext& ctx)
{
    PoseidonAssert(dynamic_cast<const IndicesMagazine*>(ctx.GetIndices())) const IndicesMagazine* indices =
        static_cast<const IndicesMagazine*>(ctx.GetIndices());

    MagazineType* type = nullptr;
    RString name;
    if (ctx.IdxTransfer(indices->type, name) != TMOK)
    {
        return nullptr;
    }
    if (name.GetLength() > 0)
    {
        type = MagazineTypes.New(name);
    }
    return new Magazine(type);
}

TMError Magazine::TransferMsg(NetworkMessageContext& ctx)
{
    PoseidonAssert(dynamic_cast<const IndicesMagazine*>(ctx.GetIndices())) const IndicesMagazine* indices =
        static_cast<const IndicesMagazine*>(ctx.GetIndices());

    if (ctx.IsSending())
    {
        RString name = _type ? _type->GetName() : "";
        TMCHECK(ctx.IdxTransfer(indices->type, name))
    }
    int ammo = _ammo;
    TMCHECK(ctx.IdxTransfer(indices->ammo, ammo))
    _ammo = ammo;
    ITRANSF(burstLeft)
    ITRANSF(reload)
    ITRANSF(reloadMagazine)
    ITRANSF(creator)
    ITRANSF(id)
    return TMOK;
}

MagazineSlot::MagazineSlot()
{
    _mode = 0;
}

int EntityAIType::AddWeapon(RStringB name)
{
    Ref<WeaponType> weapon = WeaponTypes.New(name);
    return _weapons.Add(weapon);
}

int EntityAIType::AddMagazine(RStringB name)
{
    Ref<MagazineType> magazine = MagazineTypes.New(name);
    return _magazines.Add(magazine);
}

bool EntityAI::FindWeapon(int weapon, int& slot, int& mode) const
{
    slot = 0;
    mode = weapon;
    for (int i = 0; i < _weapons.Size(); i++)
    {
        const WeaponType* w = _weapons[i];
        for (int j = 0; j < w->_muzzles.Size(); j++)
        {
            int n = w->_muzzles[j]->_nModes;
            if (mode < n)
            {
                return true;
            }

            slot++;
            mode -= n;
        }
    }
    return false;
}

namespace Poseidon
{
MagazineTypeBank MagazineTypes;
WeaponTypeBank WeaponTypes;

void PlayGRSound2D(const char* entry)
{
    const ParamEntry* config = Pars.FindEntry("CfgGRBullets");
    const ParamEntry* sound = config ? config->FindEntry(entry) : nullptr;
    SoundPars pars;
    if (!sound || !GSoundScene || !GetValue(pars, *sound) || pars.name.GetLength() == 0)
    {
        return;
    }
    GSoundScene->OpenAndPlayOnce2D(pars.name, pars.vol, pars.freq, false);
}
} // namespace Poseidon
