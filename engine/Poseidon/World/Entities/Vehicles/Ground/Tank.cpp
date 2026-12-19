#include <cstdlib>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Graphics/Rendering/Effects/VehicleSnowSpray.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Core/Application.hpp>
#include <Poseidon/World/Scene/Thing.hpp>

#include <Poseidon/World/Entities/Vehicles/Ground/Tank.hpp>
#include <Poseidon/World/Entities/Vehicles/Ground/TankNetworkStabilization.hpp>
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
#include <stdio.h>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Math/MathOpt.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/Types/RemoveLinks.hpp>

#define ARROWS 0

#pragma warning(disable : 4355)

namespace Poseidon
{
DEFINE_CASTING(Tank)
Tank::Tank(VehicleType* name, Person* driver)
    : base(name, driver),

      _thrustL(0), _thrustR(0), _thrustLWanted(0), _thrustRWanted(0),

      _randFrequency(1 - GRandGen.RandomValue() * 0.05f), // do not use same sound frequency

      _track(_shape), _phaseL(0), _phaseR(0),

      _fireDustTimeLeft(0), _invFireDustTimeTotal(1),

      _backwardUsedAsBrake(false), _forwardUsedAsBrake(false), _parkingBrake(false)
{
    _rpm = 0.1f, _rpmWanted = 0.1f;
    // init gear box
    AutoArray<float> gears;
    gears.Add(0);
    gears.Add(1.0f / 7);
    gears.Add(1.0f / 10);
    gears.Add(1.0f / 14);
    gears.Add(1.0f / 19);
    _gearBox.SetGears(gears);

    _mGunClouds.Load((*Type()->_par) >> "MGunClouds");

    // (a tank with components: its turret tossed by its ammunition alone)
    if (!Type()->_components.empty())
    {
        _forceToss = 0;
    }
    _mGunFireFrames = 0;
    _mGunFireTime = UITIME_MIN;
    _mGunFirePhase = 0;
    _barrelRecoilStart = UITIME_MIN;

    _gunClouds.Load((*Type()->_par) >> "GunClouds");
    _gunFire.Load((*Type()->_par) >> "GunFire");

    _fireDust.SetSize(1, 2);
    EffectTuning::TuneVehicleDust(_leftDust);
    EffectTuning::TuneVehicleDust(_rightDust);
    EffectTuning::TuneVehicleSnowMist(_leftSnow);
    EffectTuning::TuneVehicleSnowMist(_rightSnow);
    EffectTuning::TuneVehicleSnowClumps(_leftClumps);
    EffectTuning::TuneVehicleSnowClumps(_rightClumps);

    _head.SetPars("Land");
    _head.Init(Type()->_pilotPos - Vector3(0, 0.2f, 0), Type()->_pilotPos, this);
}

float Tank::GetEngineVol(float& freq) const
{
    freq = _randFrequency * _rpm * 1.2f;
    return (fabs(_thrustL) + fabs(_thrustR)) * 0.25f + 0.5f;
}

float Tank::GetEnvironVol(float& freq) const
{
    freq = 1;
    return _speed.SquareSize() / Square(Type()->GetMaxSpeedMs());
}

void Tank::PerformFF(FFEffects& effects)
{
    base::PerformFF(effects);
}

float Tank::GetHitForDisplay(int kind) const
{
    // see InGameUI::DrawTankDirection
    switch (kind)
    {
        case 0:
            return GetHitCont(Type()->_hullHit);
        case 1:
            return GetHitCont(Type()->_engineHit);
        case 2:
            return GetHitCont(Type()->_trackLHit);
        case 3:
            return GetHitCont(Type()->_trackRHit);
        case 4:
            return GetHitCont(Type()->_turretHit);
        case 5:
            return GetHitCont(Type()->_gunHit);
        default:
            return 0;
    }
}

void Tank::Sound(bool inside, float deltaT)
{
    if (_doGearSound && !_gearSound)
    {
        _doGearSound = false;
        IWave* sound = GSoundScene->OpenAndPlayOnce(Type()->_gearSound.name, Position(), Speed());
        _gearSound = sound;
        if (sound)
        {
            GSoundScene->SimulateSpeedOfSound(sound);
            GSoundScene->AddSound(sound);
        }
    }
    if (_gearSound)
    {
        float gearVol = Type()->_gearSound.vol;
        if (inside)
        {
            gearVol *= 0.2f;
        }
        _gearSound->SetVolume(gearVol); // volume, frequency
        _gearSound->SetPosition(Position(), Speed());
    }

    _mainTurret.Sound(Type()->_mainTurret, inside, deltaT, *this, Speed());
    _comTurret.Sound(Type()->_comTurret, inside, deltaT, *this, Speed());
    base::Sound(inside, deltaT);
}

bool Tank::IsTurret(CameraType camType) const
{
    AIUnit* unit = GWorld->FocusOn();
    if (unit)
    {
        if (unit == CommanderUnit())
        {
            // commander needs picture to be able to give commands
            return true;
        }
        if (unit == PilotUnit())
        {
            if (_driverHidden < 0.5f)
            {
                return false;
            }
        }
        else if (unit == GunnerUnit())
        {
            if (_gunnerHidden < 0.5f)
            {
                return false;
            }
        }
        if (unit == ObserverUnit())
        {
            // if (_commanderHidden<0.5) return false;
        }
    }
    return true;
}

bool Tank::HasFlares(CameraType camType) const
{
    if (camType == CamGunner)
    {
        return Type()->_outPilotOnTurret;
    }
    return base::HasFlares(camType);
}

inline float tanSat(float x)
{
    // tan(pi*0.49) == 31.82
    if (x > +H_PI * 0.49f)
    {
        return +32;
    }
    if (x < -H_PI * 0.49f)
    {
        return -32;
    }
    return atan(x);
}

void Tank::LimitCursorHard(CameraType camType, Vector3& dir) const
{
    if (camType == CamGunner)
    {
        // when controlling weapons,
        // limit cursor to maximum angle given by current weapon systems
        // plus screen size angle
        AIUnit* unit = GWorld->FocusOn();
        Person* person = unit ? unit->GetPerson() : nullptr;
        if (person)
        {
            if (person == _commander)
            {
                Vector3 relDir = DirectionWorldToModel(dir);
                float scrAngle = atan(GScene->GetCamera()->Top()) * 0.99f;
                // float scrAngle = 0;
                //  commander turret does not elevate together with main turret
                const TurretType& ttype = Type()->_comTurret;
                float minElev = ttype._minElev;
                float maxElev = ttype._maxElev;
                // normalize direction to plane with distance 1
                float sizeXZ = relDir.SizeXZ();
                float minAlpha = minElev - scrAngle + ttype._neutralXRot;
                float maxAlpha = maxElev + scrAngle + ttype._neutralXRot;

                // convert angular elevation to offset in distance sizeXZ
                // avoid overflow when alpha is out of range -pi/2,+pi/2
                float minY = tanSat(minAlpha) * sizeXZ;
                float maxY = tanSat(maxAlpha) * sizeXZ;
                // float minY = tanSat(minAlpha);
                // float maxY = tanSat(maxAlpha);
                // float minY = minAlpha*sizeXZ;
                // float maxY = maxAlpha*sizeXZ;

                saturate(relDir[1], minY, maxY);
                dir = DirectionModelToWorld(relDir);
            }
            else if (person == _gunner && LaidByRange())
            {
                // (a mortar: his sight looks level, the tube laid by the range)
                Vector3 relDir = DirectionWorldToModel(dir);
                const float sizeXZ = relDir.SizeXZ();
                saturate(relDir[1], -0.15f * sizeXZ, 0.15f * sizeXZ);
                dir = DirectionModelToWorld(relDir);
            }
            else if (person == _gunner)
            {
                const TurretType& ttype = Type()->_mainTurret;
                Vector3 relDir = DirectionWorldToModel(dir);
                float scrAngle = atan(GScene->GetCamera()->Top()) * 0.99f;
                // float scrAngle = 0;
                //  commander turret does not elevate together with main turret
                float minElev = ttype._minElev;
                float maxElev = ttype._maxElev;
                // normalize direction to plane with distance 1
                float sizeXZ = relDir.SizeXZ();
                float minAlpha = minElev - scrAngle + ttype._neutralXRot;
                float maxAlpha = maxElev + scrAngle + ttype._neutralXRot;

                // convert angular elevation to offset in distance sizeXZ
                // avoid overflow when alpha is out of range -pi/2,+pi/2
                float minY = tanSat(minAlpha) * sizeXZ;
                float maxY = tanSat(maxAlpha) * sizeXZ;
                // float minY = tanSat(minAlpha);
                // float maxY = tanSat(maxAlpha);
                // float minY = minAlpha*sizeXZ;
                // float maxY = maxAlpha*sizeXZ;

                saturate(relDir[1], minY, maxY);
                dir = DirectionModelToWorld(relDir);
            }
            else if (person == _driver)
            {
            }
            else
            {
            }
        }
    }
}

float Tank::MortarSplashIn() const
{
    return LaidByRange() && _splashAt >= 0 ? _splashAt - Glob.time.toFloat() : -1000;
}

// (the M1s' cupola sight, turned in: under its M2's line, out of the gun's way)
constexpr float GunSightDrop = 0.2f;

Matrix4 Tank::InsideCamera(CameraType camType) const
{
    // (the commander out at his machine gun, aiming: his eye behind its sight,
    // looking along it)
    AIUnit* focus = GWorld->FocusOn();
    if (std::getenv("GPDBG_NSVT"))
    {
        static float last = -10;
        if (Glob.time.toFloat() - last > 1)
        {
            last = Glob.time.toFloat();
            LOG_INFO(AI, "GPDBG nsvt cam {} commander {} out {} slot {} hidden {} dir {:.2f}", static_cast<int>(camType), focus && focus->GetPerson() == _commander, CommanderOutAtGun(), CommanderGunSlot(), IsCommanderHidden(), Type()->_comGunDir.Size());
        }
    }
    // (or turned in, the M1s': his sight boresighted to his M2 on its mount
    // (config commanderSightAtGun), not the stock cupola's, which the gun's
    // cradle now stands in front of; the CITV the M1A2's while it works)
    const ParamEntry* sightAtGun = Type()->_par->FindEntry("commanderSightAtGun");
    const bool inAtGun = sightAtGun && static_cast<int>(*sightAtGun) != 0 && IsCommanderHidden() &&
                         CommanderGunSlot() >= 0 && !CitvPrimary() && !CommanderInGunnerSight();
    if (camType == CamGunner && focus && focus->GetPerson() == _commander && (CommanderOutAtGun() || inAtGun) &&
        Type()->_comGunDir.SquareSize() > 0.5f)
    {
        const TankType* type = Type();
        Matrix4Val obs = ObsGunTurretTransform();
        const Vector3 dir = type->_comGunDir;
        Vector3 side = VUp.CrossProduct(dir);
        side = side.SquareSize() > 1e-6f ? side.Normalized() : VAside;
        const Vector3 up = dir.CrossProduct(side).Normalized();
        Matrix4 transf;
        // (out, his eye behind the gun's own sights; in, the cupola's sight under
        // the gun, looking out beneath it)
        const Vector3 eye = CommanderOutAtGun() ? type->_comGunPos - dir * 1.1f + up * 0.13f
                                                : type->_comGunPos - dir * 0.5f - up * GunSightDrop;
        transf.SetPosition(obs.FastTransform(eye));
        transf.SetDirectionAndUp(obs.Rotate(dir), obs.Rotate(up));
        return transf;
    }
    Matrix4 transf = base::InsideCamera(camType);
    // (a mortar's sight: on the tube, but kept level as it elevates)
    if (camType == CamGunner && LaidByRange())
    {
        Vector3 dir = transf.Direction();
        dir[1] = 0;
        if (dir.SquareSize() > 1e-6f)
        {
            transf.SetDirectionAndUp(dir.Normalized(), VUp);
        }
    }
    return transf;
}

void Tank::LimitVirtual(CameraType camType, float& heading, float& dive, float& fov) const
{
    /*
        switch( camType )
        {
            case CamGunner:
                saturate(fov,0.07f,0.35f);
                base::LimitVirtual(camType,heading,dive,fov);
            break;
        }
    */
    // (the commander through the gunner's sight: its own fields, laid where the
    // gunner lays it, not turned by him)
    if (camType == CamGunner && GWorld->FocusOn() && GWorld->FocusOn()->GetPerson() == _commander &&
        CommanderInGunnerSight())
    {
        Type()->_viewGunner.LimitVirtual(camType, heading, dive, fov);
        heading = dive = 0;
        return;
    }
    base::LimitVirtual(camType, heading, dive, fov);
}

void Tank::InitVirtual(CameraType camType, float& heading, float& dive, float& fov) const
{
    base::InitVirtual(camType, heading, dive, fov);
    // (the commander at his gun from inside, his own periscope: its unity window first)
    const ParamEntry* reticle = Type()->_par->FindEntry("commanderGunReticle");
    if (camType == CamGunner && reticle && static_cast<int>(*reticle) == 1 && GWorld->FocusOn() &&
        GWorld->FocusOn()->GetPerson() == _commander && CommanderGunFromInside())
    {
        fov = 0.7f;
        if (const char* test = std::getenv("GP_TEST_COMFOV")) // (tests: this field instead)
        {
            fov = static_cast<float>(std::atof(test));
        }
    }
    /*
        switch( camType )
        {
            case CamGunner:
                fov=0.3;
            break;
        }
    */
}

void Tank::UnloadSound()
{
    base::UnloadSound();
    _engineSound.Free();
    _mainTurret.UnloadSound();
    _comTurret.UnloadSound();
}

Vector3 Tank::Friction(Vector3Par speed)
{
    Vector3 friction;
    friction.Init();
    friction[0] = speed[0] * fabs(speed[0]) * 50 + speed[0] * 1500 + fSign(speed[0]) * 300;
    friction[1] = speed[1] * fabs(speed[1]) * 50 + speed[1] * 1100 + fSign(speed[1]) * 60;
    friction[2] = speed[2] * fabs(speed[2]) * 15 + speed[2] * 100 + fSign(speed[2]) * 10;
    return friction * GetMass() * (1.0f / 60000);
}

void Tank::MoveWeapons(float deltaT)
{
    // move all turrets
    {
        AIUnit* unit = GunnerUnit();
        if (!unit)
        {
            _mainTurret.Stop(Type()->_mainTurret);
        }
        else
        {
            // check if driver hatch is closed
            // if not, main turret must be locked
            // note: this probably does not apply to some tanks (M113, BMP)
            if (GetHit(Type()->_gunHit) > 0.9f)
            {
                _mainTurret.GunBroken(Type()->_mainTurret);
            }
            if (Type()->HasDriver() && _driverHidden < 0.99f)
            {
                _mainTurret._gunStabilized = false;
                _mainTurret.Aim(Type()->_mainTurret, VForward);
            }
            else if (GetHit(Type()->_turretHit) > 0.9f || _ringBroken)
            {
                _mainTurret.TurretBroken(Type()->_mainTurret);
            }
            else
            {
                _mainTurret._gunStabilized = true;
            }
            // (the gunner gone to load: an AI commander lays the gun on his
            // target himself and fires when it is on)
            _comLayAuto = false;
            if (CommanderHasTurret() && CommanderUnit() && CommanderUnit() != GWorld->FocusOn())
            {
                Target* target = CommanderUnit()->GetTargetAssigned();
                if (!target && GunnerUnit())
                {
                    target = GunnerUnit()->GetTargetAssigned();
                }
                const Vector3 from = PositionModelToWorld(GunTurretTransform().FastTransform(Type()->_mainTurret._pos));
                if (target && target->idExact && !target->idExact->IsDammageDestroyed())
                {
                    _comLayAuto = true;
                    CommanderLay(true, (target->LandAimingPosition() - from).Normalized(), target, true);
                }
                else
                {
                    CommanderLay(false, VForward, nullptr);
                }
            }
            if (_comLay)
            {
                CommanderLayGun();
            }
            // (its mantle struck: the gun elevates slowly)
            _mainTurret._elevFactor = ElevationAbility();
            _mainTurret.MoveWeapons(Type()->_mainTurret, unit, deltaT);
            UpdateFireControl();
        }
    }
    {
        AIUnit* unit = ObserverUnit();
        if (!unit)
        {
            _comTurret.Stop(Type()->_comTurret);
        }
        else
        {
            if (GetHit(Type()->_turretHit) > 0.9f)
            {
                _comTurret.TurretBroken(Type()->_comTurret);
            }
            else
            {
                _comTurret._gunStabilized = true;
            }
            CommanderGunThink(unit, deltaT);
            // (tests: the commander to his gun from inside (F) after GP_TEST_COMSTATION
            // seconds, its rate changed after GP_TEST_COMRATE seconds; once each)
            if (const char* at = std::getenv("GP_TEST_COMSTATION"); at && Glob.time.toFloat() > std::atof(at))
            {
                static bool done = false;
                if (!done && CommanderGunTurnedIn())
                {
                    done = true;
                    ToggleCommanderGunStation();
                }
            }
            if (const char* at = std::getenv("GP_TEST_COMRATE"); at && Glob.time.toFloat() > std::atof(at))
            {
                static bool done = false;
                if (!done)
                {
                    done = true;
                    ToggleCommanderGunRate();
                    LOG_INFO(AI, "GP test: the commander's gun's slot {} mode {}", CommanderGunSlot(), _comGunMode);
                }
            }
            // (tests: every tank's commander's view held, degrees right and up from
            // the nose: GP_TEST_COMAIM=yaw,pitch)
            if (const char* aim = std::getenv("GP_TEST_COMAIM"))
            {
                float yaw = 0, pitch = 0;
                if (std::sscanf(aim, "%f,%f", &yaw, &pitch) == 2)
                {
                    const float y = yaw * 0.0174533f, pt = pitch * 0.0174533f;
                    AimObserver(DirectionModelToWorld(
                        Vector3(std::sin(y) * std::cos(pt), std::sin(pt), std::cos(y) * std::cos(pt))));
                }
            }
            // (tests: the commander's machine gun fired from GP_TEST_COMFIREAT=start,rounds
            // seconds, that many rounds, as fast as it fires)
            if (const char* at = std::getenv("GP_TEST_COMFIREAT"))
            {
                float start = 0, rounds = 0;
                const int slot = CommanderGunSlot();
                if (std::sscanf(at, "%f,%f", &start, &rounds) == 2 && slot >= 0 && Glob.time.toFloat() > start)
                {
                    static int fired = 0;
                    const Magazine* magazine = GetMagazineSlot(slot)._magazine;
                    if (fired < rounds && magazine && magazine->_reload <= 0 && magazine->_reloadMagazine <= 0 &&
                        magazine->_ammo > 0 && FireWeapon(slot, nullptr))
                    {
                        fired++;
                    }
                }
            }
            _comTurret.MoveWeapons(Type()->_comTurret, unit, deltaT);
        }
        // (the CITV: its own servos; broken, it stays where it was)
        if (Type()->_hasCitv)
        {
            if (!unit || CitvBroken())
            {
                _citvTurret.Stop(Type()->_citvTurret);
                _citvTurret.TurretBroken(Type()->_citvTurret);
            }
            else
            {
                _citvTurret._gunStabilized = true;
                _citvTurret.MoveWeapons(Type()->_citvTurret, unit, deltaT);
            }
            if (std::getenv("GPDBG_CITV"))
            {
                static float last = -10;
                if (Glob.time.toFloat() - last > 1)
                {
                    last = Glob.time.toFloat();
                    LOG_INFO(AI, "GPDBG citv primary {} yRot {:.2f} want {:.2f} cupola yRot {:.2f} hidden {} hit {:.2f}",
                             CitvPrimary(), _citvTurret._yRot, _citvTurret._yRotWanted, _comTurret._yRot,
                             IsCommanderHidden(), _sightHit[2]);
                }
            }
        }
    }
}

LSError TankWithAI::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar));

    if (!IS_UNIT_STATUS_BRANCH(ar.GetArVersion()))
    {
        PARAM_CHECK(_mainTurret.Serialize(ar))
        PARAM_CHECK(_comTurret.Serialize(ar))

        PARAM_CHECK(ar.Serialize("invFireDustTimeTotal", _invFireDustTimeTotal, 1))
        PARAM_CHECK(ar.Serialize("fireDustTimeLeft", _fireDustTimeLeft, 1))

        PARAM_CHECK(ar.Serialize("thrustLWanted", _thrustLWanted, 1, 0))
        PARAM_CHECK(ar.Serialize("thrustRWanted", _thrustRWanted, 1, 0))
        PARAM_CHECK(ar.Serialize("thrustL", _thrustL, 1, 0))
        PARAM_CHECK(ar.Serialize("thrustR", _thrustR, 1, 0))
    }
    return LSOK;
}

bool Tank::IsPossibleToGetIn() const
{
    if (GetHit(Type()->_trackRHit) >= 0.9f)
    {
        return false;
    }
    if (GetHit(Type()->_trackLHit) >= 0.9f)
    {
        return false;
    }
    if (GetHit(Type()->_engineHit) >= 0.9f)
    {
        return false;
    }
    if (GetHit(Type()->_hullHit) >= 0.9f)
    {
        return false;
    }
    return base::IsPossibleToGetIn();
}

bool Tank::IsAbleToMove() const
{
    if (GetHit(Type()->_trackRHit) >= 0.9f)
    {
        return false;
    }
    if (GetHit(Type()->_trackLHit) >= 0.9f)
    {
        return false;
    }
    if (GetHit(Type()->_engineHit) >= 0.9f || _transmissionHit)
    {
        return false;
    }
    if (GetHit(Type()->_hullHit) >= 0.9f)
    {
        return false;
    }
    return base::IsAbleToMove();
}

bool Tank::IsAbleToFire() const
{
    if (GetHit(Type()->_turretHit) >= 0.9f)
    {
        return false;
    }
    if (GetHit(Type()->_gunHit) >= 0.9f)
    {
        return false;
    }
    return base::IsAbleToFire();
}

void Tank::LandFriction(Vector3& friction, Vector3& torqueFriction, Vector3& torque, bool brakeFriction,
                        Vector3Par fSpeed, Vector3Par speed, Vector3Par pCenter, float coefNPoints, Texture* texture)
{
    Vector3 pForce;
    pForce.Init();
    // second is "land friction" - causing no momentum
    pForce[0] = fSpeed[0] * 2000 + fSign(fSpeed[0]) * 30000;
    pForce[1] = fSpeed[1] * 8000 + fSign(fSpeed[1]) * 5000;
    if (brakeFriction)
    {
        pForce[2] = fSpeed[2] * 200 + fSign(fSpeed[2]) * 40000;
    }
    else
    {
        pForce[2] = fSpeed[2] * 100 + fSign(fSpeed[2]) * 2000;
    }

#if ARROWS
    Vector3 wCenter(VFastTransform, ModelToWorld(), GetCenterOfMass());
#endif

    pForce = DirectionModelToWorld(pForce) * GetMass() * (1.0f / 40000);
#if ARROWS
    AddForce(wCenter + pCenter, -pForce * InvMass(), Color(1, 0, 0));
#endif
    // apply some torque
    friction += pForce * coefNPoints;
    torqueFriction += _angMomentum * 0.12f * coefNPoints;

    // some friction is caused by moving the land aside
    // this applies only to soft surfaces
    float soft = 0;
    if (texture)
    {
        soft = texture->Roughness() * 0.7f;
        // soft*=softFactor;
        saturateMin(soft, 1);
    }
    float landMoved = 0.01f * soft;
    if (brakeFriction)
    {
        landMoved *= 2;
    }
    pForce[0] = speed[0] * 35.0f * landMoved;
    pForce[1] = 0;
    pForce[2] = speed[2] * 6.0f * landMoved;
    pForce = DirectionModelToWorld(pForce) * GetMass();
#if ARROWS
    AddForce(wCenter + pCenter, -pForce * InvMass(), Color(1, 1, 0, 0.5f));
#endif
    friction += pForce * coefNPoints;
}

void Tank::ObjectContact(Frame& moveTrans, Vector3Par wCenter, float deltaT, Vector3& torque, Vector3& friction,
                         Vector3& torqueFriction, Vector3& totForce, float& crash)
{
    Vector3Val speed = ModelSpeed();

    CollisionBuffer collision;
    GLOB_LAND->ObjectCollision(collision, this, moveTrans);
#define MAX_IN 0.2f
#define MAX_IN_FORCE 0.1f
#define MAX_IN_FRICTION 0.2f

    for (int i = 0; i < collision.Size(); i++)
    {
        _objectContact = true;
        // info.pos is relative to object
        CollisionInfo& info = collision[i];
        Object* obj = info.object;
        if (!obj)
        {
            continue;
        }
        if (info.hierLevel > 0)
        {
            continue;
        }
        if (!obj->GetShape())
        {
            continue;
        }
        float cFactor = obj->GetMass() * InvMass();
        if (obj->Static())
        {
            // fixed object - apply fixed collision routines
            // calculate his dammage
            // depending on vehicle speed and mass
            float dFactor = GetMass() * obj->InvMass();
            float dSpeed = _speed.SquareSize() + _angVelocity.SquareSize();
            float dammage = dSpeed * obj->GetInvArmor() * dFactor * 0.2f;
            if (dammage > 0.01f)
            {
                obj->LocalDammage(nullptr, this, VZero, dammage, obj->GetShape()->GeometrySphere());
            }
            if (obj->GetDestructType() == DestructTree || obj->GetDestructType() == DestructTent ||
                obj->GetDestructType() == DestructMan)
            {
                saturate(cFactor, 0.001f, 0.03f);
            }
            else
            {
                saturate(cFactor, 0.001f, 1);
            }
        }
        else
        {
            saturate(cFactor, 0, 10);
        }
        Point3 pos = info.object->PositionModelToWorld(info.pos);
        Vector3 dirOut = info.object->DirectionModelToWorld(info.dirOut);
        // create a force pushing "out" of the collision
        float forceIn = floatMin(info.under, MAX_IN_FORCE);
        Vector3 pForce = dirOut * GetMass() * 40 * forceIn * cFactor;
        // apply proportional part of force in place of impact
        Vector3 pCenter = pos - wCenter;
        if (cFactor > 0.01f)
        {
            totForce += pForce;
            // apply same force to second object
            torque += pCenter.CrossProduct(pForce * 0.5f);
        }

        Vehicle* veh = dyn_cast<Vehicle, Object>(obj);
        if (veh)
        {
            // transfer all my intertia to him?
            Vector3 relDistance = veh->Position() - Position();
            Vector3 relSpeed = veh->Speed() - Speed();
            if (_speed.SquareSize() > Square(3.5f) && relSpeed.SquareSize() > Square(3.5f))
            {
                if (dyn_cast<Person>(veh))
                {
                    // soldier - different dammage calculation
                    float speedTransfer = relSpeed * relDistance * -relDistance.InvSize();
                    saturate(speedTransfer, 0, 0.5f);
                    float limitMass = floatMin(GetMass(), 20000);
                    Vector3 impulse = _speed * limitMass * deltaT * speedTransfer * 0.08f;

                    veh->AddImpulseNetAware(impulse, info.pos.CrossProduct(impulse));
                }
                else
                {
                    float speedTransfer = relSpeed * relDistance * -relDistance.InvSize();
                    saturate(speedTransfer, 0, 0.5f);
                    Vector3 impulse = _speed * GetMass() * deltaT * speedTransfer * 0.02f;

                    veh->AddImpulseNetAware(impulse, info.pos.CrossProduct(impulse));
                }
            }
        }

        if (cFactor < 0.05f)
        {
            continue;
        }

        // if info.under is bigger than MAX_IN, move out
        if (info.under > MAX_IN)
        {
            Matrix4 transform = moveTrans.Transform();
            Vector3 newPos = transform.Position();
            float moveOut = info.under - MAX_IN;
            Vector3 move = dirOut * moveOut * 0.1f;
            newPos += move;
            transform.SetPosition(newPos);
            moveTrans.SetTransform(transform);
            const float crashLimit = 0.3f;
            if (moveOut > crashLimit)
            {
                crash += moveOut - crashLimit;
            }

            Vector3Val objSpeed = info.object->ObjectSpeed();
            Vector3 colSpeed = _speed - objSpeed;

            float potentialGain = move[1] * GetMass();
            float oldKinetic = GetMass() * colSpeed.SquareSize() * 0.5f; // E=0.5*m*v^2
            // kinetic to potential conversion is not 100% effective
            float crashFactor = (moveOut - crashLimit) * 4 + 1.5f;
            saturateMax(crashFactor, 2.5f);
            float newKinetic = oldKinetic - potentialGain * crashFactor;
            float newSpeedSize2 = newKinetic * InvMass() * 2;
            if (newSpeedSize2 <= 0 || oldKinetic <= 0)
            {
                colSpeed = VZero;
            }
            else
            {
                colSpeed *= sqrt(newSpeedSize2 * colSpeed.InvSquareSize());
            }
            // limit relative speed to object we crashed into
            const float maxRelSpeed = 2;
            if (colSpeed.SquareSize() > Square(maxRelSpeed))
            {
                // adapt _speed to match criterion
                crash += (colSpeed.Size() - maxRelSpeed) * 0.3f;
                colSpeed.Normalize();
                colSpeed *= maxRelSpeed;
            }
            _speed = objSpeed + colSpeed;
        }

        // second is "land friction" - causing little momentum
        float frictionIn = floatMin(info.under, MAX_IN_FRICTION);
        pForce[0] = fSign(speed[0]) * 10000;
        pForce[1] = speed[1] * fabs(speed[1]) * 1000 + speed[1] * 8000 + fSign(speed[1]) * 10000;
        pForce[2] = speed[2] * fabs(speed[2]) * 150 + speed[2] * 250 + fSign(speed[2]) * 2000;

        pForce = DirectionModelToWorld(pForce) * GetMass() * (4.0f / 10000) * frictionIn;
#if ARROWS
        AddForce(wCenter + pCenter, -pForce * InvMass());
#endif
        friction += pForce;
        torqueFriction += _angMomentum * 0.15f;
    }
}

#if _ENABLE_CHEATS
extern bool disableSimpleSim;
#endif

float Tank::MovingFireSpread() const
{
    const int planes = Type()->_stabilization;
    if (planes >= 2)
    {
        return 1;
    }
    return 1 + std::min(Speed().Size() * (planes == 1 ? 0.12f : 0.3f), 5.0f);
}

int Tank::CommanderOverride() const
{
    return Type()->_commanderOverride;
}

bool Tank::GunnerLoading() const
{
    return _loaderHit >= 0 && Glob.time.toFloat() >= _loaderHit + 60;
}

bool Tank::CommanderHasTurret() const
{
    return GunnerLoading() && Commander() && !Commander()->IsDammageDestroyed();
}

float Tank::OpticsSight() const
{
    float sight = base::OpticsSight();
    if (Type()->_irGunner && _irHit[1] >= 1 && GScene && GScene->MainLight())
    {
        // (an active-IR channel unlit: about half as far and half as sure by
        // full night)
        sight *= 1.0f - 0.55f * std::clamp(GScene->MainLight()->NightEffect(), 0.0f, 1.0f);
    }
    return sight;
}

float Tank::EyeSight() const
{
    // (the commander at the gun, his gunner loading: less time to look about)
    const float sight = base::EyeSight();
    return GunnerLoading() ? sight * 0.5f : sight;
}

void Tank::CommanderLay(bool held, Vector3Par dir, Target* target, bool fire)
{
    _comLayFire = held && fire;
    if (!held)
    {
        _comLay = _comLayFired = false;
        _comLayFirePrev = false;
        return;
    }
    if (!_comLay)
    {
        _comLay = true;
        _comLayFired = false;
        // (what he looks at becomes the gunner's target)
        _comLayTarget = target ? target->idExact : nullptr;
        if (target)
        {
            SendTarget(target);
        }
    }
    _comLayDir = dir;
}

// The gun brought round to where the commander aims: its traverse alone (the
// T-72's and T-80's: the gunner lays it in elevation and fires), or laid
// fully, fired by him with his fire button (the M1's); laid on his own target
// and fired by the AI commander, his gunner gone to load.
void Tank::CommanderLayGun()
{
    const int mode = Type()->_commanderOverride;
    const float elevation = _mainTurret._xRotWanted;
    const Vector3 relDir(VMultiply, DirWorldToModel(), _comLayDir);
    _mainTurret.Aim(Type()->_mainTurret, relDir);
    if (std::getenv("GP_TEST_COMLAY"))
    {
        static float logged = -10;
        if (Glob.time.toFloat() - logged > 1)
        {
            logged = Glob.time.toFloat();
            LOG_INFO(AI, "GP test: commander lay mode {}: traverse {:.1f} wanted {:.1f}, elevation {:.1f} wanted {:.1f} (gunner's {:.1f})",
                     mode, _mainTurret._yRot * 57.3f, _mainTurret._yRotWanted * 57.3f, _mainTurret._xRot * 57.3f,
                     _mainTurret._xRotWanted * 57.3f, elevation * 57.3f);
        }
    }
    if (mode <= 1 && !_comLayAuto)
    {
        _mainTurret._xRotWanted = elevation;
        return;
    }
    const bool on = std::fabs(AngleDifference(_mainTurret._yRotWanted, _mainTurret._yRot)) < 0.006f &&
                    std::fabs(_mainTurret._xRotWanted - _mainTurret._xRot) < 0.006f;
    const bool pressed = _comLayFire && !_comLayFirePrev;
    _comLayFirePrev = _comLayFire;
    if (!(pressed || (_comLayAuto && _comLayFire && on)))
    {
        return;
    }
    // (his gun: the main gun, the selected round, once it is loaded)
    const int weapon = std::max(SelectedWeapon(), 0);
    if (weapon >= NMagazineSlots() || CommandersWeapon(weapon) || !GetWeaponLoaded(weapon))
    {
        return;
    }
    _comFiring = true;
    const bool fired = FireWeapon(weapon, _comLayTarget);
    _comFiring = false;
    if (fired)
    {
        LOG_INFO(AI, "Commander override: {} fires the gun at {} (traverse {:.1f}, elevation {:.1f})",
                 _comLayAuto ? "the AI commander" : "the commander",
                 _comLayTarget ? static_cast<const char*>(_comLayTarget->GetDebugName()) : "nothing", _mainTurret._yRot * 57.3f,
                 _mainTurret._xRot * 57.3f);
    }
}

void Tank::StabilizeTurrets(Matrix3Val oldTrans, Matrix3Val newTrans, Matrix3Val oldTurretTrans)
{
    _mainTurret.Stabilize(this, Type()->_mainTurret, oldTrans, newTrans, Type()->_stabilization);
    // the player gunner's aim (held in the world by the sight's cursor) carried
    // with the hull in the planes the gun is not stabilized in: none, the
    // BMP-1's; the traverse, the T-55's (its elevation held)
    const int planes = Type()->_stabilization;
    AbstractUI* ui = GWorld->UI();
    AIUnit* gunner = GunnerUnit();
    if (planes < 2 && ui && gunner && gunner == GWorld->FocusOn() && ui->GetCursorMode())
    {
        const Vector3 aim = ui->GetWorldCursor();
        const Vector3 carried = newTrans * (oldTrans.InverseRotation() * aim);
        Vector3 moved = carried;
        if (planes == 1)
        {
            // (the new traverse, the old elevation)
            const float flat = std::sqrt(carried.X() * carried.X() + carried.Z() * carried.Z());
            const float up = aim.Y();
            const float across = std::sqrt(std::max(0.0f, 1 - up * up));
            moved = flat > 1e-4f ? Vector3(carried.X() / flat * across, up, carried.Z() / flat * across) : aim;
        }
        ui->SetWorldCursor(moved.Normalized());
    }
    // stabilize with relation to mainTurret
    Matrix3 newTurretTrans = Poseidon::BuildCommanderTankTurretStabilizationFrame(Type()->_comTurretOnMainTurret,
                                                                                  newTrans, TurretTransform());
    const Matrix3& oldComTurretFrame = Poseidon::SelectCommanderTankTurretOldStabilizationFrame(
        Type()->_comTurretOnMainTurret, oldTrans, oldTurretTrans);
    _comTurret.Stabilize(this, Type()->_comTurret, oldComTurretFrame, newTurretTrans);
    if (Type()->_hasCitv)
    {
        // (the CITV on the main turret)
        const Matrix3 newCitvFrame = Poseidon::BuildCommanderTankTurretStabilizationFrame(true, newTrans, TurretTransform());
        const Matrix3& oldCitvFrame =
            Poseidon::SelectCommanderTankTurretOldStabilizationFrame(true, oldTrans, oldTurretTrans);
        _citvTurret.Stabilize(this, Type()->_citvTurret, oldCitvFrame, newCitvFrame);
    }
}

bool Tank::UseSimpleSimulation(SimulationImportance prec) const
{
    if (_isUpsideDown)
    {
        return false;
    }
    if (!_landContact || _waterContact)
    {
        return false;
    }
#if _ENABLE_CHEATS
    if (disableSimpleSim)
        return false;
#endif
    if (prec >= SimulateInvisibleNear)
    {
        return true;
    }
    return prec >= SimulateVisibleNear && Glob.time > _freeFallUntil;
}

void Tank::SimulateOptimized(float deltaT, SimulationImportance prec)
{
    float step = SimulationPrecision();
    // static StatEventRatio ratio("Smple tank sim");
    // ratio.Count(UseSimpleSimulation(prec));

    if (UseSimpleSimulation(prec))
    {
        // when using simple simulation, we can use very big step
        step = 0.2f;
    }

    // variable simulation step, based on distance from camera
    _simulationSkipped += deltaT;
    if (_simulationSkipped >= step)
    {
        Simulate(step, prec);
        _simulationSkipped -= step;
    }
}

void Tank::PlaceOnSurface(Matrix4& trans)
{
    // (a mortar is set up level, its legs and base plate dug in or let out, however
    // the ground slopes)
    const Vector3 ahead(trans.Direction().X(), 0, trans.Direction().Z());
    const bool level = Type()->_highAngle && ahead.SquareSize() > 1e-6f;
    Matrix3 upright;
    if (level)
    {
        upright.SetUpAndDirection(VUp, ahead);
        trans.SetOrientation(upright);
    }
    base::PlaceOnSurface(trans);
    if (level)
    {
        trans.SetOrientation(upright);
    }

    Vector3 pos = trans.Position();

    Texture* txt = nullptr;
    float dX, dZ;
    GLandscape->RoadSurfaceYAboveWater(pos, &dX, &dZ, &txt);
    if (txt && GLandscape->GetTexture(0) == txt)
    {
        // estimate water sub-merging
        pos[1] -= 1;
    }
    else
    {
        Vector3 normal(-dX, 1, -dZ);
        normal.Normalize();

        Shape* lcLevel = GetShape()->LandContactLevel();
        if (!lcLevel)
        {
            lcLevel = GetShape()->GeometryLevel();
        }
        Vector3 comDown = GetCenterOfMass();
        comDown[1] = lcLevel->Min().Y();
        Vector3 nPos = trans.FastTransform(comDown);

        // check COM position on the ground
        Vector3 oPos = nPos;
        nPos[1] = GLandscape->RoadSurfaceYAboveWater(nPos, &dX, &dZ);

        float offset = 0.075f;
        float normalizedOffset = offset / normal.Y();
        nPos[1] += normalizedOffset;

        pos[1] += nPos[1] - oPos[1];
        if (level)
        {
            // (neither end in the air: down to the lower one, by no more than its feet)
            float lowest = 0;
            for (const float z : {lcLevel->Min().Z(), lcLevel->Max().Z()})
            {
                const Vector3 end = trans.FastTransform(Vector3(comDown.X(), comDown.Y(), z));
                lowest = std::min(lowest, GLandscape->RoadSurfaceYAboveWater(end) + normalizedOffset - nPos[1]);
            }
            pos[1] += std::max(lowest, -0.12f);
        }
    }
    trans.SetPosition(pos);
}

static Vector3 AddFriction(Vector3Val force, Vector3Val friction)
{
    Vector3 res = force + friction;
    if (res[0] * force[0] <= 0)
    {
        res[0] = 0;
    }
    if (res[1] * force[1] <= 0)
    {
        res[1] = 0;
    }
    if (res[2] * force[2] <= 0)
    {
        res[2] = 0;
    }
    return res;
}

// A round's change (the TOW's), by the share of its time: the clamp opened,
// the spent round out of it and thrown, the new one in and seated, the clamp
// closed.
constexpr float LoadClampOpen = 0.05f, LoadCaseOut = 0.15f, LoadRoundIn = 0.45f, LoadRoundSeated = 0.85f,
                LoadClampClosed = 0.92f;

// the slot whose round is changed: the TOW's one; else the missile's (the BMP-1's
// Malyutka beside its gun)
int Tank::LoadSlot() const
{
    if (Type()->_loadCasing.GetLength() == 0)
    {
        for (int i = 0; i < NMagazineSlots(); i++)
        {
            const WeaponModeType* mode = GetWeaponMode(i);
            if (mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotMissile)
            {
                return i;
            }
        }
    }
    return SelectedWeapon() >= 0 ? SelectedWeapon() : 0;
}

float Tank::LoadProgress() const
{
    const int selected = LoadSlot();
    const Magazine* magazine = selected < NMagazineSlots() ? GetMagazineSlot(selected)._magazine.GetRef() : nullptr;
    if (!magazine || magazine->_reloadMagazine <= 0 || _loadTotal <= 0)
    {
        return -1;
    }
    return std::clamp(1 - magazine->_reloadMagazine / _loadTotal, 0.0f, 1.0f);
}

void Tank::ThrowLoadCase()
{
    const TankType* type = Type();
    if (type->_loadRound.GetSelection(0) < 0)
    {
        return;
    }
    // (the change's whole time: what was left of it when it began)
    const int selected = LoadSlot();
    const Magazine* magazine = selected < NMagazineSlots() ? GetMagazineSlot(selected)._magazine.GetRef() : nullptr;
    const float left = magazine ? magazine->_reloadMagazine : 0;
    if (left <= 0)
    {
        _loadTotal = 0;
        _loadCaseThrown = false;
        return;
    }
    if (_loadTotal <= 0 || left > _loadTotal)
    {
        _loadTotal = left;
        _loadCaseThrown = false;
    }
    if (_loadCaseThrown || LoadProgress() < LoadCaseOut || type->_loadCasing.GetLength() == 0 ||
        !EnableVisualEffects(SimulateVisibleNear))
    {
        return;
    }
    _loadCaseThrown = true;
    // lifted out of the tube and thrown back over the tripod
    const Matrix4 gun = GunTurretTransform();
    const Vector3 bore = gun.Rotate(type->_gunDir).Normalized();
    Matrix4 at;
    at.SetDirectionAndUp(bore, VUp);
    at.SetPosition(gun.FastTransform(type->_loadRoundCentre));
    // (the Fagot's: pushed off to the side, loadCasingSide)
    const Vector3 push = type->_loadCasingSide != 0
                             ? bore * -0.3f + at.DirectionAside() * (1.6f * type->_loadCasingSide) + VUp * 1.0f
                             : bore * -1.2f + VUp * 1.5f;
    const Vector3 vel = Speed() + Transform().Rotate(push);
    if (VehicleType* casing = dynamic_cast<VehicleType*>(VehicleTypes.New(type->_loadCasing)))
    {
        CreateThing(casing, Transform() * at, vel);
    }
}

bool Tank::LauncherWanted() const
{
    const int weapon = SelectedWeapon();
    const WeaponModeType* mode = weapon >= 0 && weapon < NMagazineSlots() ? GetWeaponMode(weapon) : nullptr;
    return mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotMissile;
}

void Tank::Simulate(float deltaT, SimulationImportance prec)
{
    SimulateIRLights();
    SimulateComponents(deltaT);
    // the launcher raised to the gun's elevation for its missiles, else stowed
    if (Type()->_hasLauncher)
    {
        const float wanted = LauncherWanted() && !IsDammageDestroyed() ? _mainTurret._xRot : Type()->_launcherStowed;
        float delta = wanted - _launcherElev;
        Limit(delta, -0.6f * deltaT, 0.6f * deltaT);
        _launcherElev += delta;
    }
    ThrowLoadCase();
    // a mortar's round down the tube: fired
    if (_dropTime >= 0)
    {
        _dropTime += deltaT;
        if (_dropTime >= Type()->_dropFireDelay)
        {
            if (std::getenv("GPDBG_SHOT"))
            {
                const Vector3 d = GetWeaponDirection(_dropWeapon);
                LOG_INFO(AI, "GPDBG mortar fires at {:.1f} {:.1f}, dir {:.3f} {:.3f} {:.3f} (elev {:.1f}, az {:.1f}), range set {:.0f}, charge {} {:.0f} m/s", Position().X(), Position().Z(), d.X(), d.Y(), d.Z(), std::asin(d.Y()) * 57.29578f, std::atan2(d.X(), d.Z()) * 57.29578f, _fcRange, _charge, _chargeSpeed);
            }
            _dropFiring = true;
            if (FireWeapon(_dropWeapon, _dropTarget))
            {
                _splashAt = Glob.time.toFloat() + _flightTime;
            }
            _dropFiring = false;
            _dropTime = -1;
            _dropTarget = nullptr;
        }
    }
    if (!_cargoLight && Type()->_cargoLightPos.Size() > 0)
    {
        LODShapeWithShadow* shape = GLOB_SCENE->Preloaded(Marker);
        _cargoLight =
            new LightPointOnVehicle(shape, Color(0, 0, 0, 0), Color(0, 0, 0, 0), this, Type()->_cargoLightPos);
        _cargoLight->LightPoint::Load((*Type()->_par) >> "CargoLight");
        GScene->AddLight(_cargoLight);
    }

    Vector3Val speed = ModelSpeed();
    float speedSize = fabs(speed.Z());
    if (!_engineOff)
    {
        ConsumeFuel(deltaT * (0.01f + _rpm * 0.02f));

        if (_fuel <= 0)
        {
            _engineOff = true, _fuel = 0, _rpmWanted = 0;
        }
        else
        {
            // calculate engine rpm
            _rpmWanted = speedSize * _gearBox.Ratio();
            if (_rpmWanted < 0.3f)
            {
                float avgThrust = (fabs(_thrustR) + fabs(_thrustL)) * 0.5f;
                _rpmWanted = avgThrust * 0.7f + 0.3f;
            }
            saturate(_rpmWanted, 0, 2);
        }
    }
    else
    {
        // engine off
        _rpmWanted = 0;
    }

    // tank is going to explode (not for its engine alone, wrecked and maybe
    // burning on the deck, the tank stopped but not lost: TankOrCar::Simulate)
    if (GetHit(Type()->_hullHit) >= 0.9f)
    {
        if (IsLocal() && _explosionTime > Glob.time + 60)
        {
            // set some explosion
            _explosionTime = Glob.time + GRandGen.Gauss(2, 5, 20);
        }
    }

    float delta;
    delta = _rpmWanted - _rpm;
    Limit(delta, -0.5f * deltaT, +0.3f * deltaT);
    _rpm += delta;

    // check actual selection

    Matrix3 oldTurretTrans = Orientation() * TurretTransform().Orientation();
    MoveWeapons(deltaT);

    if (_isDead || _isUpsideDown)
    {
        _engineOff = true, _pilotBrake = true;
    }
    if (_engineOff || Deployed())
    {
        _thrustLWanted = _thrustRWanted = 0, _pilotBrake = true;
    }

    if (fabs(_thrustLWanted) > 0.1f || fabs(_thrustRWanted) > 0.1f)
    {
        IsMoved();
    }

    // if( _impulseForce.SquareSize()>Square(GetMass()*1e-6f) )
    if (_impulseForce.SquareSize() > Square(GetMass() * 0.005f))
    {
        IsMoved();
        // make this time longer that stop detection
        // so that if vehicle is stable long enough, it goes directly
        // from complete simulation to full stop
        _freeFallUntil = Glob.time + 5.5f;
    }
    if (!_landContact)
    {
        IsMoved();
        _freeFallUntil = Glob.time + 2;
    }
    if (GetStopped())
    {
        // reset impulse - avoid acummulation
        _impulseForce = VZero;
        _impulseTorque = VZero;
    }

    if (EnableVisualEffects(prec))
    {
        if (_gunFire.Active() || _gunClouds.Active() || _mGunClouds.Active() || _mGunFire.Active())
        {
            const TurretType& tur = Type()->_mainTurret;
            Matrix4Val gunTransform = GunTurretTransform();
            Matrix4Val toWorld = Transform() * gunTransform;
            Vector3Val dir = toWorld.Direction();
            Vector3 firePos(VFastTransform, toWorld, tur._pos + 0.6f * tur._dir);
            Vector3 smokePos(VFastTransform, toWorld, tur._pos + 0.6f * tur._dir);
            Vector3 gunPos(VFastTransform, toWorld, Type()->_gunPos);
            _gunFire.SetLean(dir); // (its flash along the barrel, not standing up; Yev 12-02)
            _gunFire.Simulate(firePos, Speed() * 0.85f + dir * 20, 0.8f, deltaT);
            _gunClouds.Simulate(smokePos, Speed() * 0.7f + dir * _gunCloudsSpeed, 0.7f, deltaT);
            _mGunClouds.Simulate(gunPos, Speed() * 0.7f + dir * 0.1f, 0.35f, deltaT);
            _mGunFire.Simulate(gunPos, deltaT);
        }
        {
            const TurretType& tur = Type()->_mainTurret;
            Matrix4Val toWorld = Transform() * GunTurretTransform();
            SimulateMuzzleVents(Vector3(VFastTransform, toWorld, tur._pos), toWorld.Direction(), deltaT);
        }
    }

    bool isStatic = Type()->GetFuelCapacity() <= 0;
    if (!GetStopped() && !isStatic && !CheckPredictionFrozen())
    {
        // simulate left/right engine
        delta = _thrustLWanted - _thrustL;
        if (_thrustLWanted * _thrustL <= 0)
        {
            Limit(delta, -2.0f * deltaT, +2.0f * deltaT);
        }
        else
        {
            Limit(delta, -deltaT, +deltaT);
        }
        _thrustL += delta;
        Limit(_thrustL, -1.0f, 1.0f);

        delta = _thrustRWanted - _thrustR;
        if (_thrustRWanted * _thrustR <= 0)
        {
            Limit(delta, -2.0f * deltaT, +2.0f * deltaT);
        }
        else
        {
            Limit(delta, -deltaT, +deltaT);
        }
        _thrustR += delta;
        Limit(_thrustR, -1.0f, 1.0f);

        // calculate all forces, frictions and torques
        Vector3 force(VZero), friction(VZero);
        Vector3 torque(VZero), torqueFriction(VZero);

        Vector3 pForce(NoInit);  // partial force
        Vector3 pCenter(NoInit); // partial force application point

        Vector3 wCenter(VFastTransform, ModelToWorld(), GetCenterOfMass());

        // apply left/right thrust

        bool gearChanged = false;
        if (_engineOff)
        {
            // upside down
            gearChanged = _gearBox.Neutral();
        }
        else
        {
            gearChanged = _gearBox.Change(speedSize);
            if (_landContact || _objectContact || _waterContact)
            {
                // the more we turn, the more power we loose
                float eff = 1 - fabs(_thrustR - _thrustL) * 0.4f;
                saturateMax(eff, 0);
                float invSpeedSize;
                const float coefInvSpeed = 3;
                const float defSpeed = 80.0f; // model tuned at this speed (plain level grass)
                float power = Type()->GetMaxSpeed() * (1 / defSpeed);
                const float minInvSpeed = 2.0f;
                const float invSpeedSizeMax = coefInvSpeed / (minInvSpeed * power);
                if (speedSize < minInvSpeed * power)
                {
                    invSpeedSize = invSpeedSizeMax;
                }
                else
                {
                    invSpeedSize = coefInvSpeed / speedSize;
                }
                float rpmEff = 0.7f;
                const float effC = 3.0f * rpmEff * eff;
                float invSpeedSizeL = speed.Z() * _thrustL < 0.1f ? invSpeedSizeMax : invSpeedSize;
                float invSpeedSizeR = speed.Z() * _thrustR < 0.1f ? invSpeedSizeMax : invSpeedSize;
                invSpeedSizeL *= effC;
                invSpeedSizeR *= effC;
                // water movement is much less efficient
                if (!_landContact && !_objectContact)
                {
                    invSpeedSizeL *= 0.1f;
                    invSpeedSizeR *= 0.1f;
                }
                float turnEnhancer = speedSize * 0.5f * (1 / power);
                turnEnhancer *= CollisionSize() * (1.0f / 3);
                saturate(turnEnhancer, 2, 10);
                float lAccel = _thrustL * invSpeedSizeL * power;
                float rAccel = _thrustR * invSpeedSizeR * power;

                rAccel *= 1 - GetHit(Type()->_engineHit);
                lAccel *= 1 - GetHit(Type()->_engineHit);
                // (its transmission struck: the engine runs, nothing drives the tracks)
                if (_transmissionHit)
                {
                    rAccel = lAccel = 0;
                }

                rAccel *= 1 - GetHit(Type()->_trackRHit);
                lAccel *= 1 - GetHit(Type()->_trackLHit);

                pForce = Vector3(0, 0, lAccel * GetMass());
                force += pForce;
                pCenter = Vector3(+7 * turnEnhancer, 0, 0); // relative to the center of mass
                torque += pCenter.CrossProduct(pForce);
#if ARROWS
                AddForce(DirectionModelToWorld(pCenter) + wCenter, DirectionModelToWorld(pForce * InvMass()));
#endif

                pForce = Vector3(0, 0, rAccel * GetMass());
                force += pForce;
                pCenter = Vector3(-7 * turnEnhancer, 0, 0); // relative to the center of mass
                torque += pCenter.CrossProduct(pForce);
#if ARROWS
                AddForce(DirectionModelToWorld(pCenter) + wCenter, DirectionModelToWorld(pForce * InvMass()));
#endif
            }
        }

        if (gearChanged)
        {
            _doGearSound = true;
        }

        float forwardChangePhase = ModelSpeed()[2] * 0.5f;
        const float thrustCoef = 0.5f;
        _phaseL += (_thrustL * thrustCoef + forwardChangePhase) * deltaT;
        if (_phaseL >= 1)
        {
            _phaseL -= 1;
        }
        if (_phaseL < 0)
        {
            _phaseL += 1;
        }

        _phaseR += (_thrustR * thrustCoef + forwardChangePhase) * deltaT;
        if (_phaseR >= 1)
        {
            _phaseR -= 1;
        }
        if (_phaseR < 0)
        {
            _phaseR += 1;
        }

        // convert forces to world coordinates
        DirectionModelToWorld(torque, torque);
        DirectionModelToWorld(force, force);

        // apply gravity
        pForce = Vector3(0, -G_CONST * GetMass(), 0);
        force += pForce;

#if ARROWS
        AddForce(wCenter, pForce * InvMass());
#endif

        torqueFriction = _angMomentum * 1.2f;

        // calculate new position
        Matrix4 movePos;
        ApplySpeed(movePos, deltaT);
        // consider using frame with inverse
        Frame moveTrans;
        moveTrans.SetTransform(movePos);

        // body air friction
        DirectionModelToWorld(friction, Friction(speed));
#if ARROWS
        AddForce(wCenter, friction * InvMass());
#endif

        wCenter.SetFastTransform(moveTrans.ModelToWorld(), GetCenterOfMass());

        Texture* texture = nullptr;

        if (deltaT > 0)
        {
            // check collision on new position
            Vector3 totForce(VZero);

            float crash = 0;
            _objectContact = false;
            if (prec <= SimulateVisibleFar && IsLocal())
            {
                ObjectContact(moveTrans, wCenter, deltaT, torque, friction, torqueFriction, totForce, crash);
            } // if( object collisions enabled )

            float nSpeed = Type()->GetMaxSpeed() * 0.16f; // km/h
            bool brakeFriction = false;
            Vector3 fSpeed;
            if (_landContact && (DirectionUp().Y() <= 0.3f || _pilotBrake))
            {
                // brake friction speed
                brakeFriction = true;
                fSpeed = speed;
            }
            else
            {
                fSpeed = speed - Vector3(0, 0, (_thrustL + _thrustR) * nSpeed);
            }
            float maxUnderWater = 0;
            float softFactor = floatMin(5000 * GetInvMass(), 1.0f);
#define MAX_UNDER_FORCE 0.1f
#define UNDER_OFFSET MAX_UNDER_FORCE
            static const bool stockSuspension = std::getenv("GHOSTPOINT_STOCK_SUSPENSION") != nullptr;

            if (UseSimpleSimulation(prec))
            {
                Shape* lcLevel = GetShape()->LandContactLevel();
                if (!lcLevel)
                {
                    lcLevel = GetShape()->GeometryLevel();
                }

                float dX, dZ;
                // Vector3 comOffset=moveTrans.DirectionModelToWorld(GetCenterOfMass());
                // Vector3 pos=moveTrans.PositionModelToWorld(GetCenterOfMass());

                // check COM-corresponding position on the landcontact level
                Vector3 comDown = GetCenterOfMass();
                comDown[1] = lcLevel->Min().Y();
                Vector3 nPos = moveTrans.FastTransform(comDown);

                // check COM position on the ground
                Vector3 oPos = nPos;

                // calculate surface Y in COM position
                // Vector3 pos=moveTrans.Position();
                // Vector3 nPos = oPos;
                nPos[1] = GLandscape->RoadSurfaceYAboveWater(nPos, &dX, &dZ, &texture);
#if _ENABLE_CHEATS
                if (CHECK_DIAG(DECollision))
                {
                    GScene->DrawCollisionStar(oPos, 0.06f, PackedColor(Color(0.25, 0.25, 0)));
                    GScene->DrawCollisionStar(nPos, 0.1f, PackedColor(Color(0.5, 0.5, 0)));
                }
#endif

                Vector3 normal(-dX, 1, -dZ);
                normal.Normalize();

                // convert to object position
                // check if there is some water

                if (texture && texture == GLandscape->GetTexture(0))
                {
                    // simulate water movement - cannot use simple simulation here?
                    _waterContact = true;
                }
                // offset tuned empirically
                // so that simple and complete simulation do not differ
                float offset = 0.07f;

                // Min().Y() offset should be considered in direction of surface normal
                float normalizedOffset = offset / normal.Y();
                nPos[1] += normalizedOffset;

                // one contact point is always used in this version
                // const float coefNPoints = 9.0f/lcPoints;
                const float coefNPoints = 9.0f;

                Vector3 stabilize = normal - moveTrans.DirectionUp();
                torque += Vector3(0, coefNPoints * 8 * GetMass(), 0).CrossProduct(stabilize);

                if (!_waterContact)
                {
                    Vector3 mPos = moveTrans.Position();
                    mPos[1] += nPos[1] - oPos[1];
                    moveTrans.SetPosition(mPos);
                }

                // there should be force pushing tank out-of-ground
                // vertical component of this force should be 1G
                // first approximation: force size is 1G
                pForce = normal * GetMass() * G_CONST;
                totForce += pForce;

                // calculate friction
                LandFriction(friction, torqueFriction, torque, brakeFriction, fSpeed, speed,
                             Vector3(0, -1, 0), // simpilfied simulation - apply below center of mass
                             coefNPoints, texture);

                // calculate acceleration
                // align speed to copy terrain
                _speed[1] = _speed[0] * dX + _speed[2] * dZ;
            }
            else
            {
                GroundCollisionBuffer gCollision;
                // Suspension (as for wheeled vehicles, Car.cpp): each land contact
                // point a spring and a damper from the tank's weight, settling `kSag`
                // at the height it stood before; GHOSTPOINT_STOCK_SUSPENSION the old
                // stiff contacts
                const bool springs = !stockSuspension && prec < SimulateVisibleNear && GetShape()->LandContactLevel();
                const float kSag = 0.07f, kRestUnder = 0.027f;
                const float extra = springs ? kSag - kRestUnder : 0.0f; // (looked for further)
                if (prec >= SimulateVisibleNear)
                {
                    GLandscape->GroundCollisionPlane(gCollision, this, moveTrans, UNDER_OFFSET, softFactor);
                }
                else
                {
                    GLandscape->GroundCollision(gCollision, this, moveTrans, UNDER_OFFSET + extra, softFactor);
                }
                _landContact = false;
                _waterContact = false;
#define MAX_UNDER 0.4f

                Shape* lcLevel = GetShape()->LandContactLevel();
                if (!lcLevel)
                {
                    lcLevel = GetShape()->GeometryLevel();
                }
                int lcPoints = lcLevel ? lcLevel->NPoints() : 6;
                saturateMax(lcPoints, gCollision.Size());

                const float coefNPoints = 9.0f / lcPoints;
                const float wShare = GetMass() * G_CONST / floatMax(lcLevel ? lcLevel->NPoints() : 6, 1);
                const float kSpring = wShare / kSag;
                const float cDamp = 2.0f * 0.3f * sqrtf(kSpring * wShare / G_CONST);

                float maxUnder = 0;
                for (int i = 0; i < gCollision.Size(); i++)
                {
                    // info.pos is world space
                    UndergroundInfo& info = gCollision[i];
                    const bool spring = springs && info.type != GroundWater && info.level == GetShape()->FindLandContactLevel();
                    float comp = 0;
                    if (springs)
                    {
                        comp = info.under;
                        info.under -= extra; // (the old measure for everything else)
                        if (!spring && info.under < 0)
                        {
                            continue;
                        }
                    }
                    // we consider two forces
                    if (info.under < 0 && !spring)
                    {
                        continue;
                    }
                    if (info.type == GroundWater)
                    {
                        _waterContact = true;
                        // simulate swimming force
                        // const float coefNPoints=3;
                        // first is water is "pushing" everything up - causing some momentum
                        saturateMax(maxUnderWater, info.under);

                        pForce = Vector3(0, 15000 * info.under * coefNPoints, 0);
                        if (!Type()->_canFloat)
                        {
                            pForce *= 0.3f;
                        }
                        pCenter = info.pos - wCenter;
                        torque += pCenter.CrossProduct(pForce);
                        totForce += pForce;

                        // add stabilizing torque
                        // stabilized means DirectionUp() is (0,1,0)
                        Vector3 stabilize = VUp - moveTrans.DirectionUp();
                        torque += Vector3(0, coefNPoints * 1.8f * GetMass(), 0).CrossProduct(stabilize);

#if ARROWS
                        AddForce(wCenter + pCenter, pForce * InvMass());
#endif

                        // second is "water friction" - causing no momentum
                        pForce[0] = speed[0] * fabs(speed[0]) * 15;
                        pForce[1] = speed[1] * fabs(speed[1]) * 15 + speed[1] * 40;
                        pForce[2] = speed[2] * fabs(speed[2]) * 6;

                        pForce = DirectionModelToWorld(pForce * info.under) * GetMass() * (coefNPoints / 350);
#if ARROWS
                        AddForce(wCenter + pCenter, -pForce * InvMass());
#endif
                        friction += pForce;
                        torqueFriction += _angMomentum * 0.15f;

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
                        float under = floatMin(floatMax(info.under, 0.0f), MAX_UNDER_FORCE);

                        // const float coefNPoints=1.5f;
                        //  one is ground "pushing" everything out - causing some momentum
                        Vector3 dirOut = Vector3(0, info.dZ, 1).CrossProduct(Vector3(1, info.dX, 0)).Normalized();
                        pCenter = info.pos - wCenter;
                        if (spring)
                        {
                            const float vn = (_speed + _angVelocity.CrossProduct(pCenter)).DotProduct(dirOut);
                            const float cNow = cDamp * (vn > 0 ? 1.6f : 0.8f) * (comp > kSag + 0.05f ? 2.0f : 1.0f);
                            float n = kSpring * comp - cNow * vn;
                            if (comp > kSag + 0.07f)
                            {
                                n += kSpring * 6.0f * (comp - kSag - 0.07f); // (the bump stop)
                            }
                            pForce = dirOut * floatMax(n, 0.0f);
                        }
                        else
                        {
                            pForce = dirOut * GetMass() * 40.0f * under * coefNPoints;
                        }
                        torque += pCenter.CrossProduct(pForce);
                        // to do: analyze ground reaction force
                        totForce += pForce;

#if ARROWS
                        AddForce(wCenter + pCenter, pForce * under * InvMass());
#endif

                        // friction
                        LandFriction(friction, torqueFriction, torque, brakeFriction, fSpeed, speed, pCenter,
                                     coefNPoints, info.texture);
                        // select roughest texture
                        if (!texture || info.texture && info.texture->Roughness() > texture->Roughness())
                        {
                            texture = info.texture;
                        }
                    }
                }
                if (maxUnder > MAX_UNDER)
                {
                    // it is neccessary to move object immediatelly
                    Matrix4 transform = moveTrans.Transform();
                    Point3 newPos = transform.Position();
                    float moveUp = maxUnder - MAX_UNDER;
                    newPos[1] += moveUp;
                    transform.SetPosition(newPos);
                    moveTrans.SetTransform(transform);
                    // we move up - we have to maintain total energy
                    // what potential energy will gain, kinetic must loose
                    const float crashLimit = 0.3f;
                    if (moveUp > crashLimit)
                    {
                        crash += moveUp - crashLimit;
                    }
                    float potentialGain = moveUp * GetMass();
                    float oldKinetic = GetMass() * _speed.SquareSize() * 0.5f; // E=0.5*m*v^2
                    // kinetic to potential conversion is not 100% effective
                    float crashFactor = (moveUp - crashLimit) * 4 + 1.5f;
                    saturateMax(crashFactor, 2.5f);
                    float newKinetic = oldKinetic - potentialGain * crashFactor;
                    float newSpeedSize2 = newKinetic * InvMass() * 2;
                    if (newSpeedSize2 <= 0 || oldKinetic <= 0)
                    {
                        _speed = VZero;
                    }
                    else
                    {
                        _speed *= sqrt(newSpeedSize2 * _speed.InvSquareSize());
                    }
                }
            }

            // weight transfer (see Car.cpp): the tracks push the hull round a turn
            // and slow it at the ground, below the centre of mass, so it squats
            // as it pulls away, dips its nose braking and leans out of a turn
            if (!stockSuspension && _landContact && !_waterContact)
            {
                // (from what the tracks do, not the hull's own motion, which fed
                // back: the change of forward speed, and the turn's pull round,
                // smoothed over a quarter second and kept within 0.6 g)
                const Vector3 up = moveTrans.DirectionUp();
                const Vector3 fwd = moveTrans.Direction();
                const float vz = ModelSpeed().Z();
                const float aLong = deltaT > 0 ? (vz - _wtPrevVz) / deltaT : 0.0f;
                _wtPrevVz = vz;
                const Vector3 aTurn = (up * up.DotProduct(_angVelocity)).CrossProduct(fwd * vz);
                Vector3 aNow = fwd * aLong + aTurn;
                // (kept within 0.35 g: a tank leans and dips, it doesn't tip;
                // a bump that stops the tracks dead was read as a hard brake)
                if (aNow.SquareSize() > Square(3.5f))
                {
                    aNow = aNow.Normalized() * 3.5f;
                }
                _wtAccel += (aNow - _wtAccel) * floatMin(1.0f, deltaT * 4.0f);
                Shape* lc = GetShape()->LandContactLevel();
                const float h = 0.5f * floatMax(GetCenterOfMass().Y() - (lc ? lc->Min().Y() : 0.0f), 0.5f);
                // (the tank one rides on stands on its many contact springs, stiffer
                // in pitch and roll than the simple simulation's one-point hold)
                const float ride = UseSimpleSimulation(prec) ? 1.0f : 1.5f;
                // (none once it leans far: fading out from 12 to 22 degrees of
                // tilt, it can't lever a tank already on a slope or a bank over.
                // GHOSTPOINT_TANK_WT scales it, 0 none)
                static const float wtScale =
                    std::getenv("GHOSTPOINT_TANK_WT") ? float(atof(std::getenv("GHOSTPOINT_TANK_WT"))) : 1.0f;
                const float tiltCos = up.Y();
                const float upright = floatMin(1.0f, floatMax(0.0f, (tiltCos - 0.927f) / (0.978f - 0.927f)));
                torque += (up * -h).CrossProduct(_wtAccel * (GetMass() * ride * upright * wtScale));
            }
            static const bool dbgSusp = std::getenv("GPDBG_SUSPENSION") != nullptr;
            if (dbgSusp && prec < SimulateVisibleFar)
            {
                _dbgSuspT += deltaT;
                if (_dbgSuspT >= 0.25f)
                {
                    _dbgSuspT = 0;
                    const float pitch = asinf(floatMax(-1.0f, floatMin(moveTrans.Direction().Y(), 1.0f))) * (180.0f / H_PI);
                    const float roll = asinf(floatMax(-1.0f, floatMin(moveTrans.DirectionAside().Y(), 1.0f))) * (180.0f / H_PI);
                    LOG_INFO(Physics, "Suspension {} t {:.2f} v {:.1f} pitch {:.2f} roll {:.2f} simple {}",
                             (const char*)GetType()->GetName(), Glob.time.toFloat(), _speed.Size(), pitch, roll,
                             UseSimpleSimulation(prec) ? 1 : 0);
                }
            }
            force += totForce;
            float crashTreshold = 30 * GetMass(); // 3G
            float forceCrash = 0;
            if (totForce.SquareSize() > Square(crashTreshold))
            {
                forceCrash = (totForce.Size() - crashTreshold) * InvMass() * (1.0f / 100);
            }
            crash += forceCrash;
            if (crash > 0.1f)
            {
                if (Glob.time > _disableDammageUntil)
                {
                    // crash boom bang state - impact speed too high
                    _doCrash = CrashLand;
                    if (_objectContact)
                    {
                        _doCrash = CrashObject;
                    }
                    if (_waterContact)
                    {
                        _doCrash = CrashWater;
                    }
                    _crashVolume = crash * 0.5f;
                    if (_doCrash == CrashWater)
                    {
                        crash *= 0.1f;
                    }
                }
            }
            if (!Type()->_canFloat)
            {
                const float maxFord = 1.8f;
                if (maxUnderWater > maxFord)
                {
                    float dammage = (maxUnderWater - maxFord) * 0.5f;
                    saturateMin(dammage, 0.2f);
                    LocalDammage(nullptr, this, VZero, dammage * deltaT, GetRadius());
                }
            }
        }

        if (_objectContact)
        {
            _turretFrontUntil = Glob.time + 30;
        }
        // apply all forces
        // handle special case: brake is on, speed is very low and total forces are low
        Vector3 frictionedForce = AddFriction(force, -friction);
        Vector3 frictionedTorque = AddFriction(torque, -torqueFriction);
        float staticFriction = 0;
        if (_pilotBrake && _landContact)
        {
            staticFriction = GetMass() * G_CONST * 0.5f; // assume brakes can hold 0.5 G
        }
        ApplyForces(deltaT, force, torque, friction, torqueFriction, staticFriction);

        bool stopCondition = false;
        if (_pilotBrake && _landContact && !_waterContact && !_objectContact)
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

        // simulate track drawing
        if (EnableVisualEffects(prec))
        {
            if (DirectionUp().Y() >= 0.3f)
            {
                _track.Update(*this, deltaT, !_landContact);
            }
            if (_landContact)
            {
                float dust = texture ? texture->Dustness() * 0.7f : 0.1f;
                // check texture under
                Vector3 lPos = PositionModelToWorld(_track.LeftPos() + Vector3(+0.5f, 0.1f, 0));
                Vector3 rPos = PositionModelToWorld(_track.RightPos() + Vector3(-0.5f, 0.1f, 0));
                float dSoft = floatMax(dust, 0.003f);

                float lDensity = (speedSize * 0.5f + fabs(_thrustL)) * dSoft;
                float rDensity = (speedSize * 0.5f + fabs(_thrustL)) * dSoft;

                saturateMin(lDensity, 1);
                saturateMin(rDensity, 1);
                float dustColor = dSoft * 8;
                saturate(dustColor, 0, 1);
                Color color = GroundDustColor(lPos) * dustColor + Color(0.5f, 0.5f, 0.5f) * (1 - dustColor);
                _leftDust.SetColor(color);
                _rightDust.SetColor(color);
                // (in the snow: little dust, powder and clumps behind the tracks; Yev 12-02)
                const float snowK = EffectTuning::VehicleSnowGround();
                lDensity *= 1.0f - snowK; // (no dust from snow)
                rDensity *= 1.0f - snowK; // (no dust from snow)
                if (snowK > 0.01f)
                {
                    EffectTuning::SimulateVehicleSnow(_leftSnow, _leftClumps, lPos - Direction() * 0.3f, _speed, speedSize, snowK, deltaT);
                    EffectTuning::SimulateVehicleSnow(_rightSnow, _rightClumps, rPos - Direction() * 0.3f, _speed, speedSize, snowK, deltaT);
                }
                if (lDensity > 0.2f)
                {
                    _leftDust.Simulate(lPos + _speed * 0.2f, Speed() * 0.25f, lDensity, deltaT);
                }
                if (rDensity > 0.2f)
                {
                    _rightDust.Simulate(rPos + _speed * 0.2f, Speed() * 0.25f, rDensity, deltaT);
                }
                if (_fireDustTimeLeft > 0)
                {
                    float phase = 1 - _fireDustTimeLeft * _invFireDustTimeTotal;
                    const float thold = 0.02f;
                    if (phase > thold)
                    {
                        phase = (1 - phase) * (1 / (1 - thold));
                    }
                    else
                    {
                        phase = phase * (1 / thold);
                    }
                    float density = phase * dSoft * 1.5f;
                    saturateMin(density, 1);
                    Vector3 dustPos = (lPos + rPos) * 0.5f + GetWeaponDirection(0) * 6;
                    Vector3 dustSpeed(GRandGen.RandomValue() - 0.5f, GRandGen.RandomValue() * 0.8f + 0.2f,
                                      GRandGen.RandomValue() - 0.5f);
                    _fireDust.SetColor(color);
                    _fireDust.Simulate(dustPos, dustSpeed, density, deltaT);
                    _fireDustTimeLeft -= deltaT;
                }
            }
            if (_waterContact)
            {
                if (Type()->_canFloat)
                {
                    Vector3 lPos = PositionModelToWorld(Vector3(+0.3f, 0, -3.2f));
                    Vector3 rPos = PositionModelToWorld(Vector3(-0.3f, 0, -3.2f));
                    lPos[1] = GLOB_LAND->GetSeaLevel(); // sea level
                    rPos[1] = GLOB_LAND->GetSeaLevel();
                    float dens = floatMin(speedSize * 0.3f, 0.7f);
                    float densL = fabs(_thrustL) + dens;
                    float densR = fabs(_thrustR) + dens;
                    saturateMin(densL, 1);
                    saturateMin(densR, 1);
                    float coefL = _thrustL * 0.3f;
                    float coefR = _thrustR * 0.3f;
                    saturateMax(coefL, 0.05f);
                    saturateMax(coefR, 0.05f);
                    Vector3 spdL = Speed() * 0.1f - DirectionModelToWorld(Vector3(0, 0, 4) * coefL);
                    Vector3 spdR = Speed() * 0.1f - DirectionModelToWorld(Vector3(0, 0, 4) * coefR);
                    //_leftWater.Simulate(lPos+_speed*0.5,spdL,densL,deltaT);
                    //_rightWater.Simulate(rPos+_speed*0.5,spdR,densR,deltaT);
                    _leftWater.Simulate(lPos, spdL, densL, deltaT);
                    _rightWater.Simulate(rPos, spdR, densR, deltaT);
                }
            }
        }

        SimulateExhaust(deltaT, prec);

        // simulate pilot's head movement
        if (prec <= SimulateCamera)
        {
            _head.Move(deltaT, moveTrans, *this);
        }

        StabilizeTurrets(Transform().Orientation(), moveTrans.Orientation(), oldTurretTrans);

        Move(moveTrans);
        DirectionWorldToModel(_modelSpeed, _speed);
    } // if (!GetStopped() && !isStatic)

    base::Simulate(deltaT, prec);
}

inline Matrix4 Tank::TurretTransform() const
{
    int memory = GetShape()->FindMemoryLevel();
    int sel = Type()->_mainTurret._body.GetSelection(memory);
    if (sel >= 0)
    {
        Matrix4 mat = MIdentity;
        AnimateMatrix(mat, memory, sel);
        return mat;
    }
    return MIdentity;
}

Matrix4 Tank::GunTurretTransform() const
{
    int memory = GetShape()->FindMemoryLevel();
    int sel = Type()->_mainTurret._gun.GetSelection(memory);
    if (sel >= 0)
    {
        Matrix4 mat = MIdentity;
        AnimateMatrix(mat, memory, sel);
        return mat;
    }
    return MIdentity;
}

Matrix4 Tank::LauncherTransform() const
{
    const Vector3& axis = Type()->_launcherAxis;
    return TurretTransform() * Matrix4(MTranslation, axis) * Matrix4(MRotationX, -_launcherElev) *
           Matrix4(MTranslation, -axis);
}

inline Matrix4 Tank::ObsTransform() const
{
    int memory = GetShape()->FindMemoryLevel();
    int sel = Type()->_comTurret._body.GetSelection(memory);
    if (sel >= 0)
    {
        Matrix4 mat = MIdentity;
        AnimateMatrix(mat, memory, sel);
        return mat;
    }
    return MIdentity;
}

Matrix4 Tank::CitvTransform() const
{
    const TurretType& type = Type()->_citvTurret;
    return TurretTransform() * _citvTurret.TurretTransform(type) * _citvTurret.GunTransform(type);
}

Matrix4 Tank::ObsGunTurretTransform() const
{
    int memory = GetShape()->FindMemoryLevel();
    int sel = Type()->_comTurret._gun.GetSelection(memory);
    if (sel >= 0)
    {
        Matrix4 mat = MIdentity;
        AnimateMatrix(mat, memory, sel);
        return mat;
    }
    return MIdentity;
}

bool Tank::AnimateTexture(int level, float phaseL, float phaseR, float speedL, float speedR)
{
    // animate tracks
    Shape* shape = _shape->Level(level);
    if (!shape)
    {
        return false;
    }

    // use _phaseL to modify u,v mapping of the faces
    // we need some textyre to be able to perform konversion to physical
    Type()->_leftOffset.UVOffset(_shape, 0, -_phaseL, level);
    Type()->_rightOffset.UVOffset(_shape, 0, -_phaseR, level);

    return false; // no alpha change
}

bool Tank::IsAnimated(int level) const
{
    return true;
}
bool Tank::IsAnimatedShadow(int level) const
{
    // a stopped (unsimulated) vehicle cannot change pose
    return !ShadowPoseFrozen();
}

void Tank::AnimateMatrix(Matrix4& mat, int level, int selection) const
{
    const TankType* type = Type();
    _comTurret.AnimateMatrix(type->_comTurret, mat, this, level, selection);
    if (type->_hasCitv)
    {
        _citvTurret.AnimateMatrix(type->_citvTurret, mat, this, level, selection);
    }
    _mainTurret.AnimateMatrix(type->_mainTurret, mat, this, level, selection);
}

Vector3 Tank::AnimatePoint(int level, int index) const
{
    Shape* shape = _shape->Level(level);
    if (!shape)
    {
        return VZero;
    }
    shape->SaveOriginalPos();

    Vector3 pos = shape->OrigPos(index);

    _comTurret.AnimatePoint(Type()->_comTurret, pos, this, level, index);
    if (Type()->_hasCitv)
    {
        _citvTurret.AnimatePoint(Type()->_citvTurret, pos, this, level, index);
    }
    _mainTurret.AnimatePoint(Type()->_mainTurret, pos, this, level, index);

    return pos;
}

void Tank::Animate(int level)
{
    Shape* shape = _shape->Level(level);
    if (!shape)
    {
        return;
    }
    // set gun and turret to correct position
    // calculate animation transformation
    // turret transformation
    const TankType* type = Type();

    _mainTurret.Animate(type->_mainTurret, this, level);
    _comTurret.Animate(type->_comTurret, this, level);
    if (type->_hasCitv)
    {
        _citvTurret.Animate(type->_citvTurret, this, level);
    }
    // (the launcher: with the turret, on its own elevation)
    if (type->_hasLauncher)
    {
        type->_launcher.Transform(_shape, LauncherTransform(), level);
    }
    // (its reactive armour's blocks gone: blown off, shrunk away inside it)
    for (size_t i = 0; i < _eraState.size() && i < type->_era.size(); i++)
    {
        if (_eraState[i] < 0)
        {
            shape->SaveOriginalPos();
            type->_era[i].section.TransformOver(_shape, Matrix4(MScale, 0.001f), level);
        }
    }

    // the barrel recoiling (already moved with the gun): a quick slide back
    // along the bore, then forward again. Only what is drawn: the geometry
    // levels stay put, so the barrel never collides with its own gun.
    const bool drawnLevel = level != _shape->FindGeometryLevel() && level != _shape->FindFireGeometryLevel() &&
                            level != _shape->FindViewGeometryLevel() && level != _shape->FindMemoryLevel() &&
                            level != _shape->FindLandContactLevel();
    if (drawnLevel && type->_barrelRecoilDistance > 0 && type->_barrelRecoil.GetSelection(level) >= 0)
    {
        const float t = (Glob.uiTime - _barrelRecoilStart) / type->_barrelRecoilTime;
        if (t >= 0 && t < 1)
        {
            const float back = t < 0.25f ? t / 0.25f : (1 - t) / 0.75f;
            const Vector3 bore = GunTurretTransform().Rotate(type->_gunDir);
            shape->SaveOriginalPos();
            type->_barrelRecoil.TransformOver(_shape, Matrix4(MTranslation, bore * (-back * type->_barrelRecoilDistance)),
                                              level);
        }
    }
    // a howitzer's breech: back with the barrel, held there after the barrel
    // has run out again, then forward
    if (drawnLevel && type->_hasBreech && type->_breech.GetSelection(level) >= 0)
    {
        const float T = type->_barrelRecoilTime, since = Glob.uiTime - _barrelRecoilStart;
        const float hold = 0.25f * T + type->_breechHold;
        float back = 0;
        if (since >= 0 && since < 0.25f * T)
        {
            back = since / (0.25f * T);
        }
        else if (since >= 0.25f * T && since < hold)
        {
            back = 1;
        }
        else if (since >= hold && since < hold + type->_breechReturn)
        {
            back = 1 - (since - hold) / type->_breechReturn;
        }
        if (back > 0)
        {
            const Vector3 bore = GunTurretTransform().Rotate(type->_gunDir);
            shape->SaveOriginalPos();
            type->_breech.TransformOver(_shape, Matrix4(MTranslation, bore * (-back * type->_barrelRecoilDistance)), level);
        }
    }
    // its pistons, each turned about its own end to lie on the line between
    // them (the inner, on the gun's frame, already elevated with it)
    if (drawnLevel && type->_hasPistons && type->_pistonInner.GetSelection(level) >= 0)
    {
        const Matrix4 turret = TurretTransform(), gun = GunTurretTransform();
        const Matrix4 toTurret = turret.InverseScaled();
        const Vector3 inner = type->_pistonInnerAxis, outer = type->_pistonOuterAxis;
        const Vector3 innerNow = toTurret.FastTransform(gun.FastTransform(inner)); // (turret space)
        const Vector3 rest = outer - inner, now = outer - innerNow;
        // (the inner's own direction now: the rest line turned with the gun)
        const Vector3 innerDir = toTurret.Rotate(gun.Rotate(rest));
        auto turnFor = [&](Vector3Par from, Vector3Par to)
        {
            // (the turn about the turret's x axis taking `from` onto `to`)
            const float a = std::atan2(to.Y(), to.Z()) - std::atan2(from.Y(), from.Z());
            return (Matrix3(MRotationX, -a) * from).Distance2(to) < (Matrix3(MRotationX, a) * from).Distance2(to)
                       ? -a
                       : a;
        };
        const float outerTurn = turnFor(rest, now), innerTurn = turnFor(innerDir, now);
        auto about = [&](Vector3Par p, float angle)
        { return turret * Matrix4(MTranslation, p) * Matrix4(MRotationX, angle) * Matrix4(MTranslation, -p) * toTurret; };
        shape->SaveOriginalPos();
        type->_pistonOuter.TransformOver(_shape, about(outer, outerTurn), level);
        type->_pistonInner.TransformOver(_shape, about(innerNow, innerTurn), level);
    }
    // the commander's machine gun's barrel back and forward with each shot (the M2's)
    if (drawnLevel && type->_comBarrelDistance > 0 && type->_comBarrel.GetSelection(level) >= 0)
    {
        const float t = (Glob.uiTime - _comFireStart) / type->_comBarrelTime;
        if (t >= 0 && t < 1)
        {
            const float back = t < 0.3f ? t / 0.3f : (1 - t) / 0.7f;
            const Vector3 bore = ObsGunTurretTransform().Rotate(type->_comGunDir);
            shape->SaveOriginalPos();
            type->_comBarrel.TransformOver(_shape, Matrix4(MTranslation, bore * (-back * type->_comBarrelDistance)), level);
        }
    }
    // (a belt on a tank with a commander's machine gun is his gun's: pulled in by
    // its shots, its rounds and box by its magazine)
    const int beltSlot = CommanderGunSlot();
    // its belt pulled one round in by each shot (drawn levels only, as the barrel)
    if (drawnLevel && type->_beltRounds.Size() >= 2)
    {
        constexpr float BeltPullTime = 0.05f; // (quicker than the gun fires)
        const float progress = (Glob.uiTime - (beltSlot >= 0 ? _comFireStart : _barrelRecoilStart)) / BeltPullTime;
        if (progress >= 0 && progress < 1)
        {
            const Animation* rounds[64];
            const int count = std::min(type->_beltRounds.Size(), 64);
            for (int i = 0; i < count; i++)
            {
                rounds[i] = &type->_beltRounds[i];
            }
            shape->SaveOriginalPos();
            ShiftBelt(_shape, level, rounds, count, progress, true);
        }
    }
    // its belt's box gone while it is changed, the belt's rounds as it runs out
    // the commander's NSV: stowed while he is in, turned round with him out at it
    if (type->_nsvOut.GetSelection(level) >= 0 || type->_nsvIn.GetSelection(level) >= 0)
    {
        const bool out = !IsCommanderHidden() && Commander();
        out ? type->_nsvIn.Hide(_shape, level) : type->_nsvIn.Unhide(_shape, level);
        out ? type->_nsvOut.Unhide(_shape, level) : type->_nsvOut.Hide(_shape, level);
        out ? type->_cupolaIn.Hide(_shape, level) : type->_cupolaIn.Unhide(_shape, level);
        out ? type->_cupolaOut.Unhide(_shape, level) : type->_cupolaOut.Hide(_shape, level);
    }
    if (drawnLevel && (type->_beltRounds.Size() > 0 || type->_ammoBox.GetSelection(level) >= 0))
    {
        const int selected = beltSlot >= 0 ? beltSlot : SelectedWeapon() >= 0 ? SelectedWeapon() : 0;
        const Magazine* magazine = selected < NMagazineSlots() ? GetMagazineSlot(selected)._magazine.GetRef() : nullptr;
        // (the T-72's: its working gun's box and belt only while he is out at it,
        // the gun stowed otherwise)
        const bool stowed = type->_nsvOut.GetSelection(level) >= 0 && !(!IsCommanderHidden() && Commander());
        const bool changing = !magazine || magazine->_reloadMagazine > 0 || stowed;
        const int left = magazine ? static_cast<int>(magazine->_ammo) : 0;
        if (std::getenv("GPDBG_BELT") && level == 0)
        {
            static float last = -10;
            if (Glob.time.toFloat() - last > 1)
            {
                last = Glob.time.toFloat();
                int shown = 0;
                for (int i = 0; i < type->_beltRounds.Size(); i++)
                {
                    shown += !changing && left >= type->_beltRoundNumber[i] ? 1 : 0;
                }
                LOG_INFO(AI, "GPDBG belt slot {} left {} changing {} rounds shown {} of {} box {}", selected, left,
                         changing, shown, type->_beltRounds.Size(), type->_ammoBox.GetSelection(level) >= 0);
            }
        }
        if (type->_ammoBox.GetSelection(level) >= 0)
        {
            if (changing)
            {
                type->_ammoBox.Hide(_shape, level);
            }
            else
            {
                type->_ammoBox.Unhide(_shape, level);
            }
        }
        for (int i = 0; i < type->_beltRounds.Size(); i++)
        {
            if (changing || left < type->_beltRoundNumber[i])
            {
                type->_beltRounds[i].Hide(_shape, level);
            }
            else
            {
                type->_beltRounds[i].Unhide(_shape, level);
            }
        }
    }

    // a round changed (the TOW): the clamp open, the spent round gone, the new
    // one slid in along the bore, the clamp closed
    if (drawnLevel && type->_loadRound.GetSelection(level) >= 0)
    {
        const float p = LoadProgress();
        const bool open = p >= LoadClampOpen && p < LoadClampClosed;
        if (type->_loadLockOpen.GetSelection(level) >= 0)
        {
            open ? type->_loadLockOpen.Unhide(_shape, level) : type->_loadLockOpen.Hide(_shape, level);
        }
        if (type->_loadLockClosed.GetSelection(level) >= 0)
        {
            open ? type->_loadLockClosed.Hide(_shape, level) : type->_loadLockClosed.Unhide(_shape, level);
        }
        // (no spent case: fired, the rail bare until the next is in; none left)
        bool spent = false;
        if (type->_loadCasing.GetLength() == 0)
        {
            const int slot = LoadSlot();
            const Magazine* magazine = slot < NMagazineSlots() ? GetMagazineSlot(slot)._magazine.GetRef() : nullptr;
            spent = !magazine || (p < 0 && magazine->_ammo <= 0) || (p >= 0 && p < LoadRoundIn);
        }
        // (a fired missile's tube of its own, "fired_round": shown from the shot
        // till it is thrown out at the change, the loaded round meanwhile gone
        // until the new one goes in)
        bool fired = false;
        if (type->_loadFired.GetSelection(level) >= 0)
        {
            const int slot = LoadSlot();
            const Magazine* magazine = slot < NMagazineSlots() ? GetMagazineSlot(slot)._magazine.GetRef() : nullptr;
            const bool shot = !magazine || (p < 0 && magazine->_ammo <= 0);
            fired = shot || (p >= 0 && p < LoadCaseOut);
            spent = spent || shot || (p >= 0 && p < LoadRoundIn);
            fired ? type->_loadFired.Unhide(_shape, level) : type->_loadFired.Hide(_shape, level);
        }
        const bool sliding = p >= LoadRoundIn && p < LoadRoundSeated;
        // (the Fagot's: the carried round, its front closed, sliding in; the
        // loaded one, its front open, once it is seated)
        const bool closed = type->_loadRoundClosed.GetSelection(level) >= 0;
        const bool gone = spent || (p >= LoadCaseOut && p < LoadRoundIn) || (closed && sliding);
        gone ? type->_loadRound.Hide(_shape, level) : type->_loadRound.Unhide(_shape, level);
        if (closed)
        {
            sliding ? type->_loadRoundClosed.Unhide(_shape, level) : type->_loadRoundClosed.Hide(_shape, level);
        }
        if (sliding)
        {
            const float back = 1 - (p - LoadRoundIn) / (LoadRoundSeated - LoadRoundIn);
            const Vector3 bore = GunTurretTransform().Rotate(type->_gunDir);
            shape->SaveOriginalPos();
            const AnimationSection& in = closed ? type->_loadRoundClosed : type->_loadRound;
            in.TransformOver(_shape, Matrix4(MTranslation, bore * (-back * type->_loadRoundLength)), level);
        }
    }

    // a mortar's round dropped: the magazine's own, held at the muzzle a moment,
    // then sliding in tail first, gone down the tube (the rest of the drop)
    if (drawnLevel && type->_dropRounds.Size() > 0)
    {
        const int slot = _dropTime >= 0 ? _dropWeapon : -1;
        const Magazine* magazine =
            slot >= 0 && slot < NMagazineSlots() ? GetMagazineSlot(slot)._magazine.GetRef() : nullptr;
        const float t = _dropTime;
        const float hold = 0.15f, slide = 0.35f;
        for (int i = 0; i < type->_dropRounds.Size(); i++)
        {
            const AnimationSection& round = type->_dropRounds[i];
            if (round.GetSelection(level) < 0)
            {
                continue;
            }
            const bool mine = magazine && magazine->_type &&
                              !strcmpi(magazine->_type->GetName(), type->_dropMagazines[i]);
            if (!mine || t < 0 || t > hold + slide)
            {
                round.Hide(_shape, level);
                continue;
            }
            round.Unhide(_shape, level);
            const float k = t <= hold ? 0.0f : (t - hold) / slide;
            const Vector3 bore = GunTurretTransform().Rotate(type->_gunDir);
            shape->SaveOriginalPos();
            round.TransformOver(_shape, Matrix4(MTranslation, bore * (-k * k * type->_dropRoundLength * 1.3f)),
                                level);
        }
    }

    float value = 0.5f * Glob.time.toFloat();
    value = value - toIntFloor(value);
    Type()->_radarIndicator.SetValue(_shape, level, value);
    Vector3 dir = GetWeaponDirection(0);
    value = atan2(dir.X(), dir.Z());
    Type()->_watch.SetTime(_shape, level, Glob.clock);

    // note: turret indicator is always mounted on turret
    if (Type()->_turretIndicator.GetSelection(level) >= 0)
    {
        Matrix4 rot;
        Type()->_turretIndicator.GetRotationForValue(rot, level, value);
        // combine indicator with turret animation
        Matrix4 turRot = _mainTurret.TurretTransform(type->_mainTurret);
        Type()->_turretIndicator.Transform(_shape, rot, level);
    }

    // assume driver is not bound to any turret
    type->_hatchDriver.Open(MIdentity, _shape, level, 1.0f - _driverHidden);
    int sel = type->_hatchCommander.GetSelection(level);
    if (sel >= 0)
    {
        Matrix4 mat = MIdentity;
        AnimateMatrix(mat, level, sel);
        type->_hatchCommander.Open(mat, _shape, level, 1.0f - _commanderHidden);
    }
    sel = type->_hatchCommanderOut.GetSelection(level);
    if (sel >= 0)
    {
        Matrix4 mat = MIdentity;
        AnimateMatrix(mat, level, sel);
        type->_hatchCommanderOut.Open(mat, _shape, level, 1.0f - _commanderHidden);
    }
    sel = type->_hatchGunner.GetSelection(level);
    if (sel >= 0)
    {
        Matrix4 mat = MIdentity;
        AnimateMatrix(mat, level, sel);
        type->_hatchGunner.Open(mat, _shape, level, 1.0f - _gunnerHidden);
    }

    if (_mGunFireFrames > 0 || Glob.uiTime < _mGunFireTime + 0.05f)
    {
        type->_animFire.Unhide(_shape, level);
        type->_animFire.SetPhase(_shape, level, _mGunFirePhase);
        _mGunFireFrames--;
    }
    else
    {
        type->_animFire.Hide(_shape, level);
    }

    base::Animate(level);

    Vector3 min = shape->MinOrig();
    Vector3 max = shape->MaxOrig();
    Vector3 bCenter = shape->BSphereCenterOrig();
    float bRadius = shape->BSphereRadiusOrig();
    // enlarge sure vehicle will fit it
    Vector3 factor(3, 1.2f, 1.2f);
    float sFactor = 2.5f;
    min = bCenter + factor.Modulate(min - bCenter);
    max = bCenter + factor.Modulate(max - bCenter);
    bRadius *= sFactor;
    shape->SetMinMax(min, max, bCenter, bRadius);

    AnimateTexture(level, _phaseL, _phaseR, _thrustL, _thrustR);

    Matrix4 rotL(MRotationX, _phaseL * 2 * H_PI);
    Matrix4 rotR(MRotationX, _phaseR * 2 * H_PI);
    for (int w = 0; w < type->_wheelsRotL.Size(); w++)
    {
        const AnimationWithCenter& anim = type->_wheelsRotL[w];
        anim.Apply(_shape, rotL, level);
    }
    for (int w = 0; w < type->_wheelsRotR.Size(); w++)
    {
        const AnimationWithCenter& anim = type->_wheelsRotR[w];
        anim.Apply(_shape, rotR, level);
    }
    // calculate offsets for all wheels
    typedef AutoArray<AnimationWithCenter> WheelArray;
    const WheelArray* wheelsLR[2] = {&type->_wheelsUpDownL, &type->_wheelsUpDownR};
    const WheelArray* tracksLR[2] = {&type->_tracksUpDownL, &type->_tracksUpDownR};

    for (int lr = 0; lr < 2; lr++)
    {
        const Matrix4& rot = lr ? rotL : rotR;
        const WheelArray* wheels = wheelsLR[lr];
        const WheelArray* tracks = tracksLR[lr];
        for (int w = 0; w < wheels->Size(); w++)
        {
            if (w >= tracks->Size())
            {
                continue;
            }
            const AnimationWithCenter* animW = &wheels->Get(w);
            const AnimationWithCenter* animT = &tracks->Get(w);
            if (!animT || !animW)
            {
                continue;
            }
            Vector3 centerT = animT->Center(level);
            Vector3 centerW = animW->Center(level);
            Vector3 wCenterT = PositionModelToWorld(centerT);
            // add surface randomization
            Vector3Val surfPos = wCenterT;
            float dX, dZ, bump; // dummy return values
            Texture* tex;
            float lY = GLandscape->BumpySurfaceY(surfPos.X(), surfPos.Z(), dX, dZ, tex, 1, bump);
            float radius = 0.1f;
            float dist = lY - surfPos.Y() + radius;
            saturate(dist, -0.05f, +0.3f);
            Matrix4 offset(MTranslation, Vector3(0, dist, 0));
            //

            Matrix4 trans = (offset * Matrix4(MTranslation, centerW) * rot * Matrix4(MTranslation, -centerW));

            animW->Transform(_shape, trans, level);
            animT->Transform(_shape, offset, level);
        }
    }
}

void Tank::Deanimate(int level)
{
    if (!_shape->Level(level))
    {
        return;
    }
    base::Deanimate(level);
    const TankType* type = Type();

    _mainTurret.Deanimate(type->_mainTurret, _shape, level);
    _comTurret.Deanimate(type->_comTurret, _shape, level);
    if (type->_hasCitv)
    {
        _citvTurret.Deanimate(type->_citvTurret, _shape, level);
    }
    type->_barrelRecoil.Restore(_shape, level);
    if (type->_hasLauncher)
    {
        type->_launcher.Restore(_shape, level);
    }
    for (size_t i = 0; i < _eraState.size() && i < type->_era.size(); i++)
    {
        if (_eraState[i] < 0)
        {
            type->_era[i].section.Restore(_shape, level);
        }
    }
    if (type->_comBarrel.GetSelection(level) >= 0)
    {
        type->_comBarrel.Restore(_shape, level);
    }
    type->_loadRound.Restore(_shape, level);
    if (type->_loadRoundClosed.GetSelection(level) >= 0)
    {
        type->_loadRoundClosed.Restore(_shape, level);
    }
    for (int i = 0; i < type->_dropRounds.Size(); i++)
    {
        type->_dropRounds[i].Restore(_shape, level);
    }
    for (int i = 0; i < type->_beltRounds.Size(); i++)
    {
        type->_beltRounds[i].Restore(_shape, level);
    }

    type->_hatchDriver.Restore(_shape, level);
    type->_hatchCommander.Restore(_shape, level);
    type->_hatchCommanderOut.Restore(_shape, level);
    type->_hatchGunner.Restore(_shape, level);
}

RString Tank::DiagText() const
{
    char buf[512];
    float dx, dz;
    Vector3 pos = Position();

    pos[1] = GLandscape->SurfaceYAboveWater(pos[0], pos[2], &dx, &dz);

    float slope = Direction().Z() * dz + Direction().X() * dx;

    snprintf(buf, sizeof(buf), "  Slope %.0f %%, %s %.2f,%.2f", slope * 100, _pilotBrake ? "B " : "E ", _thrustLWanted,
             _thrustRWanted);

    return base::DiagText() + RString(buf);
}

void Tank::Draw(int level, ClipFlags clipFlags, const FrameBase& frame)
{
    if (level == LOD_INVISIBLE)
    {
        return; // invisible LOD
    }
    base::Draw(level, clipFlags, frame);
}

#if ALPHA_SPLIT
void Tank::DrawAlpha(int level, ClipFlags clipFlags, const FrameBase& frame)
{
    base::Draw(level, clipFlags);
}
#endif

void Tank::Eject(AIUnit* unit)
{
    base::Eject(unit);
}

void Tank::FakePilot(float deltaT) {}

void Tank::JoystickPilot(float deltaT)
{
    auto& input = InputSubsystem::Instance();
    _thrustRWanted = _thrustLWanted = input.GetStickForward();

    float stickLeft = input.GetStickLeft();
    _thrustRWanted -= stickLeft;
    _thrustLWanted += stickLeft;

    Limit(_thrustRWanted, -1, 1);
    Limit(_thrustLWanted, -1, 1);

    if (fabs(_thrustLWanted) + fabs(_thrustRWanted) < 0.1f && fabs(_modelSpeed.Z()) < 5.0f)
    {
        _pilotBrake = true;
    }
    else
    {
        _pilotBrake = ModelSpeed()[2] * (_thrustLWanted + _thrustRWanted) < -4;
        if (fabs(_thrustLWanted) + fabs(_thrustRWanted) > 0.1f)
        {
            CancelStop();
            EngineOn();
        }
    }
}

void Tank::SuspendedPilot(AIUnit* unit, float deltaT) {}

void Tank::KeyboardPilot(AIUnit* unit, float deltaT)
{
    auto& input = InputSubsystem::Instance();
    if (input.IsJoystickActive())
    {
        JoystickPilot(deltaT);
        return;
    }

    constexpr InputContext ctx = InputContext::TankDriver;
    float forward = (input.GetMoveForward(ctx) - input.GetAction(ctx, UAMoveBack)) * 0.75f;
    forward += input.GetMoveFastForward(ctx);
    forward += input.GetAction(ctx, UAMoveSlowForward) * 0.33f;

    if (ModelSpeed()[2] > 2 && forward < -0.5)
    {
        _backwardUsedAsBrake = true;
    }
    else if (forward >= 0)
    {
        _backwardUsedAsBrake = false;
    }

    if (ModelSpeed()[2] < -2 && forward > +0.5)
    {
        _forwardUsedAsBrake = true;
    }
    else if (forward <= 0)
    {
        _forwardUsedAsBrake = false;
    }

    bool brake = _backwardUsedAsBrake || _forwardUsedAsBrake;
    if (brake)
    {
        forward = -ModelSpeed()[2] * 10;
        saturate(forward, -1, 1);
        if (_speed.SquareSize() < 0.2f)
        {
            _parkingBrake = true;
            _backwardUsedAsBrake = _forwardUsedAsBrake = false;
        }
    }
    else
    {
        if (fabs(forward) > 0.25f)
        {
            _parkingBrake = false;
        }
    }

    _thrustRWanted = _thrustLWanted = forward;

    bool internalCamera = IsGunner(GWorld->GetCameraType());
    bool mouseControl = internalCamera && input.IsMouseTurnActive() && !input.IsLookAroundEnabled();
    bool fullTurn = fabs(_thrustLWanted + _thrustRWanted) < 0.01f;

    float estT = mouseControl ? 0.75f : 0.25f;

    if (!fullTurn)
    {
        estT *= 2;
    }

    // estimate heading
    Matrix3Val orientation = Orientation();
    Matrix3Val derOrientation = _angVelocity.Tilda() * orientation;
    Matrix3Val estOrientation = orientation + derOrientation * estT;
    Vector3Val estDirection = estOrientation.Direction();

    float curHeading = atan2(Direction()[0], Direction()[2]);
    float estHeading = atan2(estDirection[0], estDirection[2]);

    float turnWanted = 0;

    if (mouseControl)
    {
        // last input from mouse - use mouse controls
        // _mouseTurnWanted is difference from current heading

        Vector3 relDir(VMultiply, DirWorldToModel(), _mouseDirWanted);
        float mTurnWanted = atan2(relDir.X(), relDir.Z());

        turnWanted = AngleDifference(curHeading + mTurnWanted, estHeading);
    }
    else
    {
        // note: keys give wanted turning speed, not turning acceleration
        float turnKey = input.GetAction(ctx, UATurnRight) - input.GetAction(ctx, UATurnLeft);
        // when moving fast, we want to turn slowly

        float slow = floatMax(0, 1 - fabs(ModelSpeed().Z()) * (1.0f / 20));

        float factor = 1 - slow * 0.5f;
        turnWanted = AngleDifference(curHeading + turnKey * factor, estHeading);
    }

    // special case - tank moving fast and players wants to brake
    // in such situation tank is usually out of control
    // we need to brake first and turn later
    float bFactor = ModelSpeed()[2] * forward;
    // GlobalShowMessage(100,"bFactor %.2f",bFactor);
    if (bFactor < -7)
    {
        saturate(turnWanted, -0.05f, 0.05f);
    }

    _thrustLWanted -= turnWanted * 8;
    _thrustRWanted += turnWanted * 8;

    // if we are goind forward, no track can go backward
    if (_thrustLWanted + _thrustRWanted > 0.01f)
    {
        saturateMax(_thrustLWanted, 0);
        saturateMax(_thrustRWanted, 0);
    }
    else if (_thrustLWanted + _thrustRWanted < -0.01f)
    {
        saturateMin(_thrustLWanted, 0);
        saturateMin(_thrustRWanted, 0);
    }
    Limit(_thrustLWanted, -1, 1);
    Limit(_thrustRWanted, -1, 1);

    if ((fabs(_thrustLWanted) + fabs(_thrustRWanted) < 0.1f || brake || _parkingBrake) && fabs(_modelSpeed.Z()) < 5.0f)
    {
        _pilotBrake = true;
    }
    else
    {
        _pilotBrake = ModelSpeed()[2] * (_thrustLWanted + _thrustRWanted) < -4;
        if (fabs(_thrustLWanted) + fabs(_thrustRWanted) > 0.1f)
        {
            CancelStop();
            EngineOn();
        }
    }
}

#define DIAG_SPEED 0

void TankWithAI::AIPilot(AIUnit* unit, float deltaT)
{
    PoseidonAssert(unit);
    if (!unit)
    {
        return;
    }
    PoseidonAssert(unit->GetSubgroup());
    if (!unit->GetSubgroup())
    {
        return;
    }
    AIUnit* leader = unit->GetSubgroup()->Leader();
    bool isLeaderVehicle = leader && leader->GetVehicleIn() == this;

    Vector3Val speed = ModelSpeed();

    float headChange = 0;
    float speedWanted = 0;
    float turnPredict = 0;

    if (unit->GetState() == AIUnit::Stopping)
    {
        // special handling of stop state
        if (fabs(speed[2]) < 1)
        {
            UpdateStopTimeout();
            unit->SendAnswer(AI::StepCompleted);
        }
        speedWanted = 0;
        headChange = 0;
    }
    else if (unit->GetState() == AIUnit::Stopped)
    {
        // special handling of stop state
        speedWanted = 0;
        headChange = 0;
    }
    else if (!isLeaderVehicle)
    {
        FormationPilot(speedWanted, headChange, turnPredict);
    }
    else
    { // subgroup leader -
        // if we are near the target we have to operate more precisely
        LeaderPilot(speedWanted, headChange, turnPredict);
    }

#if DIAG_SPEED
    if (this == GWorld->CameraOn())
    {
        LOG_DEBUG(Physics, "Pilot {:.1f}", speedWanted * 3.6);
    }
#endif

    AvoidCollision(deltaT, speedWanted, headChange);

#if DIAG_SPEED
    if (this == GWorld->CameraOn())
    {
        LOG_DEBUG(Physics, "AvoidCollision {:.1f}", speedWanted * 3.6);
    }
#endif

    float curHeading = atan2(Direction()[0], Direction()[2]);
    float wantedHeading = curHeading + headChange;

    // estimate inertial orientation change
    Matrix3Val orientation = Orientation();
    Matrix3Val derOrientation = _angVelocity.Tilda() * orientation;
    Matrix3Val estOrientation = orientation + derOrientation;
    Vector3Val estDirection = estOrientation.Direction();
    float estHeading = atan2(estDirection[0], estDirection[2]);

    headChange = AngleDifference(wantedHeading, estHeading);

    {
        float maxSpeed = GetType()->GetMaxSpeedMs();
        float limitSpeed = Interpolativ(fabs(turnPredict), H_PI / 8, H_PI / 4, maxSpeed, 3);
        float limitSpeedC = Interpolativ(fabs(headChange), H_PI / 8, H_PI / 2, maxSpeed, 0);
#if DIAG_SPEED
        if (this == GWorld->CameraOn())
        {
            LOG_DEBUG(Physics, "Turn limit {:.1f} ({:.3f}, turn {:.3f})", limitSpeed, headChange, turnPredict);
        }
#endif

        saturate(speedWanted, -limitSpeed, +limitSpeed);
        saturate(speedWanted, -limitSpeedC, +limitSpeedC);
    }

    if (fabs(speedWanted) > 0.2f)
    {
        EngineOn();
    }
    if (fabs(headChange) > 0.2f)
    {
        EngineOn();
    }

    Vector3 relAccel = DirectionWorldToModel(_acceleration);
    float changeAccel = (speedWanted - speed.Z()) * (1 / 0.5f) - relAccel.Z();
    // some thrust is needed to keep speed
    float isSlow = 1 - fabs(speed.Z()) * (1.0f / 17);
    saturate(isSlow, 0.2f, 1);

    float isLevel = 1 - fabs(Direction()[1] * (1.0f / 0.6f));
    saturate(isLevel, 0.2f, 1);
    saturateMax(isSlow, isLevel); // change thrust slowly on steep surfaces
    changeAccel *= isSlow;
    float thrustOld = (_thrustL + _thrustR) * 0.5f;
    float thrust = thrustOld + changeAccel * 0.33f;
    Limit(thrust, -1, 1);

    const float rotCoef = 5;
    _thrustLWanted = thrust - headChange * rotCoef;
    _thrustRWanted = thrust + headChange * rotCoef;
    Limit(_thrustLWanted, -1, 1);
    Limit(_thrustRWanted, -1, 1);

#if DIAG_SPEED
    if (this == GWorld->CameraOn())
    {
        LOG_DEBUG(Physics, "Thrust {:.1f} L {:.1f} R {:.1f}", thrust, _thrustLWanted, _thrustRWanted);
    }
#endif

    if (fabs(headChange) < 0.05f && fabs(speedWanted) < 0.5f)
    {
        if (fabs(speed[2]) < 0.5f)
        {
            _thrustLWanted = _thrustRWanted = 0;
        }
        _pilotBrake = true;
    }
    else if (fabs(speed[2]) < 5 && fabs(speedWanted) < 0.5f && fabs(headChange) < 0.5f)
    {
        _pilotBrake = true;
    }
    else
    {
        _pilotBrake = false;
    }
}

void TankWithAI::AIGunner(AIUnit* unit, float deltaT)
{
    if (_isDead || _isUpsideDown)
    {
        return;
    }
    base::AIGunner(unit, deltaT);
}

const float MissileUpAngle = 0;

float Tank::GetAimed(int weapon, Target* target) const
{
    return base::GetAimed(weapon, target);
}

float TankWithAI::FireInRange(int weapon, float& timeToAim, const Target& target) const
{
    timeToAim = 0;
    Vector3 relDir = PositionWorldToModel(target.position);
    return FireAngleInRange(weapon, relDir);
}

float TankWithAI::FireAngleInRange(int weapon, Vector3Par rel) const
{
    // all tanks have turret that can be fully turned around (in Y axis)
    float dist2 = rel.SquareSizeXZ();
    float y2 = Square(rel.Y());
    // x>0: atan(x)<x
    // atan(y/sqrt(dist2)) < type->_maxGunElev
    // y/sqrt(dist2) < type->_maxGunElev
    // y < type->_maxGunElev * sqrt(dist2)
    // y2 < type->_maxGunElev^2 * dist2
    // we need to have correct signs
    const TurretType& type = Type()->_mainTurret;
    PoseidonAssert(type._maxElev >= 0);
    PoseidonAssert(type._minElev <= 0);
    float ret = 0;
    if (rel.Y() >= 0)
    {
        // fire up
        if (y2 > dist2 * Square(type._maxElev))
        {
            return 0;
        }
        ret = rel.Y() * InvSqrt(dist2) * (1 / type._maxElev);
    }
    else
    {
        // fire down
        if (y2 > dist2 * Square(type._minElev))
        {
            return 0;
        }
        ret = rel.Y() * InvSqrt(dist2) * (1 / type._minElev);
    }
    return floatMin(1, 6 - ret * 6);
}

void TankWithAI::Simulate(float deltaT, SimulationImportance prec)
{
    // if dammaged or upside down, tank is dead
    _isUpsideDown = DirectionUp().Y() < 0.3f;
    _isDead = IsDammageDestroyed();

    if (!SimulateUnits(deltaT))
    {
        EngineOff();
        _pilotBrake = true;
    }
    base::Simulate(deltaT, prec);
}

} // namespace Poseidon
