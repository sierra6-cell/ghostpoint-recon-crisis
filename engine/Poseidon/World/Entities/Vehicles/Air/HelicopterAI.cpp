#include <Poseidon/Core/Global.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/Core/Application.hpp>

#include <Poseidon/World/Entities/Vehicles/Air/Helicopter.hpp>
#include <Poseidon/Core/Config/EngineConfig.hpp>
#include <Poseidon/Core/Config/UserConfig.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/World.hpp>
#include <algorithm>
#include <cmath>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/UI/Locale/StringtableExt.hpp>
#include <Poseidon/Dev/Diag/DiagModes.hpp>

#include <Poseidon/Game/UiActions.hpp>

#include <Random/randomGen.hpp>

#include <Poseidon/Network/Network.hpp>
#include <stdio.h>
#include <cmath>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Containers/Array.hpp>
#include <Poseidon/Foundation/Enums/EnumNames.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Math/MathOpt.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/Time/Time.hpp>
#include <Poseidon/Foundation/Types/LLinks.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>
#include <Poseidon/Foundation/platform.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>

namespace Poseidon
{
using namespace Foundation;
using Foundation::EnumName;

namespace
{
// the direction to lay the gun (a round: a bullet or a shell, not a rocket or a
// missile) on a target at `at` moving at `velocity`: its rounds flown as the
// engine flies them, their drag (the magazine's bulletAirFriction, else a
// shell's default) slowing them and adding to their drop, and the aircraft's
// own velocity carried by them; the gunners' old lead took neither, so at a
// kilometre its rounds fell metres short and a helicopter flying across the
// target threw them its own speed times their flight to the side (the owner 12-01)
bool RoundLead(const HelicopterAuto& heli, int weapon, Vector3Par at, Vector3Par velocity, Vector3& dir, float* time = nullptr)
{
    if (weapon < 0 || weapon >= heli.NMagazineSlots())
    {
        return false;
    }
    const Magazine* magazine = heli.GetMagazineSlot(weapon)._magazine;
    const MagazineType* type = magazine ? magazine->_type.GetRef() : nullptr;
    const WeaponModeType* mode = heli.GetWeaponMode(weapon);
    if (!type || !mode || !mode->_ammo || type->_initSpeed <= 0)
    {
        return false;
    }
    const int sim = mode->_ammo->_simulation;
    if (sim == AmmoShotMissile || sim == AmmoShotRocket || sim == AmmoShotLaser)
    {
        return false;
    }
    float drag = -0.0005f; // (ShotShell's own)
    if (const ParamEntry* entry = type->_parClass ? type->_parClass->FindEntry("bulletAirFriction") : nullptr)
    {
        drag = *entry;
    }
    float gravity = 1;
    if (const ParamEntry* entry = mode->_ammo->GetParamEntry().FindEntry("coefGravity"))
    {
        gravity = *entry;
    }
    const Vector3 muzzle = heli.PositionModelToWorld(heli.GetWeaponPoint(weapon));
    const Vector3 own = heli.Speed();
    const float m[3] = {muzzle.X(), muzzle.Y(), muzzle.Z()};
    const float t[3] = {at.X(), at.Y(), at.Z()};
    const float tv[3] = {velocity.X(), velocity.Y(), velocity.Z()};
    const float sv[3] = {own.X(), own.Y(), own.Z()};
    float out[3];
    const float tof = WeaponHandling::LeadDirection(m, t, tv, sv, type->_initSpeed, drag, gravity, out);
    dir = Vector3(out[0], out[1], out[2]);
    if (time)
    {
        *time = tof;
    }
    return true;
}
} // namespace

bool HelicopterAuto::AimObserver(Vector3Par direction)
{
    if (Type()->_secondWeapon.GetLength() > 0 &&
        _secondTurret.Aim(Type()->_secondTurret, Vector3(VMultiply, DirWorldToModel(), direction)))
    {
        CancelStop();
    }
    return true;
}

bool HelicopterAuto::AimWeapon(int weapon, Vector3Par direction)
{
    if (weapon < 0)
    {
        if (NMagazineSlots() <= 0)
        {
            return false;
        }
        weapon = 0;
    }
    // (the player flying it, his gunner the AI: the weapon he chose stays chosen,
    // the gunner aiming without changing it; the owner 11-22: the Mi-24's missiles were
    // put away as the gunner turned to the target he had locked, so no tone)
    if (!(Driver() && Driver()->QIsManual() && (!Gunner() || !Gunner()->QIsManual())))
    {
        SelectWeapon(weapon);
    }
    Vector3 relDir(VMultiply, DirWorldToModel(), direction);

    if (_turret.Aim(Type()->_turret, relDir))
    {
        CancelStop();
    }
    // the player gunner's aim: the line his guided missiles are kept on (the
    // AH-1's TOW, the Mi-24's Shturm: MissileSight)
    if (Gunner() && Gunner()->QIsManual() && direction.SquareSize() > 1e-6f)
    {
        _guideSight = direction.Normalized();
    }
    return true;
}

bool HelicopterAuto::MissileSight(Vector3& from, Vector3& dir) const
{
    // (the Ka-50: no gunner; its pilot's Shkval, from under the nose, on the
    // point it holds, else straight along its camera)
    if (!Type()->HasGunner() && Driver() && Driver()->QIsManual() && Type()->_par->FindEntry("pilotSightLock"))
    {
        from = Position();
        if (const ParamEntry* at = Type()->_par->FindEntry("pipEye"); at && at->GetSize() >= 3)
        {
            from = PositionModelToWorld(Vector3((*at)[0], (*at)[1], (*at)[2]));
        }
        dir = _sightTrack ? (_sightTrackPoint - from) : (Direction() - VUp * 0.12f);
        if (dir.SquareSize() < 1e-4f)
        {
            return false;
        }
        dir.Normalize();
        return true;
    }
    // (its pilot firing the gunner's missiles, the gunner not a player: along the
    // nose, as he lays it on the target)
    if (Driver() && Driver()->QIsManual() && (!Gunner() || !Gunner()->QIsManual()))
    {
        from = Position();
        dir = Direction();
        return true;
    }
    if (!Gunner() || !Gunner()->QIsManual() || _guideSight.SquareSize() < 0.5f)
    {
        return false;
    }
    // (from his sight's eye: from the aircraft's middle the line would run
    // beside his, a few metres off the target)
    from = Position();
    if (Shape* memory = _shape->MemoryLevel(); memory && Type()->GunnerOpticsPos() >= 0)
    {
        from = PositionModelToWorld(memory->Pos(memory->NamedSel(Type()->GunnerOpticsPos())[0]));
    }
    dir = _guideSight;
    return true;
}

bool HelicopterAuto::AimWeapon(int weapon, Target* target)
{
    if (weapon < 0)
    {
        if (NMagazineSlots() <= 0)
        {
            return false;
        }
        weapon = 0;
    }
    _fire.SetTarget(CommanderUnit(), target);
    Vector3 tgtPos = target->AimingPosition();
    Vector3 weaponPos = Type()->_gunPos;

    // (the gun: laid by its rounds' own flight)
    if (Vector3 lead; RoundLead(*this, weapon, tgtPos, target->speed, lead))
    {
        if (std::getenv("GPDBG_GUNLEAD"))
        {
            static float logged = -10;
            if (Glob.time.toFloat() - logged > 1)
            {
                logged = Glob.time.toFloat();
                const Vector3 naive = (tgtPos - PositionModelToWorld(weaponPos)).Normalized();
                LOG_INFO(AI, "GPDBG gunlead {} at {:.0f} m: lead {:.2f} deg off the line, gun {:.2f} deg off the lead, own speed {:.0f}",
                         (const char*)GetType()->GetName(), tgtPos.Distance(Position()),
                         std::acos(std::clamp(lead.CosAngle(naive), -1.f, 1.f)) * 57.29578f,
                         std::acos(std::clamp(GetWeaponDirection(weapon).CosAngle(lead), -1.f, 1.f)) * 57.29578f,
                         Speed().Size());
            }
        }
        return AimWeapon(weapon, lead);
    }

    const Magazine* magazine = GetMagazineSlot(weapon)._magazine;
    const MagazineType* aInfo = magazine ? magazine->_type : nullptr;
    const WeaponModeType* mode = GetWeaponMode(weapon);
    if (mode && mode->_ammo)
    {
        if (mode->_ammo->_simulation != AmmoShotMissile && mode->_ammo->_simulation != AmmoShotLaser)
        {
            float dist2 = tgtPos.Distance2(Position());
            float time2 = 0;
            if (aInfo)
            {
                time2 = dist2 * Square(aInfo->_invInitSpeed);
            }
            float time = sqrt(time2);
            float fall = 0.5 * G_CONST * time2;
            tgtPos[1] += fall;
            tgtPos += target->speed * (time + 0.25);
        }
    }

    const float predTime = 0.2;
    Vector3 myPos = PositionModelToWorld(weaponPos);
    tgtPos += target->speed * predTime;
    myPos += Speed() * predTime;

    return AimWeapon(weapon, tgtPos - myPos);
}

Vector3 HelicopterAuto::GetWeaponDirection(int weapon) const
{
    if (weapon < 0 || weapon >= NMagazineSlots())
    {
        return Direction();
    }
    if (CommandersWeapon(weapon))
    {
        return Transform().Rotate(SecondGunTransform().Rotate(Type()->_secondTurret._dir));
    }
    const WeaponModeType* mode = GetWeaponMode(weapon);
    if (!mode || !mode->_ammo)
    {
        return Direction();
    }
    if (mode->_ammo->_simulation == AmmoShotMissile)
    {
        // (unguided rockets: their pods angled down, config rocketPitch, degrees;
        // the AH-1's, the owner 11-22: they came down above its HUD)
        const AmmoType& ammo = *mode->_ammo;
        const bool guided = ammo.manualControl || ammo.irLock || ammo.laserLock || ammo.maxControlRange > 0;
        if (const ParamEntry* pitch = Type()->_par->FindEntry("rocketPitch"); pitch && !guided)
        {
            const float a = static_cast<float>(*pitch) * (H_PI / 180);
            return (Direction() * std::cos(a) - DirectionUp() * std::sin(a)).Normalized();
        }
        return Direction();
    }
    else if (mode->_ammo->_simulation == AmmoShotRocket)
    {
        return Direction();
    }
    else
    {
        return Transform().Rotate(ShootTransform().Rotate(Type()->_gunDir));
    }
}

Vector3 HelicopterAuto::GetWeaponDirectionWanted(int weapon) const
{
    if (weapon < 0 || weapon >= NMagazineSlots())
    {
        return Direction();
    }
    if (CommandersWeapon(weapon))
    {
        const TurretType& type = Type()->_secondTurret;
        return Transform().Rotate(_secondTurret.GetAimWanted(type) * type._dir);
    }
    const WeaponModeType* mode = GetWeaponMode(weapon);
    if (!mode || !mode->_ammo)
    {
        return Direction();
    }
    if (mode->_ammo->_simulation == AmmoShotMissile)
    {
        return Direction();
    }
    else if (mode->_ammo->_simulation == AmmoShotRocket)
    {
        return Direction();
    }
    else
    {
        if (Type()->_fixedGun)
        {
            return Transform().Rotate(Type()->_gunDir);
        }
        Vector3 dir = Type()->_turret._dir;
        Matrix3Val aim = _turret.GetAimWanted(Type()->_turret);
        return Transform().Rotate(aim * dir);
    }
}

Vector3 HelicopterAuto::GetWeaponPoint(int weapon) const
{
    if (weapon < 0 || weapon >= NMagazineSlots())
    {
        return VZero;
    }
    if (CommandersWeapon(weapon))
    {
        return SecondGunTransform().FastTransform(Type()->_secondTurret._pos);
    }
    const WeaponModeType* mode = GetWeaponMode(weapon);
    if (!mode)
    {
        return VZero;
    }
    if (!mode->_ammo)
    {
        return VZero;
    }
    switch (mode->_ammo->_simulation)
    {
        case AmmoShotRocket:
            return !_rocketLRToggle ? Type()->_rocketLPos : Type()->_rocketRPos;
        case AmmoShotMissile:
        {
            int count = GetMagazineSlot(weapon)._magazine->_ammo;
            bool found;
            Vector3 pos = FindMissilePos(count, found);
            if (!found)
            {
                pos = !_missileLRToggle ? Type()->_missileLPos : Type()->_missileRPos;
            }
            return pos;
        }
        case AmmoShotBullet:
        case AmmoShotLaser:
        {
            Matrix4Val shootTrans = ShootTransform();
            return shootTrans.FastTransform(Type()->_gunPos);
        }
        default:
            return VZero;
    }
}

Vector3 HelicopterAuto::GetWeaponCenter(int weapon) const
{
    if (CommandersWeapon(weapon))
    {
        return _secondTurret.GetCenter(Type()->_secondTurret);
    }
    const WeaponModeType* mode = GetWeaponMode(weapon);
    if (!mode || !mode->_ammo)
    {
        return Direction();
    }
    if (mode->_ammo->_simulation == AmmoShotMissile)
    {
        return base::GetWeaponCenter(weapon);
    }
    else if (mode->_ammo->_simulation == AmmoShotRocket)
    {
        return base::GetWeaponCenter(weapon);
    }
    else
    {
        return _turret.GetCenter(Type()->_turret);
    }
}

float HelicopterAuto::GetAimed(int weapon, Target* target) const
{
    if (!target)
    {
        return 0;
    }
    if (!target->idExact)
    {
        return 0;
    }
    if (weapon < 0)
    {
        return 0;
    }
    float visible = _visTracker.Value(this, _currentWeapon, target->idExact);
    const WeaponModeType* mode = GetWeaponMode(weapon);
    if (!mode || !mode->_ammo)
    {
        return 0;
    }

    visible = 1 - (1 - visible) * 0.5f;

    if (mode->_ammo->_simulation == AmmoShotMissile)
    {
        if (mode->_ammo->maxControlRange > 10)
        {
            Vector3 relPos = PositionWorldToModel(target->AimingPosition());
            if (relPos.Z() <= 50)
            {
                return 0;
            }
            if (fabs(relPos.X()) > relPos.Z())
            {
                return 0;
            }
            if (fabs(relPos.Y()) > relPos.Z())
            {
                return 0;
            }
            float invRZ = 1.0 / relPos.Z();
            float lockX = 1 - fabs(relPos.X()) * invRZ;
            float lockY = 1 - fabs(relPos.Y()) * invRZ;
            float lock = floatMin(lockX, lockY);
            saturate(lock, 0, 1);
            lock *= visible;
            if (lock < 0.5)
            {
                lock = 0;
            }
            return lock;
        }
        else
        {
            Vector3 relPos = PositionWorldToModel(target->AimingPosition());
            if (relPos.Z() <= 30)
            {
                return 0;
            }
            float xError = fabs(relPos.X());
            float yError = fabs(relPos.Y());
            float tgtSize = target->idExact->GetShape()->GeometrySphere();
            float error = floatMax(xError, yError);
            float maxError = mode->_ammo->indirectHitRange * 4.5;
            if (error > tgtSize + maxError)
            {
                return 0;
            }
            float lock = 1 - (error - tgtSize) / (tgtSize + maxError);
            saturate(lock, 0, 1);
            return lock * visible;
        }
    }
    else
    {
        const Magazine* magazine = GetMagazineSlot(weapon)._magazine;
        const MagazineType* aInfo = magazine ? magazine->_type : nullptr;
        Vector3 ap = target->AimingPosition();
        float dist = ap.Distance(Position());
        // (the gun: how far it is off its rounds' own lead, at the target's range)
        if (Vector3 lead; mode->_ammo->_simulation == AmmoShotBullet && RoundLead(*this, weapon, ap, target->speed, lead))
        {
            const float off = std::acos(std::clamp(GetWeaponDirection(weapon).CosAngle(lead), -1.f, 1.f));
            const float tgtSize = target->idExact->GetShape()->GeometrySphere();
            // (on within the target's size and the round's burst, and the turret's own
            // tracking, a few tenths of a degree as the aircraft moves: held to the
            // target's size alone the gunner, a fraction of a metre out at 400 m,
            // never fired; the owner 12-01)
            const float maxError = tgtSize * 0.7f + mode->_ammo->indirectHitRange * 0.7f +
                                   dist * (mode->_dispersion * GetMagazineSlot(weapon)._muzzle->_aiDispersionCoefX + 0.004f);
            if (std::getenv("GPDBG_AIFIRE"))
            {
                static float logged = -10;
                if (Glob.time.toFloat() - logged > 1)
                {
                    logged = Glob.time.toFloat();
                    const Vector3 wanted = GetWeaponDirectionWanted(weapon);
                    LOG_INFO(AI, "GPDBG aimed gun {:.2f} deg off the lead ({:.1f} m at {:.0f} m, allowed {:.1f}), wanted {:.2f} deg off, gun pitch {:.1f} lead pitch {:.1f}",
                             off * 57.29578f, off * dist, dist, maxError,
                             std::acos(std::clamp(wanted.CosAngle(lead), -1.f, 1.f)) * 57.29578f,
                             std::asin(std::clamp(GetWeaponDirection(weapon).Y(), -1.f, 1.f)) * 57.29578f,
                             std::asin(std::clamp(lead.Y(), -1.f, 1.f)) * 57.29578f);
                }
            }
            return (off * dist < maxError) * visible;
        }
        if (!aInfo)
        {
            return 0;
        }
        float time = dist * aInfo->_invInitSpeed;
        Vector3 estPos = ap + target->speed * time;
        Vector3 wDir = GetWeaponDirection(weapon);
        Vector3 wPos = PositionModelToWorld(GetWeaponCenter(weapon));
        float eDist = wPos.Distance(estPos);
        Vector3 hit = wPos + wDir * eDist;
        hit[1] -= G_CONST * time * time * 0.5;
        Vector3 hError = hit - estPos;
        hError[1] *= 2;
        float error = hError.Size() * 0.5;

        float tgtSize = target->idExact->GetShape()->GeometrySphere();
        float maxError = tgtSize * 0.7 + mode->_ammo->indirectHitRange * 0.3;
        maxError += dist * mode->_dispersion;

        if (mode->_ammo->_simulation != AmmoShotBullet)
        {
            maxError *= 2;
        }
        return (error < maxError) * visible;
    }
}

void HelicopterAuto::DammageCrew(EntityAI* killer, float howMuch, RString ammo)
{
    AIUnit* commander = CommanderUnit();
    if (commander)
    {
        if (GetRawTotalDammage() >= 0.7f && commander->GetCombatMode() >= CMCombat)
        {
            Time goTime = Glob.time + GRandGen.PlusMinus(2.0f, 1.0f);
            if (goTime < _getOutAfterDammage)
            {
                _getOutAfterDammage = goTime;
            }
        }
    }

    base::DammageCrew(killer, howMuch, ammo);
}

void HelicopterAuto::Eject(AIUnit* unit)
{
    if (StaysAboard())
    {
        return;
    }
    // check height
    float surfaceY = GLOB_LAND->SurfaceYAboveWater(Position()[0], Position()[2]);
    float height = Position().Y() - surfaceY;
    bool parachute = (height > 30);
    unit->ProcessGetOut(parachute);
}

void HelicopterAuto::FakePilot(float deltaT)
{
    _forceDive = 1;
}

void HelicopterAuto::JoystickDirPilot(float deltaT)
{
    auto& input = InputSubsystem::Instance();
    _pilotSpeedHelper = false;
    _pilotDirHelper = false;
    _avoidBankJitter = false;

    _bankWanted = input.GetStickLeft();
    _diveWanted = -input.GetStickForward();
    _backRotorWanted = -input.GetStickRudder();

    Limit(_bankWanted, -0.4, 0.4);
    Limit(_diveWanted, -0.7, 0.45);
    saturate(_backRotorWanted, -1, +1);
}

void HelicopterAuto::JoystickHeightPilot(float deltaT)
{
    auto& input = InputSubsystem::Instance();
    _pilotHeightHelper = false;
    float collective0 = input.GetStickThrust();
    float collective = collective0;
    // range: -1..1 in → -0.5..1 out
    _mainRotorWanted = collective * (1.5f / 2) + 0.5f;
    saturate(_mainRotorWanted, -0.5f, 1);

    float surfaceY = GLOB_LAND->SurfaceYAboveWater(Position()[0], Position()[2]);
    _pilotHeight = Position().Y() - surfaceY;
}

void HelicopterAuto::SuspendedPilot(AIUnit* unit, float deltaT)
{
    float surfaceY = GLOB_LAND->SurfaceYAboveWater(Position()[0], Position()[2]);
    _pilotHeight = Position().Y() - surfaceY;
    _pilotSpeed = VZero;
}

void HelicopterAuto::DetectControlMode() const
{
    static const UserAction moveActions[] = {UAMoveForward, UAMoveBack, UAMoveFastForward};
    static const UserAction turnActions[] = {UAMoveForward, UAMoveBack, UAMoveFastForward, UAMoveLeft,
                                             UAMoveRight,   UATurnLeft, UATurnRight};
    static const UserAction cursorActions[] = {UALookLeftDown, UALookDown,   UALookRightDown,
                                               UALookLeft,     UALookCenter, UALookRight,
                                               UALookLeftUp,   UALookUp,     UALookRightUp};
    static const UserAction thrustActions[] = {
        UAMoveUp,
        UAMoveDown,
    };

    const int nMoveActions = sizeof(moveActions) / sizeof(*moveActions);
    const int nTurnActions = sizeof(turnActions) / sizeof(*turnActions);
    const int nCursorActions = sizeof(cursorActions) / sizeof(*cursorActions);
    const int nThrustActions = sizeof(thrustActions) / sizeof(*thrustActions);
    DetectControlModeActions(moveActions, nMoveActions, turnActions, nTurnActions, cursorActions, nCursorActions,
                             thrustActions, nThrustActions);
}

// The mouse as the cyclic (KeyboardPilot; the owner 12-27)
namespace MouseCyclic
{
constexpr bool On = true;
constexpr bool Inverted = true;        // mouse forward: nose down, as a stick
constexpr bool AimWithRightButton = true; // held: the mouse aims the sights instead
constexpr float PerCount = 1.0f / 350; // of the cyclic's throw per unit of mouse movement
constexpr float Curve = 1.4f;          // finer near the middle
constexpr float MostBank = 0.5f;       // (the keyboard's most, in the helper's units)
constexpr float MostDive = 0.7f;
constexpr float KeysPerSecond = 1.0f;  // W/S move it this much a second
constexpr float HoverSide = 5.0f, HoverForward = 7.0f; // m/s at full throw, hovering
} // namespace MouseCyclic

void HelicopterAuto::KeyboardPilot(AIUnit* unit, float deltaT)
{
    auto& input = InputSubsystem::Instance();
    constexpr InputContext ctx = InputContext::HeliPilot;
    _dirCompensate = 0; // low heading compensation
    _forceDive = 1;
    _forceBank = 1;

    if (input.IsJoystickThrustActive())
    {
        JoystickHeightPilot(deltaT);
    }
    else
    {
        _pilotHeightHelper = true;

        Vector3Val position = Position();
        float surfaceY = GLOB_LAND->SurfaceYAboveWater(position[0], position[2]);
        float curHeight = position.Y() - surfaceY;
        const float predictTime = 2.0;
        float moveUp = input.GetAction(ctx, UAMoveUp);
        if (moveUp)
        {
            // (in the air the engine is started from the action menu: the
            // collective up is the autorotation's flare)
            if (!EngineIsOn() && (_landContact || _objectContact))
            {
                EngineOn();
            }

            if (!_pressedUp)
            {
                _pilotHeight = curHeight, _pressedUp = true;
            }
            _pilotHeight += deltaT * 20 * moveUp;
        }
        else
        {
            if (_pressedUp)
            {
                _pilotHeight = curHeight + _speed[1] * predictTime, _pressedUp = false;
            }
        }
        float moveDown = input.GetAction(ctx, UAMoveDown);
        if (moveDown)
        {
            if (!_pressedDown)
            {
                _pilotHeight = curHeight, _pressedDown = true;
            }
            _pilotHeight -= deltaT * 20 * moveDown;
        }
        else
        {
            if (_pressedDown)
            {
                _pilotHeight = curHeight + _speed[1] * predictTime, _pressedDown = false;
            }
        }
        float canLand = 1;
        saturateMin(canLand, 2 - _speed.SizeXZ() * 0.1); // no landing in high speed
        // saturateMin(canLand,1.5-_rotorSpeed); // no landing with rotor on
        saturateMax(canLand, 0);
        // Limit(_pilotHeight,4-canLand*3,150);
        // Limit(_pilotHeight,4-canLand*3,150);
        saturateMax(_pilotHeight, 4 - canLand * 3);
        if (USER_CONFIG.easyMode && GWorld->GetMode() != GModeNetware)
        {
            saturateMin(_pilotHeight, 150);
        }
        else
        {
            saturateMin(_pilotHeight, 10000);
        }
    }

    _pilotSpeed[1] = 0;
    _pilotSpeed[0] = 0;

    if (input.IsJoystickActive())
    {
        JoystickDirPilot(deltaT);
    }
    else
    {
        bool internalCamera = IsGunner(GWorld->GetCameraType());
        if (internalCamera && MouseCyclic::On && !input.IsLookAroundEnabled())
        {
            // The mouse is the cyclic, in every helicopter (the owner 12-27): moved aside it
            // banks her, forward it puts her nose down (as a stick: the other way about from
            // aiming); it stays where it is put. The pedals on the keys that turned or
            // strafed; W and S move the cyclic too.
            using namespace MouseCyclic;
            const float forward =
                input.GetMoveForward(ctx) + input.GetMoveFastForward(ctx) - input.GetAction(ctx, UAMoveBack);
            // (the right button held: the mouse aims, the Ka-50's and the AH-64 pilot's
            // sights; the cyclic stays where it was. Let go, the cursor stays put on her)
            const bool aiming = AimWithRightButton && input.IsMouseRightDown();
            AbstractUI* ui = GWorld->UI();
            if (aiming)
            {
                if (ui)
                {
                    _cursorHeld = DirectionWorldToModel(ui->GetCursorDirection());
                    _cursorHeldSet = true;
                }
            }
            else
            {
                _cyclicX = std::clamp(_cyclicX + input.GetMouseDeltaX() * PerCount, -1.0f, 1.0f);
                _cyclicY = std::clamp(_cyclicY + input.GetMouseDeltaY() * PerCount * (Inverted ? 1.0f : -1.0f), -1.0f,
                                      1.0f);
                if (ui)
                {
                    if (!_cursorHeldSet)
                    {
                        _cursorHeld = DirectionWorldToModel(ui->GetCursorDirection());
                        _cursorHeldSet = true;
                    }
                    ui->SetCursorDirection(DirectionModelToWorld(_cursorHeld));
                }
            }
            _cyclicY = std::clamp(_cyclicY - forward * KeysPerSecond * deltaT, -1.0f, 1.0f);
            const auto shaped = [](float v) { return std::copysign(std::pow(std::fabs(v), Curve), v); };
            _backRotorWanted = (input.GetAction(ctx, UAMoveLeft) - input.GetAction(ctx, UAMoveRight)) +
                               (input.GetAction(ctx, UATurnLeft) - input.GetAction(ctx, UATurnRight));
            saturate(_backRotorWanted, -1, +1);
            _pilotDirHelper = false;
            _avoidBankJitter = false;
            if (!_hoveringAutopilot)
            {
                _pilotSpeedHelper = false;
                _bankWanted = -MostBank * shaped(_cyclicX);
                _pilotDive = MostDive * shaped(_cyclicY);
                _diveWanted = _pilotDive;
            }
            else
            {
                // (hovering: the cyclic asks for a speed over the ground, the helper flies it)
                _pilotSpeedHelper = true;
                _pilotDive = 0;
                _bankWanted = 0;
                _pilotSpeed[0] = _cyclicX * HoverSide;
                _pilotSpeed[2] = -_cyclicY * HoverForward;
                _pilotDirHelper = fabs(_backRotorWanted) < 0.1f;
                if (!_pilotDirHelper)
                {
                    _pilotHeading = atan2(Direction()[0], Direction()[2]);
                }
            }
        }
        else if (internalCamera && input.IsMouseTurnActive() && !input.IsLookAroundEnabled())
        {
            _pilotHeading = atan2(_mouseDirWanted[0], _mouseDirWanted[2]);

            _pilotDirHelper = true;
            _avoidBankJitter = false;

            if (!_hoveringAutopilot)
            {
                _pilotDive = _mouseDirWanted[1];
                saturate(_pilotDive, -0.7, +0.7);
                _diveWanted = _pilotDive;
                _pilotSpeedHelper = false;
            }
            else
            {
                _pilotSpeedHelper = true;
                _pilotDive = 0;
                _pilotSpeed[0] = (input.GetAction(ctx, UATurnRight) - input.GetAction(ctx, UATurnLeft)) * 3;
                _pilotSpeed[2] = -_mouseDirWanted[1] * 20;
                saturate(_pilotSpeed[2], -5, +7);
            }
        }
        else
        {
            _avoidBankJitter = true;
            _cyclicX = _cyclicY = 0;
            _cursorHeldSet = false;

            _backRotorWanted = input.GetAction(ctx, UAMoveLeft) - input.GetAction(ctx, UAMoveRight);
            saturate(_backRotorWanted, -1, +1);

            if (!_hoveringAutopilot)
            {
                _pilotDirHelper = false;
                _pilotSpeedHelper = false;
                _bankWanted = -0.5 * (input.GetAction(ctx, UATurnRight) - input.GetAction(ctx, UATurnLeft));

                float forward =
                    input.GetMoveForward(ctx) + input.GetMoveFastForward(ctx) * 2 - input.GetAction(ctx, UAMoveBack);

                float dive = Direction().Y() - _rotorDive;

                if (fabs(forward) > 0.1)
                {
                    _pilotDive = dive - forward;
                    _pilotDiveSet = false;
                }
                else if (!_pilotDiveSet)
                {
                    _pilotDiveSet = true;
                    _pilotDive = dive;
                }
                saturate(_pilotDive, -0.7, +0.7);

                _diveWanted = _pilotDive;
            }
            else
            {
                _pilotDirHelper = fabs(_backRotorWanted) < 0.1;

                if (!_pilotDirHelper)
                {
                    _pilotHeading = atan2(Direction()[0], Direction()[2]);
                }
                _pilotSpeedHelper = true;

                float forward = input.GetMoveForward(ctx) * 0.5f + input.GetMoveFastForward(ctx) -
                                input.GetAction(ctx, UAMoveBack) * 0.5f;

                _pilotSpeed[0] = (input.GetAction(ctx, UATurnRight) - input.GetAction(ctx, UATurnLeft)) * 3;
                _pilotSpeed[2] = forward * 7;
                _pilotDive = 0;
                _bankWanted = 0;
            }
        }

        Limit(_pilotSpeed[2], -10, +Type()->GetMaxSpeedMs());
    }
}

void HelicopterAuto::AvoidGround(float minHeight)
{
    Point3 estimate = Position();
    float maxUnder = 0;
    for (int i = 0; i < 2; i++)
    {
        float estY = GLOB_LAND->SurfaceYAboveWater(estimate.X(), estimate.Z());
        estY += minHeight;
        float estUnder = estY - estimate.Y();
        saturateMax(maxUnder, estUnder);
        estimate += _speed * 3.0;
    }
    if (maxUnder > 0)
    {
        float maxSpeed = Interpolativ(maxUnder, 0, 10, Type()->GetMaxSpeedMs(), 0);
        Limit(_pilotSpeed[2], -maxSpeed, maxSpeed);
    }
}

void HelicopterAuto::BrakingManeuver()
{
    _pilotHeading = atan2(-Speed().X(), -Speed().Z());
    float curHeading = atan2(Direction().X(), Direction().Z());
    float headChange = AngleDifference(_pilotHeading, curHeading);

    // once chopper is turned is desired direction, it may start braking
    float brakeDive = floatMax(0, 1 - headChange * (0.5f / H_PI));
    _forceDive = brakeDive;
    saturate(_forceDive, -0.6f, -0.1f);
}

void HelicopterAuto::Autopilot(float deltaT, Vector3Par target, Vector3Par tgtSpeed, // target
                               Vector3Par direction, Vector3Par speed                // wanted values
)
{
    float avoidGround = 0;
    Vector3Val position = Position();
    Vector3 absDistance = target - position;
    Vector3 distance = DirectionWorldToModel(absDistance);

    float bank = DirectionAside().Y();
    float dive = Direction().Y();

    float sizeXZ2 = distance.SquareSizeXZ();
    switch (_state)
    {
        default: // case AutopilotFar:
        {
            Vector3 absDirection = absDistance + direction * (tgtSpeed.Size() * 20);
            _pilotHeading = atan2(absDirection.X(), absDirection.Z());
            avoidGround = 30;
            _pilotHeight = avoidGround;
            Vector3 relSpeed = DirectionWorldToModel(_speed - tgtSpeed);
#define BRAKE_SEC 3.0
            if (tgtSpeed.SquareSize() < 20 * 30                         // target is slow
                && (_speed.SquareSize() - speed.SquareSize()) > 40 * 40 // we will need to brake
            )
            {
                if (distance[2] - relSpeed[2] * BRAKE_SEC < 0 && sizeXZ2 < Square(450))
                {
                    // we are aproaching the target, start braking
                    _state = AutopilotBrake;
                }
            }
            else if (sizeXZ2 < 200 * 200)
            {
                _state = AutopilotNear;
            }
            _pilotSpeed[0] = 0;
            _pilotSpeed[1] = 0;
            _pilotSpeed[2] = Type()->GetMaxSpeedMs() * 0.8;
        }
        break;
        case AutopilotBrake:
        {
            Vector3 relSpeed = DirectionWorldToModel(_speed - tgtSpeed);
            _pilotSpeed[0] = 0;
            _pilotSpeed[1] = 0;
            avoidGround = 30;
            _pilotHeight = avoidGround;
            BrakingManeuver();
            if (sizeXZ2 > Square(550))
            {
                _state = AutopilotFar;
            }
            else if (tgtSpeed.SquareSize() > 40 * 40) // target is too fast
            {
                _state = AutopilotNear;
            }
            else if (Speed().SquareSize() < Square(Type()->GetMaxSpeedMs() * 0.25f))
            {
                // if we are moving slow, we may stop braking
                _state = AutopilotNear;
            }
        }
        break;
        case AutopilotNear:
        {
            Vector3 absDirection =
                absDistance + direction * (tgtSpeed.Size() * 10); // "lead target" - est. target position
            _pilotHeading = atan2(absDirection.X(), absDirection.Z());

            float targetAbove = target.Y() - GLOB_LAND->SurfaceYAboveWater(position[0], position[2]);
            avoidGround = floatMax(30, targetAbove);
            _pilotHeight = avoidGround;
            _pilotSpeed[0] = 0;
            _pilotSpeed[1] = 0;
            if (tgtSpeed.SquareSize() < Square(5))
            {
                float fast = sqrt(sizeXZ2) * (1.0 / 500);
                Limit(fast, 0, 1);
                float wantedSpeed = Type()->GetMaxSpeedMs() * fast * 0.5 + 1;
                float currentSpeed = ModelSpeed()[2];
                _pilotSpeed[2] = wantedSpeed;
                if (sizeXZ2 < Square(50)                     // near enough
                    && speed.Distance2(tgtSpeed) < Square(5) // there is a chance to align
                                                             // never assume aligned when target is moving fast
                )
                {
                    _state = AutopilotAlign;
                }
                else if (currentSpeed > wantedSpeed * 1.5 && currentSpeed > 45)
                {
                    // moving too fast - initiate braking maneuver
                    _state = AutopilotBrake;
                }
            }
            else
            {
                Vector3 relTgtPos = PositionWorldToModel(target);
                const float timeToReach = 10;
                _pilotSpeed[2] = relTgtPos.Z() * (1.0 / timeToReach);
                if (distance[2] > fabs(distance[0]) * 2 && sizeXZ2 > 300 * 300)
                {
                    // far away, heading to target, target is moving slow
                    _state = AutopilotFar;
                }
            }
        }
        break;
        case AutopilotAlign:
        case AutopilotReached:
        {
            _pilotHeading = atan2(direction.X(), direction.Z());
            float sizeXZ = sqrt(sizeXZ2);
            float highX = Interpolativ(sizeXZ, 5, 50, 2, 30);
            float highZ = highX;
            // control to be there in estT sec
            const float estT = 4.0;
            Vector3Val estSpeed = DirectionWorldToModel(_speed + 2.0 * _acceleration);
            float estSpeedZ = estSpeed.Z();
            float estSpeedX = estSpeed.X();
            Vector3Val estPosA = Position() + _speed * estT + 0.5 * estT * estT * _acceleration;
            Vector3Val estTgt = target + tgtSpeed * estT;

            // Vector3 tgtPos=DirectionWorldToModel(estTgt-estPos);
            Vector3 tgtPos = DirectionWorldToModel(estTgt - estPosA);

#if _ENABLE_CHEATS
            if (CHECK_DIAG(DEPath))
            {
                Vector3Val estPos = Position() + _speed * estT; //+0.5*estT*estT*_acceleration;
                {
                    Ref<Object> obj = new ObjectColored(GScene->Preloaded(SphereModel), -1);
                    obj->SetPosition(estPos);
                    obj->SetScale(1);
                    obj->SetConstantColor(PackedColor(Color(1, 0, 0)));
                    GLandscape->ShowObject(obj);
                }
                {
                    Ref<Object> obj = new ObjectColored(GScene->Preloaded(SphereModel), -1);
                    obj->SetPosition(estPosA);
                    obj->SetScale(0.75);
                    obj->SetConstantColor(PackedColor(Color(1, 1, 0)));
                    GLandscape->ShowObject(obj);
                }
            }
#endif

            if (_speed.SquareSizeXZ() < 2 && fabs(dive) < 0.1 && fabs(bank) < 0.1)
            {
                if (fabs(tgtPos[2]) < 2)
                {
                    tgtPos[2] = 0, highZ = 0;
                }
                if (fabs(tgtPos[0]) < 2)
                {
                    tgtPos[0] = 0, highX = 0;
                }
            }

            float high = floatMax(highX, highZ);
            if (high < 4.0f)
            {
                _state = AutopilotReached;
            }

            if (tgtSpeed.SquareSize() < Square(8))
            {
                float high = floatMax(highX, highZ);
                float highSpeed = Interpolativ(_speed.Distance(speed), 0.2, 20, 2, 30);
                saturateMax(high, highSpeed);
            }
            else
            {
                _state = AutopilotNear;
            }

            float targetAbove = target.Y() - GLOB_LAND->SurfaceYAboveWater(position[0], position[2]);

            if (_state == AutopilotReached)
            {
                avoidGround = -0.5;
                _pilotHeight = targetAbove;
            }
            else
            {
                avoidGround = high;
                _pilotHeight = floatMax(high, targetAbove);
            }

            float apDive = dive - tgtPos.Z() * 0.05;
            float apBank = bank - tgtPos.X() * 0.05;

            // if speed is high enough, do not accelerate
            const float maxZSpd = 1;
            const float maxXSpd = 1;
            if (ModelSpeed().Z() > +maxZSpd)
            {
                saturateMax(apDive, 0); // no negative
            }
            if (ModelSpeed().Z() < -maxZSpd)
            {
                saturateMin(apDive, 0); // no positive
            }
            if (ModelSpeed().X() > +maxXSpd)
            {
                saturateMax(apBank, 0);
            }
            if (ModelSpeed().X() < -maxXSpd)
            {
                saturateMin(apBank, 0);
            }

            if (estSpeedZ > 0)
            {
                saturateMax(apDive, -0.1); // little negative
            }
            if (estSpeedZ < 0)
            {
                saturateMin(apDive, +0.1); // little positive
            }
            if (estSpeedX > 0)
            {
                saturateMax(apBank, -0.1);
            }
            if (estSpeedX < 0)
            {
                saturateMin(apBank, +0.1);
            }

            float posLimit = floatMax(tgtPos.SizeXZ() * (1.0f / 4) - 0.2f, 0);
            float spdLimit = floatMax(speed.SizeXZ() * (1.0f / 4) - 0.2f, 0);
            float maxDive = spdLimit * 0.3f + posLimit * 0.2f;
            saturateMin(maxDive, 0.5f);

            saturate(apDive, -maxDive, +maxDive);
            saturate(apBank, -maxDive, +maxDive);

            _forceDive = apDive;
            _forceBank = apBank;

            // AutopilotAlign/Reached uses forceDive/forceBank; pilotSpeed is zeroed for MP prediction
            _pilotSpeed = VZero;

#if _ENABLE_CHEATS
            if (CHECK_DIAG(DEPath) && GLOB_WORLD->CameraOn() == this)
            {
                GlobalShowMessage(500,
                                  "spd %.1f,%.1f, mspd %.1f,%.1f espd %.1f,%.1f, tPos %.1f,%.1f "
                                  "d %.2f->ad %.2f, b %.2f->ab %.2f",
                                  _pilotSpeed[0], _pilotSpeed[2], ModelSpeed()[0], ModelSpeed()[2], estSpeed[0],
                                  estSpeed[2], tgtPos.X(), tgtPos.Z(), dive, apDive, bank, apBank);
            }
#endif

            if (sizeXZ2 > Square(90) || tgtSpeed.Distance2(speed) >= 10 * 10)
            {
                _state = AutopilotNear;
            }
        }
        break;
    }
    _pilotSpeed += DirectionWorldToModel(speed);
    Limit(_pilotSpeed[2], -10, Type()->GetMaxSpeedMs());
    if (avoidGround > 0)
    {
        AvoidGround(avoidGround);
    }
}

void HelicopterAuto::ResetAutopilot()
{
    _state = AutopilotNear;
}

bool HelicopterAuto::FireWeapon(int weapon, TargetType* target)
{
    if (GetNetworkManager().IsControlsPaused())
    {
        return false;
    }
    if (weapon >= NMagazineSlots())
    {
        return false;
    }
    if (!GetWeaponLoaded(weapon))
    {
        return false;
    }
    const bool second = CommandersWeapon(weapon);
    if (second ? !_commander || _isDead : !IsFireEnabled())
    {
        return false;
    }

    const Magazine* magazine = GetMagazineSlot(weapon)._magazine;
    if (!magazine)
    {
        return false;
    }
    const MagazineType* aInfo = magazine ? magazine->_type : nullptr;
    const WeaponModeType* mode = GetWeaponMode(weapon);
    PoseidonAssert(mode);
    if (!mode->_ammo)
    {
        return false;
    }
    bool fired = false;
    switch (mode->_ammo->_simulation)
    {
        case AmmoShotRocket:
        {
            _rocketLRToggle = !_rocketLRToggle;
            Vector3Val pos = (_rocketLRToggle ? Type()->_rocketLPos : Type()->_rocketRPos);
            fired = FireMissile(weapon, pos, DirectionWorldToModel(GetWeaponDirection(weapon)), DirectionWorldToModel(GetWeaponDirection(weapon)) * aInfo->_initSpeed, target);
        }
        break;
        case AmmoShotMissile:
        {
            if (std::getenv("GPDBG_SHOT"))
            {
                for (const float r : {500.0f, 1000.0f, 1500.0f, 2000.0f})
                {
                    Vector3 impact, at(VZero);
                    PredictRocketImpact(weapon, impact, r, &at);
                    LOG_INFO(AI, "GPDBG predicted at {:.0f}: {:.1f} {:.1f} {:.1f}", r, at.X(), at.Y(), at.Z());
                }
            }
            // unguided rockets from rocket pods: one from every pod at once
            const AmmoType& ammo = *mode->_ammo;
            if (Type()->_rocketPods.Size() > 0 && !ammo.manualControl && !ammo.irLock && !ammo.laserLock &&
                ammo.maxControlRange <= 0)
            {
                for (int i = 0; i < Type()->_rocketPods.Size(); i++)
                {
                    fired = FireMissile(weapon, Type()->_rocketPods[i], DirectionWorldToModel(GetWeaponDirection(weapon)), DirectionWorldToModel(GetWeaponDirection(weapon)) * aInfo->_initSpeed, target) ||
                            fired;
                }
                break;
            }
            _missileLRToggle = !_missileLRToggle;

            int count = GetMagazineSlot(weapon)._magazine->_ammo;
            bool found;
            Vector3 pos = FindMissilePos(count, found);
            if (!found)
            {
                pos = (_missileLRToggle ? Type()->_missileLPos : Type()->_missileRPos);
            }
            fired = FireMissile(weapon, pos, DirectionWorldToModel(GetWeaponDirection(weapon)), DirectionWorldToModel(GetWeaponDirection(weapon)) * aInfo->_initSpeed, target);
        }
        break;
        case AmmoShotBullet:
        {
            if (second)
            {
                const TurretType& gun = Type()->_secondTurret;
                const Matrix4 turned = SecondGunTransform();
                fired = FireMGun(weapon, turned.FastTransform(gun._pos), turned.Rotate(gun._dir), target);
                break;
            }
            Matrix4Val shootTrans = ShootTransform();
            fired =
                FireMGun(weapon, shootTrans.FastTransform(Type()->_gunPos), shootTrans.Rotate(Type()->_gunDir), target);
        }
        break;
        case AmmoNone:
            break;
        case AmmoShotLaser:
            FireLaser(weapon, target);
            break;
        default:
            Fail("Unknown ammo used.");
            break;
    }

    if (fired)
    {
        VehicleWithAI::FireWeapon(weapon, target);
        return true;
    }
    return false;
}

void HelicopterAuto::FireWeaponEffects(int weapon, const Magazine* magazine, EntityAI* target)
{
    const MagazineSlot& slot = GetMagazineSlot(weapon);
    if (!magazine || slot._magazine != magazine)
    {
        return;
    }

    const WeaponModeType* mode = GetWeaponMode(weapon);
    if (!mode)
    {
        return;
    }
    if (!mode->_ammo)
    {
        return;
    }

    const bool second = CommandersWeapon(weapon);
    if (mode->_ammo->_simulation == AmmoShotBullet)
    {
        _barrelSpin[second ? 1 : 0].Fire();
    }
    if (EnableVisualEffects(SimulateVisibleNear))
    {
        switch (mode->_ammo->_simulation)
        {
            case AmmoShotRocket:
            case AmmoShotMissile:
            case AmmoNone:
                break;
            case AmmoShotBullet:
                (second ? _secondClouds : _mGunClouds).Start(0.1);
                if (!second)
                {
                    StartMuzzleVents(weapon);
                }
                // the flame rifles and tank guns have, along the barrel: a minigun's
                // rounds are nearer together than one flame lasts, so not every one's
                if (Type()->_flameFlash && Glob.uiTime >= _muzzleFlashNext[second])
                {
                    _muzzleFlashNext[second] = Glob.uiTime + 0.03f;
                    const Matrix4 toWorld = Transform() * (second ? SecondGunTransform() : ShootTransform());
                    const Vector3 pos(VFastTransform, toWorld, second ? Type()->_secondTurret._pos : Type()->_gunPos),
                        dir = toWorld.Direction();
                    const float length = EffectTuning::MinigunFlashSize * (0.8f + 0.4f * GRandGen.RandomValue());
                    // (kept at the muzzle as the helicopter flies on: Simulate)
                    Cloudlet* flash = _muzzleFlash.Drop(pos + dir * length, VZero);
                    flash->SetLean(dir);
                    flash->SetGrowUp(0, length);
                    flash->SetPosition(pos + dir * length);
                    flash->SetFlipbookLoop(0, GRandGen.RandomValue());
                    flash->SetExact(true);
                    GLOB_WORLD->AddCloudlet(flash);
                    _flames[_flameLast = (_flameLast + 1) % _flames.size()] = {flash, length, second, Glob.uiTime + 0.2f};
                }
                if (second)
                {
                    _secondFire.Start(0.1, 0.4, true);
                    break;
                }
                _mGunFire.Start(0.1, 0.4, true);
                _mGunFireFrames = 1;
                _mGunFireTime = Glob.uiTime;
                int newPhase;
                while ((newPhase = toIntFloor(GRandGen.RandomValue() * 3)) == _mGunFirePhase)
                {
                    ;
                }
                _mGunFirePhase = newPhase;
                break;
        }
    }

    base::FireWeaponEffects(weapon, magazine, target);
}

float HelicopterAuto::GetFieldCost(const GeographyInfo& info) const
{
    return 1;
}

float HelicopterAuto::GetCost(const GeographyInfo& geogr) const
{
    float cost = Type()->GetMinCost();
    if (geogr.u.waterDepth >= 2)
    {
        cost *= 0.8;
    }
    else if (geogr.u.waterDepth >= 1)
    {
        cost *= 0.9;
    }
    int grad = geogr.u.gradient;
    PoseidonAssert(grad <= 7);
    static const float gradPenalty[8] = {1.0, 1.02, 1.05, 1.2, 1.3, 1.5, 1.7, 2.0};
    cost *= gradPenalty[grad];
    return cost;
}

float HelicopterAuto::GetCostTurn(int difDir) const
{ // in sec
    if (difDir == 0)
    {
        return 0;
    }
    float aDir = fabs(difDir);
    float cost = aDir * 0.15 + aDir * aDir * 0.02;
    if (difDir < 0)
    {
        return cost * 0.8;
    }
    return cost;
}

float HelicopterAuto::FireInRange(int weapon, float& timeToAim, const Target& target) const
{
    timeToAim = 0;
    return 1;
}

float HelicopterAuto::FireAngleInRange(int weapon, Vector3Par rel) const
{
    if (rel.Y() > 0)
    {
        return 0;
    }
    float size2 = rel.SquareSizeXZ();
    float y2 = Square(rel.Y());
    const float maxY = 0.25;
    if (y2 > size2 * Square(maxY))
    {
        return 0;
    }
    // nearly same level
    float invSize = InvSqrt(size2);
    return 1 - rel.Y() * invSize * (1 / maxY);
}

bool HelicopterAuto::StrikeFire()
{
    EntityAI* t = _strikeTarget;
    if (!t || t->IsDammageDestroyed() || NMagazineSlots() <= 0)
    {
        return false;
    }
    const Vector3 at = t->Position() + VUp * 1.0f;
    const Vector3 from = PositionModelToWorld(Type()->_gunPos);
    const float dist = at.Distance(from);
    if (dist > 2500)
    {
        return false;
    }
    // the weapon: for men, gun nests and anything a missile cannot lock on
    // to, the gun (to 1.2 km) or rockets (to 900 m, they scatter further);
    // for a vehicle, missiles (to 2.5 km), then rockets, then the gun
    const bool man = t->GetType()->IsKindOf(GWorld->Preloaded(VTypeMan));
    const bool soft = man || !t->GetType()->GetIRTarget();
    int best = -1;
    float bestScore = -1;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const Magazine* magazine = GetMagazineSlot(i)._magazine;
        const WeaponModeType* mode = GetWeaponMode(i);
        const AmmoType* ammo = mode ? mode->_ammo.GetRef() : nullptr;
        if (!magazine || magazine->_ammo <= 0 || !ammo)
        {
            continue;
        }
        const bool bullet = ammo->_simulation == AmmoShotBullet;
        const bool missile = ammo->_simulation == AmmoShotMissile;
        const float reach = missile ? 2500.f : ammo->_simulation == AmmoShotRocket ? 900.f : 1200.f;
        if (dist > reach || (missile && soft) || (missile && !ammo->irLock && !ammo->manualControl))
        {
            continue;
        }
        // (men: the gun first; a gun nest or a soft vehicle: rockets first)
        const float score = man    ? (bullet ? 3000.0f + magazine->_ammo : 2000.0f + ammo->hit)
                            : soft ? (bullet ? 2000.0f + magazine->_ammo : 3000.0f + ammo->hit)
                                   : (missile ? 3000.0f + ammo->hit : bullet ? 1000.0f + ammo->hit : 2000.0f + ammo->hit);
        if (score > bestScore)
        {
            bestScore = score;
            best = i;
        }
    }
    if (best < 0)
    {
        return false;
    }
    // aimed with the round's drop allowed for
    Vector3 dir = at - from;
    const Magazine* magazine = GetMagazineSlot(best)._magazine;
    const WeaponModeType* mode = GetWeaponMode(best);
    if (Vector3 lead; RoundLead(*this, best, at, t->Speed(), lead))
    {
        dir = lead;
    }
    else if (mode->_ammo->_simulation != AmmoShotMissile && magazine->_type)
    {
        const float time = dist * magazine->_type->_invInitSpeed;
        dir[1] += 0.5f * G_CONST * time * time;
    }
    AimWeapon(best, dir);
    const float now = Glob.time.toFloat();
    // (each once on the target: they fly straight unless locked on)
    const int sim = mode->_ammo->_simulation;
    // (rockets within 10 degrees: they scatter anyway, and the nose is never quite on)
    const float on = sim == AmmoShotMissile ? 0.99f : sim == AmmoShotBullet ? 0.996f : 0.985f;
    if (now >= _strikeNext && GetWeaponLoaded(best) && GetWeaponDirection(best).CosAngle(dir) > on)
    {
        const bool fired = FireWeapon(best, t);
        // a missile at a time, its flight waited out; rockets in salvos of
        // four; the gun in bursts
        if (!fired)
        {
            _strikeNext = now + 1.0f;
        }
        else if (sim == AmmoShotMissile)
        {
            _strikeNext = now + dist / 250.0f + 1.0f;
        }
        else if (sim == AmmoShotRocket)
        {
            _strikeNext = now + (++_strikeSalvo % 4 == 0 ? 2.5f : 0.25f);
        }
        else
        {
            _strikeNext = now + 0.06f;
        }
        if (fired && (sim != AmmoShotBullet || now >= _strikeLogged))
        {
            _strikeLogged = now + 5;
            LOG_INFO(AI, "Strike: {} fires {} at {} from {:.0f} m", (const char*)GetType()->GetName(),
                     (const char*)mode->_ammo->GetName(), (const char*)t->GetType()->GetName(), dist);
        }
    }
    else if (now >= _strikeAimLogged)
    {
        _strikeAimLogged = now + 5;
        LOG_INFO(AI, "Strike: {} aiming at {} from {:.0f} m (off by {:.1f} deg, loaded {})", (const char*)GetType()->GetName(),
                 (const char*)t->GetType()->GetName(), dist,
                 std::acos(std::clamp(GetWeaponDirection(best).CosAngle(dir), -1.f, 1.f)) * 57.29578f,
                 GetWeaponLoaded(best) ? "yes" : "no");
    }
    return true;
}

void HelicopterAuto::AIGunner(AIUnit* unit, float deltaT)
{
    PoseidonAssert(unit);
    if (StrikeFire())
    {
        return;
    }

    if (!GetFireTarget())
    {
        return;
    }

    if (!_fire._fireTarget || _fire.GetTargetFinished(unit))
    {
        _fire._fireMode = -1;
        _fire._fireTarget = nullptr;
        return;
    }

    // men: the gun, not the rockets (hovering off them with its nose level,
    // the rockets never came to bear and the gunner sat on them; the owner 12-02)
    if (EntityAI* prey = GetFireTarget()->idExact; !Squad::StockSenses() && prey && prey->GetType()->IsKindOf(GWorld->Preloaded(VTypeMan)) &&
                                                   _currentWeapon >= 0 && _currentWeapon < NMagazineSlots())
    {
        const WeaponModeType* mode = GetWeaponMode(_currentWeapon);
        if (!mode || !mode->_ammo || mode->_ammo->_simulation != AmmoShotBullet)
        {
            for (int i = 0; i < NMagazineSlots(); i++)
            {
                const WeaponModeType* other = GetWeaponMode(i);
                const Magazine* magazine = GetMagazineSlot(i)._magazine;
                if (other && other->_ammo && other->_ammo->_simulation == AmmoShotBullet && magazine && magazine->_ammo > 0)
                {
                    SelectWeapon(i);
                    _fire._fireMode = i;
                    break;
                }
            }
        }
    }

    AimWeapon(_currentWeapon, GetFireTarget());

    if (_currentWeapon < 0)
    {
        return;
    }
    // (debug: why the gunner holds his fire, once a second: GPDBG_AIFIRE)
    if (std::getenv("GPDBG_AIFIRE"))
    {
        static float logged = -10;
        if (Glob.time.toFloat() - logged > 1)
        {
            logged = Glob.time.toFloat();
            const WeaponModeType* mode = GetWeaponMode(_currentWeapon);
            LOG_INFO(AI, "GPDBG aifire {} weapon {} ({}) prepareOnly {} loaded {} aimed {:.2f} visible {:.2f} ready {} enabled {} since shot {:.2f}",
                     (const char*)GetType()->GetName(), _currentWeapon,
                     mode && mode->_ammo ? (const char*)mode->_ammo->GetName() : "-", _fire._firePrepareOnly,
                     GetWeaponLoaded(_currentWeapon), GetAimed(_currentWeapon, GetFireTarget()),
                     GetFireTarget()->idExact ? _visTracker.Value(this, _currentWeapon, GetFireTarget()->idExact) : -1.0f,
                     GetWeaponReady(_currentWeapon, GetFireTarget()), GetAIFireEnabled(GetFireTarget()),
                     Glob.time - _lastShotTime);
            if (EntityAI* seen = GetFireTarget()->idExact)
            {
                const Vector3 gun = PositionModelToWorld(GetWeaponPoint(_currentWeapon));
                LOG_INFO(AI, "GPDBG aifire seen {:.1f} s ago, line from the gun {:.2f}, from the eye {:.2f}, gun {:.1f} m above it, posError {:.1f}",
                         static_cast<float>(Glob.time - GWorld->VisibilityTime(CommanderUnit(), seen)),
                         GLandscape->Visible(gun, this, seen, 0, ObjIntersectFire),
                         GLandscape->Visible(CameraPosition(), this, seen, 0, ObjIntersectView), gun.Y() - seen->Position().Y(),
                         GetFireTarget()->posError.Size());
            }
        }
    }
    // the gun on an enemy, the crew free to fire (combat, not holding fire): he
    // fires as it bears, not waiting for the pilot's word; the pilot's own
    // target choosing kept him "preparing" on infantry he had dead in his
    // sights, and the order to fire seldom came while the gun was on (the owner 12-01)
    bool gunFree = false;
    if (_fire._firePrepareOnly && !Squad::StockSenses()) // (a stock mission's gunner waits for the word)
    {
        const WeaponModeType* mode = GetWeaponMode(_currentWeapon);
        const AIGroup* grp = unit->GetGroup();
        const AICenter* center = grp ? grp->GetCenter() : nullptr;
        gunFree = mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotBullet && center &&
                  center->IsEnemy(GetFireTarget()->side) && unit->GetCombatMode() >= CMCombat && !unit->IsHoldingFire() &&
                  GetFireTarget()->idExact && !GetFireTarget()->idExact->IsDammageDestroyed();
    }
    if (_fire._firePrepareOnly && !gunFree)
    {
        return;
    }

    if (GetWeaponLoaded(_currentWeapon) && GetAimed(_currentWeapon, GetFireTarget()) >= 0.7 &&
        GetWeaponReady(_currentWeapon, GetFireTarget()))
    {
        if (!GetAIFireEnabled(GetFireTarget()))
        {
            ReportFireReady();
        }
        else
        {
            FireWeapon(_currentWeapon, GetFireTarget()->idExact);
            _fireState = FireDone;
            _fireStateDelay = Glob.time + 5; // leave some time to recover
        }
    }
}

// The AI's man at the second door gun: the nearest enemy he knows of that his gun
// reaches out of his door and has a clear line to, in bursts, the crew in combat
// and not holding fire. The other gunner has the crew's target.
void HelicopterAuto::SecondGunThink(AIUnit* unit)
{
    constexpr float Range = 900, Seen = 8;
    const int slot = CommanderGunSlot();
    const AIGroup* group = unit ? unit->GetGroup() : nullptr;
    if (slot < 0 || !group || !group->GetCenter() || unit->GetPerson()->QIsManual() || _isDead ||
        unit->GetCombatMode() < CMCombat || unit->IsHoldingFire())
    {
        _secondTarget = nullptr;
        return;
    }
    const TurretType& gun = Type()->_secondTurret;
    const float now = Glob.time.toFloat();
    const Vector3 muzzle = PositionModelToWorld(GetWeaponPoint(slot));
    if (now >= _secondThink)
    {
        _secondThink = now + 0.7f;
        static const EntityType* tank = VehicleTypes.New("Tank");
        EntityAI* best = nullptr;
        float nearest = Square(Range);
        const TargetList& targets = unit->GetGroup()->GetTargetList();
        for (int i = 0; i < targets.Size(); i++)
        {
            const Target* t = targets[i];
            EntityAI* who = t && t->idExact ? t->idExact.GetLink() : nullptr;
            if (!who || t->destroyed || who->IsDammageDestroyed() || !t->IsKnown() ||
                !group->GetCenter()->IsEnemy(t->side) || Glob.time - t->lastSeen > Seen ||
                (tank && who->GetType()->IsKindOf(tank)))
            {
                continue;
            }
            const Vector3 to = DirectionWorldToModel(who->AimingPosition() - muzzle);
            const float turn = -std::atan2(to.X(), to.Z()), elevation = std::atan2(to.Y(), to.SizeXZ());
            const float d2 = to.SquareSize();
            if (d2 < nearest && turn > gun._minTurn && turn < gun._maxTurn && elevation > gun._minElev &&
                elevation < gun._maxElev && GLandscape->Visible(muzzle, this, who, 0, ObjIntersectFire) > 0.5f)
            {
                nearest = d2;
                best = who;
            }
        }
        _secondTarget = best;
    }
    EntityAI* target = _secondTarget;
    if (!target || target->IsDammageDestroyed())
    {
        return;
    }
    Vector3 lead;
    if (!RoundLead(*this, slot, target->AimingPosition(), target->Speed(), lead))
    {
        return;
    }
    AimObserver(lead);
    // (a second or so at a time, wide of a man by a little: swung by hand)
    if (now >= _secondNextBurst)
    {
        _secondBurstUntil = now + 0.7f + GRandGen.RandomValue() * 0.9f;
        _secondNextBurst = _secondBurstUntil + 0.6f + GRandGen.RandomValue() * 1.2f;
    }
    if (now < _secondBurstUntil && GetWeaponLoaded(slot) &&
        GetWeaponDirection(slot).DotProduct(lead.Normalized()) > 0.9995f)
    {
        FireWeapon(slot, target);
    }
}

void HelicopterAuto::MoveWeapons(float deltaT)
{
    if (Type()->_secondWeapon.GetLength() > 0)
    {
        if (AIUnit* second = ObserverUnit())
        {
            SecondGunThink(second);
            _secondTurret._gunStabilized = true;
            _secondTurret.MoveWeapons(Type()->_secondTurret, second, deltaT, 3.0f);
        }
        else
        {
            _secondTurret.Stop(Type()->_secondTurret);
        }
    }
    AIUnit* unit = GunnerUnit();
    if (!unit)
    {
        _turret.Stop(Type()->_turret);
    }
    else
    {
        _turret._gunStabilized = true;
        // (its gun turret slewed three times a tank turret's rate: the M230's and the
        // nose guns' turrets turn at tens of degrees a second, and kept their
        // gunners several degrees off the lead as the aircraft manoeuvred; the owner 12-01)
        _turret.MoveWeapons(Type()->_turret, unit, deltaT, 3.0f);
    }
}

void HelicopterAuto::UpdateStopMode(AIUnit* unit)
{
    if (unit->GetState() == AIUnit::Stopping || unit->GetState() == AIUnit::Stopped)
    {
        _getinUnits.Compact();
        _getoutUnits.Compact();
        bool getin = _getinUnits.Size() > 0;
        bool getout = _getoutUnits.Size() > 0;
        bool supply = _supplyUnits.Size() > 0;
        bool pilot = false;
        for (int i = 0; i < _getoutUnits.Size(); i++)
        {
            if (_getoutUnits[i] == unit)
            {
                pilot = true;
                break;
            }
        }
        StopMode mode = SMNone;
        if (pilot || _landing == LMLand)
        {
            mode = SMLand;
        }
        else if (getin || supply || _landing == LMGetIn)
        {
            mode = SMGetIn;
        }
        else if (getout || _landing == LMGetOut)
        {
            mode = SMGetOut;
        }

        if (mode != _stopMode || unit->GetState() == AIUnit::Stopping && !unit->CheckEmpty(_stopPosition))
        {
            _stopMode = mode;
            FindStopPosition();
        }
    }
    else
    {
        _stopMode = SMNone;
    }
}

void HelicopterAuto::FindStopPosition()
{
    AIUnit* unit = DriverBrain();
    if (!unit)
    {
        Fail("No pilot");
        return;
    }

    bool found = false;

    Vector3 bestPos = Position();

    // preferred position lies in front of us
    Vector3 preferredPos = Position() + Speed() * 6;
    {
        VehicleNonAIType* heliHType = VehicleTypes.New("HeliH");
        float minDist2 = Square(500);

        for (int i = 0; i < GWorld->NBuildings(); i++)
        {
            Vehicle* veh = GWorld->GetBuilding(i);
            if (!veh)
            {
                continue;
            }
            const VehicleNonAIType* type = veh->GetNonAIType();
            if (!type)
            {
                continue;
            }
            if (!type->IsKindOf(heliHType))
            {
                continue;
            }
            float dist2 = Position().Distance2(veh->Position());
            if (dist2 >= minDist2)
            {
                continue;
            }
            // check if H is free
            if (!unit->CheckEmpty(veh->Position()))
            {
                continue;
            }
            // ok
            minDist2 = dist2;
            bestPos = veh->Position();
            found = true;
        }
    }

    if (!found)
    {
        // unlock while searching
        PerformUnlock();

        float bestCost = 1e10;
        int range = 2;
        do
        {
            // check neighbourghodd
            // increase range if necessary
            int x = toIntFloor(preferredPos.X() * InvLandGrid);
            int z = toIntFloor(preferredPos.Z() * InvLandGrid);
            for (int xx = x - range; xx <= x + range; xx++)
            {
                for (int zz = z - range; zz <= z + range; zz++)
                {
                    GeographyInfo info = GLOB_LAND->GetGeography(xx, zz);
                    float cost = 0;
                    if (info.u.waterDepth > 0)
                    {
                        continue;
                    }
                    if (info.u.full)
                    {
                        continue;
                    }
                    if (info.u.howManyObjects)
                    {
                        continue;
                    }
                    int grad = info.u.gradient;
                    if (_stopMode == SMLand)
                    {
                        if (grad >= 4)
                        {
                            continue;
                        }
                        const static int gradPenalty[4] = {0, 5, 10, 30};
                        cost += gradPenalty[grad];
                        if (info.u.road)
                        {
                            cost += 10;
                        }
                    }
                    else
                    {
                        if (grad >= 5)
                        {
                            continue;
                        }
                        const static int gradPenalty[5] = {0, 0, 2, 5, 10};
                        cost += gradPenalty[grad];
                        if (info.u.road)
                        {
                            cost += 2;
                        }
                    }
                    cost += sqrt((xx - x) * (xx - x) + (zz - z) * (zz - z)) * 0.5; // small penalty for distance
                    Vector3 pos, normal;
                    pos.Init();
                    normal.Init();
                    pos[0] = xx * LandGrid + LandGrid * 0.5, pos[2] = zz * LandGrid + LandGrid * 0.5;
                    pos[1] = GLOB_LAND->RoadSurfaceYAboveWater(pos[0], pos[2]);
                    // check for object collision at given place
                    if (bestCost > cost)
                    {
                        // AIUnit *unit=DriverBrain();
                        if (!AIUnit::FindFreePosition(pos, normal, false, this))
                        {
                            continue;
                        }
                        bestPos = pos;
                        bestCost = cost;
                    }
                }
            }
        } while (bestCost > 10 && (range += 2) < 8);

        PerformLock();
    }

    if ((_stopPosition - bestPos).SquareSize() > Square(4))
    {
        // reset only when there is significant change
        ResetAutopilot();
    }
    _stopPosition = bestPos;
}

namespace
{
// How far an enemy's guns reach a helicopter (its cannon, its heavy machine
// gun; its missiles not counted: an ATGM's no match for a moving gunship), 0
// none; and whether it is real air defence (an AA missile, an AA gun's vehicle)
float GunReach(const EntityAI* who, bool& airDefence, bool& aaGun)
{
    airDefence = false;
    aaGun = false;
    float reach = 0;
    const char* name = who->GetType()->GetName();
    std::string lower = name ? name : "";
    for (char& c : lower)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (lower.rfind("zsu", 0) == 0 || lower.rfind("vulcan", 0) == 0 || lower.find("shilka") != std::string::npos ||
        lower.find("tunguska") != std::string::npos)
    {
        aaGun = true; // (its guns reach further: HeliGunReachAAA)
    }
    for (int i = 0; i < who->NMagazineSlots(); i++)
    {
        const Magazine* magazine = who->GetMagazineSlot(i)._magazine;
        const WeaponModeType* mode = who->GetWeaponMode(i);
        const AmmoType* ammo = mode ? mode->_ammo : nullptr;
        if (!ammo || !magazine || magazine->_ammo <= 0)
        {
            continue;
        }
        if (ammo->_simulation == AmmoShotMissile && ammo->airLock)
        {
            airDefence = true; // (a SAM)
        }
        else if (ammo->_simulation == AmmoShotBullet || ammo->_simulation == AmmoShotShell)
        {
            reach = std::max(reach, ammo->hit >= 20 ? EffectTuning::HeliGunReachCannon
                                    : ammo->hit >= 12 ? EffectTuning::HeliGunReachHMG
                                                      : 0.0f);
        }
    }
    if (aaGun && reach > 0)
    {
        reach = std::max(reach, EffectTuning::HeliGunReachAAA);
    }
    return reach;
}

// Whether it has guided missiles left to fire from beyond a gun's reach
bool HasGuidedMissiles(const EntityAI* self)
{
    for (int i = 0; i < self->NMagazineSlots(); i++)
    {
        const Magazine* magazine = self->GetMagazineSlot(i)._magazine;
        const WeaponModeType* mode = self->GetWeaponMode(i);
        const AmmoType* ammo = mode ? mode->_ammo : nullptr;
        if (ammo && magazine && magazine->_ammo > 0 && ammo->_simulation == AmmoShotMissile &&
            (ammo->manualControl || ammo->irLock || ammo->laserLock) && !ammo->airLock)
        {
            return true;
        }
    }
    return false;
}

// Whether it has weapons to fight armour with at all (missiles, rockets, a
// heavy gun; a transport's door guns not): only then does it hold off armour
// to fight it, a transport just flying past it evasively
bool HasAttackWeapons(const EntityAI* self)
{
    for (int i = 0; i < self->NMagazineSlots(); i++)
    {
        const Magazine* magazine = self->GetMagazineSlot(i)._magazine;
        const WeaponModeType* mode = self->GetWeaponMode(i);
        const AmmoType* ammo = mode ? mode->_ammo : nullptr;
        if (!ammo || !magazine || magazine->_ammo <= 0)
        {
            continue;
        }
        if ((ammo->_simulation == AmmoShotMissile && !ammo->airLock) ||
            ((ammo->_simulation == AmmoShotBullet || ammo->_simulation == AmmoShotShell) && ammo->hit >= 12))
        {
            return true;
        }
    }
    return false;
}
} // namespace

bool HelicopterAuto::StandOff(AIUnit* unit)
{
    using namespace EffectTuning;
    const float now = Glob.time.toFloat();
    // badly hurt: out of the fight for good
    if (_breakOffs == 0 && GetTotalDammage() >= HeliRetreatTotal)
    {
        _breakOffs = 1;
        _breakOffAway = Position() - _lastAttacker;
        _breakOffUntil = now + HeliRetreatFor;
        LOG_INFO(AI, "{}: badly damaged ({:.2f}), leaves the fight", (const char*)GetDebugName(), GetTotalDammage());
    }
    // shot up in the fight: a break away from whoever does it, then back
    if (now - _damageMarkTime > HeliThreatenedWindow)
    {
        if (GetTotalDammage() - _damageMark >= HeliThreatenedDamage && now >= _breakOffUntil)
        {
            _breakOffAway = Position() - _lastAttacker;
            _breakOffUntil = now + HeliThreatenedFor;
            _evadeUntil = std::max(_evadeUntil, now + HeliEvadeAfterHit);
            LOG_INFO(AI, "{}: under fire ({:.2f} in {:.0f} s), breaks away and comes back evading", (const char*)GetDebugName(),
                     GetTotalDammage() - _damageMark, HeliThreatenedWindow);
        }
        _damageMark = GetTotalDammage();
        _damageMarkTime = now;
    }
    // a part damaged (a rotor, the engine, the avionics): out of the fight,
    // away from whoever did it
    if (_breakOffs == 0 &&
        std::max({MainRotorLoss(), TailRotorLoss(), AvionicsLoss(), GetHitCont(Type()->_engineHit)}) >= HeliRetreatDamage)
    {
        _breakOffs = 1;
        _breakOffAway = Position() - _lastAttacker;
        _breakOffUntil = now + HeliRetreatFor;
        LOG_INFO(AI, "{}: damaged, leaves the fight", (const char*)GetDebugName());
    }
    // what it knows of that can hurt it: armour fought from beyond its guns'
    // reach, air defence flown past evasively rather than fled (the owner 11-29)
    if (now >= _breakOffUntil && now >= _airDefenceCheck && unit->GetGroup() && unit->GetGroup()->GetCenter())
    {
        _airDefenceCheck = now + 1;
        AICenter* center = unit->GetGroup()->GetCenter();
        const TargetList& targets = unit->GetGroup()->GetTargetList();
        const bool missiles = HasGuidedMissiles(this);
        const bool attack = missiles || HasAttackWeapons(this);
        const Target* holdOn = nullptr;   // (the nearest it holds off from)
        const Target* backFrom = nullptr; // (the one it is well inside the reach of)
        float holdRange = 0, backDepth = 1;
        float edge = 1e9f; // (how far it is from the nearest edge it holds at)
        const Target* evadeFrom = nullptr;
        for (int i = 0; i < targets.Size(); i++)
        {
            const Target* t = targets[i];
            EntityAI* who = t && t->idExact ? t->idExact.GetLink() : nullptr;
            static const bool diag = std::getenv("GPDBG_HELITHREAT") != nullptr;
            if (diag && who)
            {
                LOG_INFO(AI, "{}: threat? {} known {} side {} enemy {} seen {:.0f} s ago, {:.0f} m",
                         (const char*)GetDebugName(), (const char*)who->GetType()->GetName(), t->IsKnown(),
                         static_cast<int>(t->side), center->IsEnemy(t->side), (Glob.time - t->lastSeen),
                         t->AimingPosition().DistanceXZ(Position()));
            }
            // (seen within the minute: still there, though no longer made out from out here)
            if (!who || t->destroyed || who->IsDammageDestroyed() || Glob.time - t->lastSeen > 60 || Glob.time < t->lastSeen)
            {
                continue;
            }
            // (a vehicle seen but not yet made out, its side unknown: an enemy's
            // all the same; the crews spot armour well before they can tell whose,
            // only then were the gunships already inside an AA gun's reach)
            const bool isMan = who->GetType()->IsKindOf(GWorld->Preloaded(VTypeMan));
            if (!center->IsEnemy(t->side) &&
                (isMan || t->side != TSideUnknown || !center->IsEnemy(who->GetType()->GetTypicalSide())))
            {
                continue;
            }
            // (not an emplaced machine gun or grenade launcher, nor a machine
            // gunner: the gunships' prey; of the men only the AA launchers)
            const float air = who->GetType()->GetThreat()[VAir];
            const EntityAIType* kind = who->GetType();
            const bool emplaced = kind->IsKindOf(VehicleTypes.New("M2StaticMG"));
            const bool man = kind->IsKindOf(GWorld->Preloaded(VTypeMan));
            const bool launcher = kind->IsKindOf(VehicleTypes.New("SoldierEAA")) || kind->IsKindOf(VehicleTypes.New("SoldierWAA"));
            if (emplaced || (man && (!launcher || air < AirDefenceStrong)))
            {
                continue;
            }
            bool sam = false, aaGun = false;
            const float reach = GunReach(who, sam, aaGun);
            sam = sam || launcher;
            const float dist = t->AimingPosition().DistanceXZ(Position());
            // AA missiles: not to be outranged; flown past low, fast and weaving
            if (sam)
            {
                if (dist < std::max(HeliSamEvadeRange, reach))
                {
                    evadeFrom = evadeFrom ? evadeFrom : t;
                }
                continue;
            }
            if (reach <= 0)
            {
                continue;
            }
            // guns (a tank's, an IFV's, an AA gun's): fought from beyond their
            // reach with missiles, from the gunship's own range without; a
            // transport, or a gunship that cannot outrange an AA gun, evading
            // (_standOffScale: crept in while its crew cannot make the vehicle out from out there)
            const float range = (missiles ? reach : std::min(reach, HeliNoMissileStandOff)) * _standOffScale;
            if (dist < reach && (!attack || aaGun))
            {
                evadeFrom = evadeFrom ? evadeFrom : t;
            }
            // (an AA gun it cannot outrange: no holding off it, only evading)
            if (!attack || (aaGun && !missiles))
            {
                continue;
            }
            // (coming up on it: slowing down so as to stop at the edge, not
            // be carried past it into its reach)
            edge = std::min(edge, dist - range - HeliHoldBand * 0.5f);
            // (an AA gun outranged by its missiles: backed out of its reach altogether)
            if (dist < range * (aaGun && missiles ? 1.0f : HeliHoldInner))
            {
                if (dist / range < backDepth)
                {
                    backDepth = dist / range, backFrom = t;
                }
            }
            else if (dist < range + HeliHoldBand && (!holdOn || dist < holdOn->AimingPosition().DistanceXZ(Position())))
            {
                holdOn = t, holdRange = range;
            }
        }
        // (coming up on a gun vehicle's edge: braking in time to stop there)
        _approachCap = edge < HeliBrakeFrom ? std::max(HeliBrakeSlowest, HeliBrakeSlowest + edge * HeliBrakePerMetre) : -1;
        // holding off with nothing for its gunner to fire at (haze, dusk: its
        // crew cannot make the vehicle out from out there): creeping in, a
        // step at a time, no nearer than HeliCreepFloor of the reach; its
        // gunner on something, it holds there; nothing about, back out to the
        // full stand-off once it has met none for HeliCreepForget s
        if (holdOn || backFrom)
        {
            _standOffSeen = now;
            const Target* aim = GetFireTarget();
            if (aim && aim->idExact && !aim->idExact->IsDammageDestroyed())
            {
                _standOffCreep = now;
            }
            else if (now - _standOffCreep > HeliCreepEvery)
            {
                _standOffCreep = now;
                if (_standOffScale > HeliCreepFloor)
                {
                    _standOffScale = std::max(HeliCreepFloor, _standOffScale - HeliCreepStep);
                    LOG_INFO(AI, "{}: cannot make it out, creeps in (stand-off {:.0f} %)", (const char*)GetDebugName(),
                             _standOffScale * 100);
                }
            }
        }
        else if (edge > HeliBrakeFrom && now - _standOffSeen > HeliCreepForget)
        {
            _standOffScale = 1;
            _standOffCreep = now;
        }
        if (evadeFrom)
        {
            if (now >= _evadeUntil)
            {
                LOG_INFO(AI, "{}: in reach of {} {:.0f} m off, flies evasively", (const char*)GetDebugName(),
                         (const char*)evadeFrom->idExact->GetType()->GetName(),
                         evadeFrom->AimingPosition().DistanceXZ(Position()));
            }
            _evadeUntil = std::max(_evadeUntil, now + 2);
        }
        if (backFrom)
        {
            // inside its guns' reach: backing out, its nose still on it (the
            // gunner can fire on the way), checked again each second; no dash
            // away to lose sight of it and come back in again
            if (!_holdBack || now >= _holdUntil)
            {
                LOG_INFO(AI, "{}: too near {} ({:.0f} m), backs out facing it", (const char*)GetDebugName(),
                         (const char*)backFrom->idExact->GetType()->GetName(), backFrom->AimingPosition().DistanceXZ(Position()));
            }
            _holdFacing = backFrom->AimingPosition() - Position();
            _holdUntil = now + 1.5f;
            _holdBack = true;
        }
        else if (!holdOn && attack)
        {
            // what its gunner is on with the gun or rockets that cannot hurt it
            // from where it is (men, a truck, a gun nest): held at the gun's
            // range with its nose on it, backed out if it has come too close,
            // not flown at and over (the owner 12-02: the AH-64 flew straight over the
            // men its gunner was firing on, then away with them beyond his gun's
            // traverse)
            constexpr float GunHoldOuter = 800.0f; // m: no nearer than this to start holding
            constexpr float GunHoldInner = 350.0f; // m: nearer, backed out
            const Target* aim = GetFireTarget();
            EntityAI* prey = aim && aim->idExact ? aim->idExact.GetLink() : nullptr;
            const WeaponModeType* mode = _currentWeapon >= 0 ? GetWeaponMode(_currentWeapon) : nullptr;
            const bool gunOrRockets = mode && mode->_ammo &&
                                      (mode->_ammo->_simulation == AmmoShotBullet || mode->_ammo->_simulation == AmmoShotRocket ||
                                       (mode->_ammo->_simulation == AmmoShotMissile && !mode->_ammo->irLock &&
                                        !mode->_ammo->manualControl && !mode->_ammo->laserLock && mode->_ammo->maxControlRange <= 0));
            if (prey && !prey->IsDammageDestroyed() && !prey->Airborne() && gunOrRockets && center->IsEnemy(aim->side))
            {
                const float dist = aim->AimingPosition().DistanceXZ(Position());
                if (dist < GunHoldOuter)
                {
                    const bool back = dist < GunHoldInner;
                    if (now >= _holdUntil || back != _holdBack)
                    {
                        LOG_INFO(AI, "{}: {} {} at {:.0f} m, its gunner on it", (const char*)GetDebugName(),
                                 back ? "backs out from" : "holds off", (const char*)prey->GetType()->GetName(), dist);
                    }
                    _holdFacing = aim->AimingPosition() - Position();
                    _holdUntil = now + 1.5f;
                    _holdBack = back;
                }
            }
        }
        if (holdOn && !backFrom)
        {
            // (its guns' reach: no nearer, hovering with its nose on it while the gunner fires)
            if (_holdBack || now >= _holdUntil)
            {
                const Target* aim = GetFireTarget();
                LOG_INFO(AI, "{}: holds off {} at {:.0f} m (stand-off {:.0f} m{}; gunner on {})", (const char*)GetDebugName(),
                         (const char*)holdOn->idExact->GetType()->GetName(), holdOn->AimingPosition().DistanceXZ(Position()),
                         holdRange, missiles ? ", its missiles to fire" : "",
                         aim && aim->idExact ? (const char*)aim->idExact->GetType()->GetName() : "nothing");
            }
            _holdFacing = holdOn->AimingPosition() - Position();
            _holdUntil = now + 2;
            _holdBack = false;
        }
    }
    if (now >= _breakOffUntil && now < _holdUntil)
    {
        // hovering where it is, turned to face it (the gunner's missiles on
        // their way); air defence about, side-stepping left and right lower down.
        // (the nose on what its gunner is engaging, if anything: turning to
        // each threat in turn, a tank and an AA gun side by side, his aim never
        // settled and he fired nothing)
        Vector3 facing = _holdFacing;
        if (const Target* aim = GetFireTarget(); aim && aim->idExact && !aim->idExact->IsDammageDestroyed())
        {
            facing = aim->AimingPosition() - Position();
        }
        facing[1] = 0;
        if (facing.SquareSize() > 1)
        {
            _pilotHeading = atan2(facing.X(), facing.Z());
        }
        _pilotSpeedHelper = true;
        _pilotDirHelper = true;
        _pilotHeightHelper = true;
        _pilotSpeed = VZero;
        _pilotHeight = 60;
        if (now < _evadeUntil)
        {
            const float side = std::sin(now * (2 * H_PI / HeliEvadePeriod)) >= 0 ? 1.0f : -1.0f;
            _pilotSpeed = Vector3(side * 12, 0, 0);
            _pilotHeight = 40;
        }
        if (_holdBack)
        {
            _pilotSpeed[2] = -HeliBackOutSpeed; // (backing out, nose on it)
        }
        return true;
    }
    if (now >= _breakOffUntil)
    {
        return false;
    }
    // flying away, low and fast
    _sweepTarget = nullptr;
    Vector3 away = _breakOffAway;
    away[1] = 0;
    if (away.SquareSize() < 1)
    {
        away = Direction();
        away[1] = 0;
    }
    away.Normalize();
    _pilotHeading = atan2(away.X(), away.Z());
    _pilotSpeedHelper = true;
    _pilotDirHelper = true;
    _pilotHeightHelper = true;
    _pilotSpeed = Vector3(0, 0, Type()->GetMaxSpeedMs() * 0.8f);
    _pilotHeight = 40;
    return true;
}

void HelicopterAuto::AIPilot(AIUnit* unit, float deltaT)
{
    PoseidonAssert(unit);
    PoseidonAssert(unit->GetSubgroup());
    if (!unit->GetSubgroup())
    {
        return;
    }
    bool isLeader = unit->IsSubgroupLeader();

    _pilotSpeedHelper = true;
    _pilotDirHelper = true;
    _pilotHeightHelper = true;

    // the engine gone, in the air: autorotation. Collective down, flying on at
    // a steady speed to keep the blades turning, then the flare: the descent
    // checked on the rotor's stored energy just over the ground.
    if (EngineLost() && !_landContact && !_isDead)
    {
        const float agl = Position().Y() - GLOB_LAND->SurfaceYAboveWater(Position()[0], Position()[2]);
        _pilotDirHelper = false;
        _backRotorWanted = 0;
        _pilotSpeed = Vector3(0, 0, agl > 30 ? 20.0f : agl > 8 ? agl * 0.6f : 0.0f);
        _pilotHeight = agl > 10 ? 0.0f : std::max(0.0f, agl - 1.5f);
        return;
    }

    _dirCompensate = 1;
    _avoidBankJitter = false;

    Vector3 steerPos = SteerPoint(2.0, 4.0);

    Vector3 steerWant = PositionWorldToModel(steerPos);

    float headChange = atan2(steerWant.X(), steerWant.Z());
    float speedWanted = 0;

    float inCombat = 2 - _nearestEnemy * (1.0 / 400);
    saturate(inCombat, 0, 1);
    speedWanted = Type()->GetMaxSpeedMs() * inCombat * 0.5;

    if (unit->GetCombatMode() <= CMSafe)
    {
        inCombat = 0;
    }

    Target* assigned = unit->GetTargetAssigned();
    if (assigned && _sweepTarget != assigned && Type()->_enableSweep)
    {
        _sweepTarget = assigned;
        _sweepState = SweepDisengage;
        _sweepDelay = Glob.time + 10;
    }

    if (_sweepTarget)
    {
        EntityAI* swAI = _sweepTarget->idExact;
        if (unit->GetCombatMode() <= CMSafe || !unit->IsFireEnabled(_sweepTarget))
        {
            _sweepTarget = nullptr;
        }
        // check if target is alive
        else if (
            // destroyed
            !swAI ||
            swAI->IsDammageDestroyed()
            // or not enemy and not ordered to fire
            || _sweepTarget->State(unit) < TargetEnemy && unit->GetEnableFireTarget() != _sweepTarget)
        {
            _sweepTarget = nullptr;
        }
    }

    // (the gun run's dive let go first: left set, it held the nose down
    // through a stand-off, the helicopter carried on into the guns' reach)
    _forceDive = 1;
    _forceBank = 1;
    // (not in a stock mission: its helicopters fly as the stock game's; the owner 12-05)
    if (!Squad::StockSenses() && StandOff(unit))
    {
        return;
    }


    UpdateStopMode(unit);

    bool autopilot = false;
    if (unit->GetState() == AIUnit::Stopping || unit->GetState() == AIUnit::Stopped)
    {
        Vector3 sPos = _stopPosition;
        if (_stopMode == SMGetIn)
        {
            sPos[1] += 1.0;
        }
        else if (_stopMode == SMGetOut)
        {
            sPos[1] += 2.0;
        }

        // direction - opposite to wind
        Vector3Val windDir = GLandscape->GetWind();

        float windSize = windDir.Size();

        Vector3 landDir = Direction();
        if (windSize > 0.5)
        {
            float windFactor = windSize * 0.3;
            saturate(windFactor, 0, 0.5);

            landDir = windDir * windFactor + Direction() * (1 - windFactor);
            landDir[1] = 0;
            landDir.Normalize();
        }

        Autopilot(deltaT, _stopPosition, VZero, landDir, VZero);
        speedWanted = 0;

        if (_landContact)
        {
            if (_stopMode == SMLand)
            {
                StopRotor();
                if (_rotorSpeed < 0.7)
                {
                    UpdateStopTimeout();
                    // note: Pilot may get out - Brain may be nullptr
                    unit->SendAnswer(AI::StepCompleted);
                    if (unit->IsFreeSoldier())
                    {
                        return;
                    }
                }
            }
            if (unit->GetState() == AIUnit::Stopping)
            {
                UpdateStopTimeout();
                // note: Pilot may get out - Brain may be nullptr
                unit->SendAnswer(AI::StepCompleted);
                if (unit->IsFreeSoldier())
                {
                    return;
                }
            }
        }

        float bottomY = Position().Y() + _shape->GeometryLevel()->Min().Y();
        switch (_stopMode)
        {
            case SMLand:
                autopilot = true;
                if (_state == AutopilotReached)
                {
                    float curSurfaceY = GLOB_LAND->RoadSurfaceYAboveWater(Position().X(), Position().Z());
                    if (Position().Y() <= curSurfaceY + 2.5f || bottomY < curSurfaceY + 0.5f)
                    {
                        StopRotor();
                    }
                }
                break;
            case SMGetIn:
            case SMGetOut:
                if (_state == AutopilotReached)
                {
                    if (Position().Y() <= _stopPosition.Y() + 2.5f || bottomY < _stopPosition.Y() + 0.5f)
                    {
                        if (unit->GetState() == AIUnit::Stopping)
                        {
                            UpdateStopTimeout();
                            unit->SendAnswer(AI::StepCompleted);
                            PoseidonAssert(!unit->IsFreeSoldier());
                        }
                    }
                }
                autopilot = true;
                break;
        }
    }
    else if (_sweepTarget && Type()->_enableSweep)
    {
        bool laserTarget = _sweepTarget->idExact->GetType()->GetLaserTarget();
        speedWanted = laserTarget ? 0 : Type()->GetMaxSpeedMs() * 0.5f;
        Vector3 relPos = _sweepTarget->AimingPosition() - Position();
        float distXZ = relPos.SizeXZ();
        const float safeDistance = laserTarget ? 400 : 250;
        if (_sweepState == SweepDisengage)
        {
            Vector3 aimDir = PositionWorldToModel(_sweepTarget->AimingPosition());
            headChange = atan2(aimDir.X(), aimDir.Z());

            // move - to be hard target
            if (distXZ > safeDistance || fabs(headChange) < 0.5f)
            {
                _sweepState = SweepEngage;
                _sweepDelay = Glob.time + 25;
            }
            headChange = 0;
        }
        else if (_sweepState == SweepEngage)
        {
            Vector3 aimDir = PositionWorldToModel(_sweepTarget->AimingPosition());
            headChange = atan2(aimDir.X(), aimDir.Z());
            // move - to be hard target
            if (distXZ < 100)
            {
                _sweepState = SweepFire;
                _sweepDelay = Glob.time + 5; // start immediatelly
                _sweepDir = _sweepTarget->AimingPosition() - Position();
            }

            if (aimDir.Z() > 20 && fabs(headChange) < 0.2f)
            { // if the target is horizontally aimed, make vertical adjust
                float minSpeed = laserTarget ? Type()->GetMaxSpeedMs() * 0.3f : 0;
                float speed = ModelSpeed()[2];
                if (speed > minSpeed)
                { // we are flying fast enough
                    // actual aiming (using speed)
                    Vector3 relPos = _sweepTarget->AimingPosition() - Position();
                    _forceDive = (relPos.Y() - 3) * relPos.InvSizeXZ();
                    saturate(_forceDive, -0.7f, 0);
                }
            }
        }
        else if (_sweepState == SweepFire)
        {
            Vector3 relSweepDir = DirectionWorldToModel(_sweepDir);
            headChange = atan2(relSweepDir.X(), relSweepDir.Z());
            if (fabs(headChange) > 0.6 && (distXZ < 50 || distXZ > 150))
            {
                _sweepState = SweepDisengage;
                _sweepDelay = Glob.time + 10; // start immediatelly
            }
        }

        // sweep target should be slightly below
        float wantAbove = distXZ * 0.1;
        saturate(wantAbove, 30, 50);
        float wantY = _sweepTarget->AimingPosition().Y() + wantAbove;

        float curSurfaceY = GLOB_LAND->SurfaceYAboveWater(Position().X(), Position().Z());
        _pilotHeight = wantY - curSurfaceY;

        // when firing at laser target, do not fly too high
        saturate(_pilotHeight, 30, laserTarget ? 60 : 200);

        if (Glob.time > _sweepDelay)
        {
            _sweepTarget = nullptr;
        }
    }
    else if (!isLeader)
    {
        AIUnit* leader = unit->GetSubgroup()->Leader();
        if (!EngineIsOn() && leader)
        {
            VehicleWithAI* veh = leader->GetVehicle();
            if (veh->Airborne() || veh->Position().Distance2(Position()) > Square(200))
            {
                EngineOn();
            }
        }
        unit->ForceReplan();
        _limitSpeed = GetType()->GetMaxSpeedMs() * 1.5;

        if (leader)
        {
            Vector3Val relFormWanted = unit->GetFormationRelative() - leader->GetFormationRelative();

            VehicleWithAI* leaderVeh = leader->GetVehicle();

            Matrix4 formTransform;
            formTransform.SetDirectionAndUp(leaderVeh->Direction(), VUp);
            formTransform.SetPosition(leaderVeh->Position());

            Vector3 formPos = formTransform.FastTransform(relFormWanted);

            Autopilot(deltaT, formPos, leaderVeh->Speed(), leaderVeh->Direction(), leaderVeh->Speed());
            autopilot = true;

            Vector3Val leaderPos = leaderVeh->Position();
            float leaderSurfY = GLandscape->SurfaceYAboveWater(leaderPos.X(), leaderPos.Z());
            _pilotHeight = leaderPos.Y() - leaderSurfY;
            saturateMax(_pilotHeight, _defPilotHeight);
        }
        else
        {
            Autopilot(deltaT, Position(), VZero, Direction(), VZero);
        }
    }
    else
    {
        speedWanted = _limitSpeed;

#if DIAG_SPEED
        if (this == GWorld->CameraOn())
        {
            LOG_DEBUG(Physics, "Basic speed {:.1f}", speedWanted * 3.6);
        }
#endif

        const Path& path = unit->GetPath();
        if (path.Size() >= 2)
        {
            EngineOn();

            float precision = GetPrecision();
            //_moveMode=gotoNormal;
            float cost = path.CostAtPos(Position());
            Vector3 pos = path.PosAtCost(cost, Position());

            float distEnd2 = Position().Distance2(path.End());
            float dist2 = (Position() - pos).SquareSizeXZ();
            // check if we have first point of Plan complete
            if (distEnd2 < Square(precision) || cost > path.EndCost())
            {
                unit->SendAnswer(AI::StepCompleted);
                //				unit->ForceReplan();
            }
            if (dist2 > Square(precision * 3))
            {
                unit->SendAnswer(AI::StepTimeOut);
            }
            _pilotHeight = _defPilotHeight;
        }
        else
        {
            speedWanted = 0;
            saturateMin(_pilotHeight, _defPilotHeight);
        }

        if (_stratGoToPos.SquareSize() > 0.1f)
        {
            // strategic target known
            float finalDist2 = (_stratGoToPos - Position()).SquareSizeXZ();
            if (finalDist2 < Square(1000))
            {
                float maxSpd = 60;
                if (finalDist2 < Square(500))
                {
                    maxSpd = 40;
                    if (finalDist2 < Square(300))
                    {
                        maxSpd = 20;
                        if (finalDist2 < Square(150))
                        {
                            maxSpd = 10;
                        }
                    }
                }
                saturateMin(speedWanted, maxSpd);
            }
        }

        saturate(speedWanted, -_limitSpeed, +_limitSpeed); // move max. by given speed
        if (inCombat >= 0.3f)
        {
            float combatSpeed = Type()->GetMaxSpeedMs() * inCombat * 0.5f;
            saturateMax(speedWanted, combatSpeed);
        }
        // an attack run: in slowly, the gunner's weapons bearing
        if (_strikeSpeed > 0)
        {
            saturateMin(speedWanted, _strikeSpeed);
        }
        // a gunship on the lookout (aware or in combat): no faster than it can
        // stop in once it makes out armour (about 2 km off), or it is carried
        // into the guns' reach before it can hold off
        if (unit->GetCombatMode() >= CMAware && HasAttackWeapons(this) && !Squad::StockSenses())
        {
            saturateMin(speedWanted, EffectTuning::HeliCombatCruise);
        }
    }

    PoseidonAssert(unit);

    // flying evasively (air defence in reach, a missile at it, shot up): low,
    // fast, weaving about its course, keeping on with what it is doing (not on
    // the ground, nor in a gun run's firing pass); each its own weave
    if (!autopilot && Glob.time.toFloat() < _evadeUntil && !_landContact &&
        !(_sweepTarget && _sweepState == SweepFire))
    {
        using namespace EffectTuning;
        const float now = Glob.time.toFloat();
        const float phase = static_cast<float>((reinterpret_cast<uintptr_t>(this) >> 6) & 15);
        saturateMax(speedWanted, Type()->GetMaxSpeedMs() * 0.6f);
        headChange += HeliEvadeWeave * std::sin(now * (2 * H_PI / HeliEvadePeriod) + phase);
        saturateMin(_pilotHeight, HeliEvadeHeight);
    }
    // coming up on the edge it will hold a gun vehicle off at: slowing down
    // to stop there (at full tilt it was carried well inside its reach)
    if (!autopilot && _approachCap > 0 && Glob.time.toFloat() < _airDefenceCheck + 1)
    {
        saturateMin(speedWanted, _approachCap);
    }

    AvoidCollision(deltaT, speedWanted, headChange);

    if (!autopilot)
    {
        float avoidGround = 0.5f;
        float speedSize = fabs(ModelSpeed().Z());
        saturateMax(avoidGround, speedSize * 0.35f);

        _pilotSpeed = Vector3(0, 0, speedWanted);

        if (avoidGround > 0)
        {
            AvoidGround(avoidGround);
        }

        if (ModelSpeed().Z() - speedWanted > Type()->GetMaxSpeedMs() * 0.5f && speedWanted >= 0)
        {
            BrakingManeuver();
        }
        else
        {
            float maxTurn = H_PI;
            if (inCombat > 0.1)
            {
                const float maxTurnInCombat = 0.3f;
                const float maxTurnNoCombat = 0.9f;
                maxTurn = (maxTurnInCombat - maxTurnNoCombat) * inCombat + maxTurnNoCombat;
            }
            saturate(headChange, -maxTurn, +maxTurn);
            float curHeading = atan2(Direction()[0], Direction()[2]);
            _pilotHeading = curHeading + headChange;
        }
    }
}

void HelicopterAuto::DrawDiags()
{
    if (CommanderUnit())
    {
        LODShapeWithShadow* forceArrow = GScene->ForceArrow();

        if (_stopPosition.SquareSize() > 0.5)
        {
            Ref<Object> obj = new ObjectColored(GScene->Preloaded(SphereModel), -1);
            obj->SetPosition(_stopPosition);
            obj->SetScale(2);
            obj->SetConstantColor(PackedColor(Color(1, 0, 1)));
            GLandscape->ShowObject(obj);
        }

#if 1
        {
            Matrix3 rotY(MRotationY, -_pilotHeading);
            Vector3 pilotDir = rotY.Direction();
            Ref<Object> arrow = new Object(forceArrow, -1);
            Point3 pos = Position() + Vector3(0, 5, 0);

            float size = 0.6;
            arrow->SetPosition(pos);
            arrow->SetOrient(pilotDir, VUp);
            arrow->SetPosition(arrow->PositionModelToWorld(forceArrow->BoundingCenter() * size));
            arrow->SetScale(size);
            arrow->SetConstantColor(PackedColor(Color(1, 1, 0)));

            GScene->ObjectForDrawing(arrow);
        }
#endif
    }

    base::DrawDiags();
}

RString HelicopterAuto::DiagText() const
{
    RString text = base::DiagText();
    char buf[256];
    snprintf(buf, sizeof(buf), " pSpd=%.1f, MRW=%.2f, ", _pilotSpeed[2] * 3.6, _mainRotorWanted);
    if (_state != AutopilotNear)
    {
        text = text + FindEnumName(_state);
    }
    return text + RString(buf);
}

LSError Helicopter::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))

#define SERIAL(name) PARAM_CHECK(ar.Serialize(#name, _##name, 1))
#define SERIAL_DEF(name, value) PARAM_CHECK(ar.Serialize(#name, _##name, 1, value))

    if (!IS_UNIT_STATUS_BRANCH(ar.GetArVersion()))
    {
        SERIAL_DEF(rotorPosition, 0);
        SERIAL_DEF(rotorSpeed, 1);
        SERIAL_DEF(rotorSpeedWanted, 1);

        SERIAL_DEF(backRotor, 0);
        SERIAL_DEF(backRotorWanted, 0);
        SERIAL_DEF(mainRotor, 0);
        SERIAL_DEF(mainRotorWanted, 0);
        SERIAL_DEF(cyclicForward, 0);
        SERIAL_DEF(cyclicForwardWanted, 0);
        SERIAL_DEF(cyclicAside, 0);
        SERIAL_DEF(cyclicAsideWanted, 0);
        SERIAL_DEF(rotorDive, 0);
        SERIAL_DEF(rotorDiveWanted, 0);

        PARAM_CHECK(_turret.Serialize(ar))
        PARAM_CHECK(ar.Serialize("secondYRot", _secondTurret._yRot, 1, _secondTurret._yRot))
        PARAM_CHECK(ar.Serialize("secondXRot", _secondTurret._xRot, 1, _secondTurret._xRot))
    }
    /*
        SERIAL_DEF(gunYRot,0);SERIAL_DEF(gunYRotWanted,0);
        SERIAL_DEF(gunXRot,0);SERIAL_DEF(gunXRotWanted,0);
        SERIAL_DEF(gunXSpeed,0);SERIAL_DEF(gunYSpeed,0);
    */

    return LSOK;
}

template <>
const EnumName* Foundation::GetEnumNames(AutopilotState dummy)
{
    static const EnumName AutopilotStateNames[] = {
        EnumName(AutopilotFar, "FAR"),     EnumName(AutopilotBrake, "BRAKE"),     EnumName(AutopilotNear, "NEAR"),
        EnumName(AutopilotAlign, "ALIGN"), EnumName(AutopilotReached, "REACHED"), EnumName()};
    return AutopilotStateNames;
}

RString HelicopterAuto::GetActionName(const UIAction& action)
{
    switch (action.type)
    {
        case ATAutoHover:
            if (_hoveringAutopilot)
            {
                return LocalizeString(IDS_ACTION_HOVER_CANCEL);
            }
            else
            {
                return LocalizeString(IDS_ACTION_HOVER);
            }
    }
    return base::GetActionName(action);
}

void HelicopterAuto::PerformAction(const UIAction& action, AIUnit* unit)
{
    switch (action.type)
    {
        case ATAutoHover:
            _hoveringAutopilot = !_hoveringAutopilot;
            return;
    }
    base::PerformAction(action, unit);
}

void HelicopterAuto::GetActions(UIActions& actions, AIUnit* unit, bool now)
{
    if (unit && unit == DriverBrain() && QIsManual())
    {
        actions.Add(ATAutoHover, this, 0.9);
    }

    base::GetActions(actions, unit, now);
}

bool HelicopterAuto::IsStopped() const
{
    // check manual heli stopped
    // check height above surface
    if (_landContact || _objectContact)
    {
        return base::IsStopped();
    }

    // high flying heli cannot be stopped
    float surfaceY = GLOB_LAND->SurfaceYAboveWater(Position()[0], Position()[2]);
    float height = Position().Y() - surfaceY;
    if (height > 5)
    {
        return false;
    }

    return base::IsStopped();
}

LSError HelicopterAuto::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    if (!IS_UNIT_STATUS_BRANCH(ar.GetArVersion()))
    {
        PARAM_CHECK(ar.Serialize("defPilotHeight", _defPilotHeight, 1, 50))
        PARAM_CHECK(ar.Serialize("_pilotHeight", _pilotHeight, 1, 2.5))
        PARAM_CHECK(ar.Serialize("_pilotSpeed", _pilotSpeed, 1, VZero))
        PARAM_CHECK(ar.Serialize("_stopPosition", _stopPosition, 1, VZero))
        PARAM_CHECK(ar.SerializeEnum("state", _state, 1, AutopilotNear))
    }

    return LSOK;
}

NetworkMessageType HelicopterAuto::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCCreate:
            return NMTCreateHelicopter;
        case NMCUpdateGeneric:
            return NMTUpdateHelicopter;
        case NMCUpdatePosition:
            return NMTUpdatePositionHelicopter;
        default:
            return base::GetNMType(cls);
    }
}

class IndicesCreateHelicopter : public IndicesCreateVehicle
{
    typedef IndicesCreateVehicle base;

  public:
    int rotorSpeed;

    IndicesCreateHelicopter();
    NetworkMessageIndices* Clone() const override { return new IndicesCreateHelicopter; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesCreateHelicopter::IndicesCreateHelicopter()
{
    rotorSpeed = -1;
}

void IndicesCreateHelicopter::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(rotorSpeed)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesCreateHelicopter()
{
    using namespace Poseidon;
    return new IndicesCreateHelicopter();
}
namespace Poseidon
{

class IndicesUpdateHelicopter : public IndicesUpdateTransport
{
    typedef IndicesUpdateTransport base;

  public:
    int rotorSpeedWanted;
    int state;
    int pilotHeight;
    int pilotSpeed;
    int stopMode;
    int stopPosition;
    int pilotSpeedHelper;
    int pilotHeightHelper;
    int pilotDirHelper;

    IndicesUpdateHelicopter();
    NetworkMessageIndices* Clone() const override { return new IndicesUpdateHelicopter; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesUpdateHelicopter::IndicesUpdateHelicopter()
{
    rotorSpeedWanted = -1;
    state = -1;
    pilotHeight = -1;
    pilotSpeed = -1;
    stopMode = -1;
    stopPosition = -1;
    pilotSpeedHelper = -1;
    pilotHeightHelper = -1;
    pilotDirHelper = -1;
}

void IndicesUpdateHelicopter::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(rotorSpeedWanted)
    SCAN(state)
    SCAN(pilotHeight)
    SCAN(pilotSpeed)
    SCAN(stopMode)
    SCAN(stopPosition)

    SCAN(pilotSpeedHelper)
    SCAN(pilotHeightHelper)
    SCAN(pilotDirHelper)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesUpdateHelicopter()
{
    using namespace Poseidon;
    return new IndicesUpdateHelicopter();
}
namespace Poseidon
{

class IndicesUpdatePositionHelicopter : public IndicesUpdatePositionVehicle
{
    typedef IndicesUpdatePositionVehicle base;

  public:
    int turret;
    int backRotorWanted;
    int mainRotorWanted;
    int cyclicForwardWanted;
    int cyclicAsideWanted;
    int rotorDiveWanted;
    int bankWanted;
    int diveWanted;
    int pilotHeading;
    int pilotDive;

    IndicesUpdatePositionHelicopter();
    NetworkMessageIndices* Clone() const override { return new IndicesUpdatePositionHelicopter; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesUpdatePositionHelicopter::IndicesUpdatePositionHelicopter()
{
    turret = -1;
    backRotorWanted = -1;
    mainRotorWanted = -1;
    cyclicForwardWanted = -1;
    cyclicAsideWanted = -1;
    rotorDiveWanted = -1;
    bankWanted = -1;
    diveWanted = -1;
    pilotHeading = -1;
    pilotDive = -1;
}

void IndicesUpdatePositionHelicopter::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);
    SCAN(turret)
    SCAN(backRotorWanted)
    SCAN(mainRotorWanted)
    SCAN(cyclicForwardWanted)
    SCAN(cyclicAsideWanted)
    SCAN(rotorDiveWanted)
    SCAN(bankWanted)
    SCAN(diveWanted)
    SCAN(pilotHeading)
    SCAN(pilotDive)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesUpdatePositionHelicopter()
{
    using namespace Poseidon;
    return new IndicesUpdatePositionHelicopter();
}
namespace Poseidon
{

NetworkMessageFormat& HelicopterAuto::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    switch (cls)
    {
        case NMCCreate:
            base::CreateFormat(cls, format);

            format.Add("rotorSpeed", NDTFloat, NCTFloat0To1, DEFVALUE(float, 0), DOC_MSG("Initial rotor speed"));
            break;
        case NMCUpdateGeneric:
            base::CreateFormat(cls, format);

            format.Add("rotorSpeedWanted", NDTFloat, NCTFloat0To1, DEFVALUE(float, 0), DOC_MSG("Wanted rotor speed"),
                       ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("state", NDTInteger, NCTSmallUnsigned, DEFVALUE(int, 0), DOC_MSG("Autopilot state"),
                       ET_NOT_EQUAL, ERR_COEF_MODE);
            format.Add("pilotHeight", NDTFloat, NCTNone, DEFVALUE(float, 0), DOC_MSG("Height, wanted by pilot"),
                       ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("pilotSpeed", NDTVector, NCTNone, DEFVALUE(Vector3, VZero), DOC_MSG("Speed, wanted by pilot"),
                       ET_ABS_DIF, 1);
            format.Add("stopMode", NDTInteger, NCTSmallUnsigned, DEFVALUE(int, 0), DOC_MSG("Landing type"),
                       ET_NOT_EQUAL, ERR_COEF_MODE);
            format.Add("stopPosition", NDTVector, NCTNone, DEFVALUE(Vector3, VZero), DOC_MSG("Landing position"),
                       ET_ABS_DIF, 0.1);

            format.Add("pilotSpeedHelper", NDTBool, NCTNone, DEFVALUE(bool, false), DOC_MSG("pilotSpeed is valid"),
                       ET_NOT_EQUAL, ERR_COEF_VALUE_MAJOR);
            format.Add("pilotHeightHelper", NDTBool, NCTNone, DEFVALUE(bool, true), DOC_MSG("pilotHeight is valid"),
                       ET_NOT_EQUAL, ERR_COEF_VALUE_MAJOR);
            format.Add("pilotDirHelper", NDTBool, NCTNone, DEFVALUE(bool, true), DOC_MSG("pilotHeading is valid"),
                       ET_NOT_EQUAL, ERR_COEF_VALUE_MAJOR);

            break;
        case NMCUpdatePosition:
            base::CreateFormat(cls, format);
            format.Add("turret", NDTObject, NCTNone, DEFVALUE_MSG(NMTUpdateTurret), DOC_MSG("Turret object"),
                       ET_ABS_DIF, 1);
            format.Add("backRotorWanted", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0),
                       DOC_MSG("Wanted back rotor control"), ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("mainRotorWanted", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0),
                       DOC_MSG("Wanted main rotor control"), ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("cyclicForwardWanted", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0),
                       DOC_MSG("Wanted forward cyclic position"), ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("cyclicAsideWanted", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0),
                       DOC_MSG("Wanted aside cyclic position"), ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("rotorDiveWanted", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0), DOC_MSG("Wanted rotor dive"),
                       ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("bankWanted", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0), DOC_MSG("Wanted bank position"),
                       ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("diveWanted", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0), DOC_MSG("Wanted dive"), ET_ABS_DIF,
                       ERR_COEF_VALUE_MAJOR);

            format.Add("pilotHeading", NDTFloat, NCTFloatAngle, DEFVALUE(float, 0), DOC_MSG("Heading, wanted by pilot"),
                       ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("pilotDive", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0), DOC_MSG("Dive, wanted by pilot"),
                       ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);

            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

HelicopterAuto* HelicopterAuto::CreateObject(NetworkMessageContext& ctx)
{
    Entity* veh = Entity::CreateObject(ctx);
    HelicopterAuto* heli = dyn_cast<HelicopterAuto>(veh);
    if (!heli)
    {
        return nullptr;
    }
    heli->TransferMsg(ctx);
    return heli;
}

TMError HelicopterAuto::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCCreate:
            if (ctx.IsSending())
            {
                TMCHECK(base::TransferMsg(ctx))
            }
            {
                PoseidonAssert(dynamic_cast<const IndicesCreateHelicopter*>(ctx.GetIndices()))
                    const IndicesCreateHelicopter* indices =
                        static_cast<const IndicesCreateHelicopter*>(ctx.GetIndices());

                ITRANSF(rotorSpeed)
            }
            break;
        case NMCUpdateGeneric:
            TMCHECK(base::TransferMsg(ctx))
            {
                PoseidonAssert(dynamic_cast<const IndicesUpdateHelicopter*>(ctx.GetIndices()))
                    const IndicesUpdateHelicopter* indices =
                        static_cast<const IndicesUpdateHelicopter*>(ctx.GetIndices());

                ITRANSF(rotorSpeedWanted)

                ITRANSF_ENUM(state)
                ITRANSF(pilotHeight)
                ITRANSF(pilotSpeed)
                ITRANSF_ENUM(stopMode)
                ITRANSF(stopPosition)
                ITRANSF(pilotSpeedHelper)
                ITRANSF(pilotHeightHelper)
                ITRANSF(pilotDirHelper)

                if (!ctx.IsSending() && ctx.GetInitialUpdate())
                {
                    _rotorSpeed = _rotorSpeedWanted;
                }
            }
            break;
        case NMCUpdatePosition:
        {
            PoseidonAssert(dynamic_cast<const IndicesUpdatePositionHelicopter*>(ctx.GetIndices()))
                const IndicesUpdatePositionHelicopter* indices =
                    static_cast<const IndicesUpdatePositionHelicopter*>(ctx.GetIndices());

            Matrix3 oldTrans = Orientation();
            TMCHECK(base::TransferMsg(ctx))
            if (ctx.IsSending() || !(GunnerUnit() && GunnerUnit()->GetPerson()->IsLocal()))
                TMCHECK(ctx.IdxTransferObject(indices->turret, _turret))
            _turret.Stabilize(this, Type()->_turret, oldTrans, Orientation());
            ITRANSF(backRotorWanted)
            ITRANSF(mainRotorWanted)
            ITRANSF(cyclicForwardWanted)
            ITRANSF(cyclicAsideWanted)
            ITRANSF(rotorDiveWanted)
            ITRANSF(bankWanted)
            ITRANSF(diveWanted)
            ITRANSF(pilotHeading)
            ITRANSF(pilotDive)
            if (!ctx.IsSending() && ctx.GetInitialUpdate())
            {
                _mainRotor = _mainRotorWanted;
            }
        }
        break;
        default:
            return base::TransferMsg(ctx);
    }
    return TMOK;
}

#define MAKE_FINITE(x)                                                     \
    if (!_finite(x))                                                       \
    {                                                                      \
        RptF("%s(%d) : Infinite value %s==%g", __FILE__, __LINE__, #x, x); \
        x = 1000;                                                          \
    }

float HelicopterAuto::CalculateError(NetworkMessageContext& ctx)
{
    float error = 0;
    switch (ctx.GetClass())
    {
        case NMCUpdateGeneric:
            error += base::CalculateError(ctx);
            {
                PoseidonAssert(dynamic_cast<const IndicesUpdateHelicopter*>(ctx.GetIndices()))
                    const IndicesUpdateHelicopter* indices =
                        static_cast<const IndicesUpdateHelicopter*>(ctx.GetIndices());

                ICALCERR_ABSDIF(float, rotorSpeedWanted, ERR_COEF_VALUE_MAJOR)
                ICALCERR_NEQ(int, state, ERR_COEF_MODE)
                ICALCERR_ABSDIF(float, pilotHeight, ERR_COEF_VALUE_MAJOR)
                ICALCERR_DIST(pilotSpeed, 1)
                ICALCERR_NEQ(int, stopMode, ERR_COEF_MODE)
                ICALCERR_DIST(stopPosition, 0.1)

                ICALCERR_NEQ(bool, pilotSpeedHelper, ERR_COEF_VALUE_MAJOR)
                ICALCERR_NEQ(bool, pilotHeightHelper, ERR_COEF_VALUE_MAJOR)
                ICALCERR_NEQ(bool, pilotDirHelper, ERR_COEF_VALUE_MAJOR)
            }
            break;
        case NMCUpdatePosition:
        {
            error += base::CalculateError(ctx);
            PoseidonAssert(dynamic_cast<const IndicesUpdatePositionHelicopter*>(ctx.GetIndices()))
                const IndicesUpdatePositionHelicopter* indices =
                    static_cast<const IndicesUpdatePositionHelicopter*>(ctx.GetIndices());

            int index = indices->turret;
            if (index >= 0)
            {
                NetworkMessageFormatBase* format = const_cast<NetworkMessageFormatBase*>(ctx.GetFormat());
                NetworkMessageFormatItem& item = format->GetItem(index);
                CHECK_ASSIGN(typeVal, item.defValue, const RefNetworkDataTyped<int>);
                int type = typeVal.GetVal();
                NetworkMessageFormatBase* subformat = ctx.GetComponent()->GetFormat((NetworkMessageType)type);
                if (subformat)
                {
                    const RefNetworkData& val = ctx.GetMessage()->values[index];
                    CHECK_ASSIGN(msgVal, val, const RefNetworkDataTyped<NetworkMessage>);
                    NetworkMessage& submsg = msgVal.GetVal();
                    NetworkMessageContext subctx(&submsg, subformat, ctx);
                    error += _turret.CalculateError(subctx);
                }
            }

            MAKE_FINITE(_backRotorWanted)
            MAKE_FINITE(_mainRotorWanted)
            MAKE_FINITE(_cyclicForwardWanted)
            MAKE_FINITE(_cyclicAsideWanted)
            MAKE_FINITE(_bankWanted)
            MAKE_FINITE(_diveWanted)
            MAKE_FINITE(_pilotHeading)
            MAKE_FINITE(_pilotDive)

            ICALCERR_ABSDIF(float, backRotorWanted, ERR_COEF_VALUE_MAJOR)
            ICALCERR_ABSDIF(float, mainRotorWanted, ERR_COEF_VALUE_MAJOR)
            ICALCERR_ABSDIF(float, cyclicForwardWanted, ERR_COEF_VALUE_MAJOR)
            ICALCERR_ABSDIF(float, cyclicAsideWanted, ERR_COEF_VALUE_MAJOR)
            ICALCERR_ABSDIF(float, rotorDiveWanted, ERR_COEF_VALUE_MAJOR)
            ICALCERR_ABSDIF(float, bankWanted, ERR_COEF_VALUE_MAJOR)
            ICALCERR_ABSDIF(float, diveWanted, ERR_COEF_VALUE_MAJOR)

            ICALCERR_ABSDIF(float, pilotHeading, ERR_COEF_VALUE_MAJOR)
            ICALCERR_ABSDIF(float, pilotDive, ERR_COEF_VALUE_MAJOR)
        }
        break;
        default:
            error += base::CalculateError(ctx);
            break;
    }
    DoAssert(_finite(error));
    return error;
}

} // namespace Poseidon
