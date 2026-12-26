#include <Poseidon/Core/Global.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/Core/Application.hpp>

#include <Poseidon/World/Entities/Vehicles/Ground/Tank.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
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
#include <cmath>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Containers/Array.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Math/MathOpt.hpp>
#include <Poseidon/Foundation/Time/Time.hpp>
#include <Poseidon/Foundation/Types/LLinks.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>

#define ARROWS 0

namespace Poseidon
{
TankWithAI::TankWithAI(VehicleType* name, Person* driver) : Tank(name, driver) {}

TankWithAI::~TankWithAI() = default;

bool Tank::FireWeapon(int weapon, TargetType* target)
{
    // (the gunner gone to load: the commander's own guns alone, and the main
    // gun when he fires it)
    if (GunnerLoading() && !_comFiring && weapon != CommanderGunSlot())
    {
        return false;
    }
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
    if (weapon == CommanderGunSlot() ? !CommanderUnit() : !IsFireEnabled())
    {
        return false;
    }

    const WeaponModeType* mode = GetWeaponMode(weapon);
    if (!mode || !mode->_ammo)
    {
        return false;
    }
    // a mortar: the round dropped down the tube now, the shot when it is down
    // (Tank::Simulate); none dropped while one is on its way
    if (Type()->_dropFireDelay > 0 && !_dropFiring)
    {
        if (_dropTime < 0)
        {
            _dropTime = 0;
            _dropWeapon = weapon;
            _dropTarget = target;
            return true; // (the round on its way: the trigger's pull answered)
        }
        return false;
    }
    // the commander's own machine gun: from his turret's
    if (weapon == CommanderGunSlot())
    {
        if (mode->_ammo->_simulation != AmmoShotBullet || CommanderGunBroken())
        {
            return false;
        }
        Matrix4Val obs = ObsGunTurretTransform();
        if (FireMGun(weapon, obs.FastTransform(Type()->_comGunPos), obs.Rotate(Type()->_comGunDir), target))
        {
            _comFireStart = Glob.uiTime; // (its barrel back, its belt pulled in)
            VehicleWithAI::FireWeapon(weapon, target);
            return true;
        }
        return false;
    }
    bool fired = false;
    switch (mode->_ammo->_simulation)
    {
        case AmmoShotMissile:
        {
            // (a launcher of its own: fired once raised, from its stations in turn)
            if (Type()->_hasLauncher)
            {
                if (std::fabs(_launcherElev - _mainTurret._xRot) > 0.05f)
                {
                    return false;
                }
                const Matrix4 launcher = LauncherTransform();
                Vector3 at = Type()->_missilePos;
                if (const int n = Type()->_missileStations.Size(); n > 0)
                {
                    const Magazine* magazine = GetMagazineSlot(weapon)._magazine;
                    const int left = magazine ? static_cast<int>(magazine->_ammo) : n;
                    at = Type()->_missileStations[((n - left) % n + n) % n];
                    LOG_INFO(AI, "{}: missile from station {} of {} (launcher {:.1f} gun {:.1f} deg, dir {:.2f} {:.2f} {:.2f})", (const char*)GetDebugName(),
                             ((n - left) % n + n) % n + 1, n, _launcherElev * 57.3f, _mainTurret._xRot * 57.3f,
                             launcher.Rotate(Type()->_missileDir).X(), launcher.Rotate(Type()->_missileDir).Y(),
                             launcher.Rotate(Type()->_missileDir).Z());
                }
                fired = FireMissile(weapon, launcher.FastTransform(at), launcher.Rotate(Type()->_missileDir),
                                    launcher.Rotate(Vector3(0, 1, 20)), target);
                break;
            }
            Matrix4Val shootTrans = GunTurretTransform();
            fired = FireMissile(weapon, shootTrans.FastTransform(Type()->_missilePos),
                                shootTrans.Rotate(Type()->_missileDir), shootTrans.Rotate(Vector3(0, 1, 20)), target);
        }
        break;
        case AmmoShotShell:
        case AmmoShotSmoke: // (a mortar's smoke and illuminating rounds)
        case AmmoShotIlluminating:
        {
            Matrix4Val shootTrans = GunTurretTransform();
            Vector3Val pos = shootTrans.FastTransform(Type()->_mainTurret._pos);
            Vector3 dir = shootTrans.Rotate(Type()->_mainTurret._dir);
            // (its gun's last round, its last fight: the M1's racks)
            _lastMainShot = _lastCombat = Glob.time.toFloat();
            // (its mantle struck: the gun no longer where the sight thinks it is,
            // each round a little off besides)
            if (_mantleHit)
            {
                dir = (dir + shootTrans.DirectionUp() * (_mantleError + (GRandGen.RandomValue() - 0.5f) * 0.003f) +
                       shootTrans.DirectionAside() * ((GRandGen.RandomValue() - 0.5f) * 0.003f))
                          .Normalized();
            }
            // (the M1A2's lead in the gun: put on in FireShell, after its laying)
            fired = FireShell(weapon, pos, dir, target);

            // add impulse (not to a static gun, the AGS-17 on its tripod: a 2 m/s
            // jolt a shot throws a light gun about, smashing it against the ground)
            if (Type()->GetMaxSpeed() > 2)
            {
                Vector3 force = DirectionModelToWorld(-dir * GetMass() * 2);
                Vector3 forcePos = DirectionModelToWorld(pos - _shape->CenterOfMass());
                AddImpulseNetAware(force, forcePos.CrossProduct(force));
            }
        }
        break;
        case AmmoShotBullet:
        {
            Matrix4Val shootTrans = GunTurretTransform();
            Vector3 pos;
            Vector3 dir;
            if (GetMagazineSlot(weapon)._weapon->_shotFromTurret)
            {
                pos = shootTrans.FastTransform(Type()->_mainTurret._pos);
                dir = shootTrans.Rotate(Type()->_mainTurret._dir);
            }
            else
            {
                pos = shootTrans.FastTransform(Type()->_gunPos);
                dir = shootTrans.Rotate(Type()->_gunDir);
            }

            fired = FireMGun(weapon, pos, dir, target);
        }
        break;
        case AmmoNone:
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

namespace
{
// A big gun's blast raising dust off the ground under and round its muzzle: a
// ring of the ground's own dust thrown out from beneath it (forward most), as
// much as the gun's calibre (its shell's hit: a tank gun's 1, a 155 mm's half
// again) and the muzzle's nearness to the ground (a metre or less: all of it;
// four metres up: none)
void MuzzleBlastDust(Vector3Par muzzle, Vector3Par bore, float calibre)
{
    if (!GLandscape || !GLOB_SCENE)
    {
        return;
    }
    const float ground = GLandscape->SurfaceYAboveWater(muzzle.X(), muzzle.Z());
    const float height = muzzle.Y() - ground;
    const float strength = calibre * std::clamp(1.0f - (height - 1.0f) / 3.0f, 0.0f, 1.0f);
    if (strength < 0.05f)
    {
        return;
    }
    static CloudletSource* dust = nullptr;
    if (!dust)
    {
        dust = new CloudletSource(GLOB_SCENE->Preloaded(CloudletBasic)); // (never freed, as the other effects')
        dust->ResetTemperatureTable();
        dust->SetTimes(3.0f, 1.0f);
        dust->SetFades(0.3f, 0.05f, 2.5f);
        dust->SetClimbRate(-0.6f, -0.5f, 1.2f);
    }
    Vector3 flat(bore.X(), 0, bore.Z());
    flat = flat.SquareSize() > 1e-4f ? flat.Normalized() : VForward;
    const Vector3 below(muzzle.X(), ground + 0.4f, muzzle.Z());
    const Color color = GroundDustColor(below);
    const int n = static_cast<int>(6 + 10 * strength);
    for (int i = 0; i < n; i++)
    {
        const float a = 2 * H_PI * (i + GRandGen.RandomValue() * 0.5f) / n;
        Vector3 out(std::cos(a), 0, std::sin(a));
        if (out.DotProduct(flat) < -0.35f)
        {
            continue; // (none thrown back under the gun)
        }
        // (the blast's thrown forward and to the sides more than back)
        const float ahead = std::max(0.0f, out.DotProduct(flat));
        const float push = (3.0f + 5.0f * GRandGen.RandomValue()) * (0.6f + 0.8f * ahead) * strength;
        dust->SetColor(color);
        dust->SetAlpha(std::min(0.75f, 0.4f + 0.35f * strength));
        dust->SetSize((2.4f + 2.0f * GRandGen.RandomValue()) * (0.6f + 0.6f * strength));
        Cloudlet* puff = dust->Drop(below + out * (0.5f + 1.0f * ahead), out * push + VUp * (0.3f + 0.6f * GRandGen.RandomValue()));
        puff->SetSideSpeed(0, 0, 1.2f, 1.2f);
        GLOB_WORLD->AddCloudlet(puff);
    }
}
} // namespace

void Tank::FireWeaponEffects(int weapon, const Magazine* magazine, EntityAI* target)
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

    if (EnableVisualEffects(SimulateVisibleNear) && weapon != CommanderGunSlot())
    {
        switch (mode->_ammo->_simulation)
        {
            case AmmoShotMissile:
            case AmmoNone:
                break;
            case AmmoShotShell:
            {
                // a tank gun's; a weapon's own (CfgWeapons gunCloudsTime,
                // gunFireTime, gunFireDust, gunCloudsSpeed: a grenade launcher's light gun,
                // the AGS-17, a puff of smoke and next to no flash)
                float cloudsTime = 1.5f, fireTime = 0.1f, dustTime = 1;
                float muzzleDust = 1;
                _gunCloudsSpeed = 5;
                if (const ParamEntry* cls =
                        slot._weapon ? static_cast<const ParamEntry*>(slot._weapon->_parClass) : nullptr)
                {
                    if (const ParamEntry* e = cls->FindEntry("gunCloudsTime"))
                    {
                        cloudsTime = *e;
                    }
                    if (const ParamEntry* e = cls->FindEntry("gunFireTime"))
                    {
                        fireTime = *e;
                    }
                    if (const ParamEntry* e = cls->FindEntry("gunCloudsSpeed"))
                    {
                        _gunCloudsSpeed = *e;
                    }
                    if (const ParamEntry* e = cls->FindEntry("gunFireDust"))
                    {
                        dustTime = *e;
                    }
                    if (const ParamEntry* e = cls->FindEntry("muzzleDust"))
                    {
                        muzzleDust = *e; // (a gun's blast dust: a tank gun's 1, a howitzer's more)
                    }
                }
                _barrelRecoilStart = Glob.uiTime; // (a howitzer's barrel: barrelRecoilSelection)
                StartMuzzleVents(weapon); // (a howitzer's muzzle brake: config muzzleVents)
                _gunClouds.Start(cloudsTime);
                if (fireTime > 0)
                {
                    _gunFire.Start(fireTime, 1, false);
                }
                // (the blast's dust off the ground round the muzzle, a big gun's by its
                // calibre; a grenade launcher's light gun, gunFireDust 0, none)
                if (dustTime > 0)
                {
                    const Matrix4 gun = GunTurretTransform();
                    MuzzleBlastDust(PositionModelToWorld(gun.FastTransform(Type()->_mainTurret._pos)),
                                    DirectionModelToWorld(gun.Rotate(Type()->_mainTurret._dir)),
                                    muzzleDust);
                }
            }
            break;
            case AmmoShotBullet:
            {
                StartMuzzleVents(weapon);
                if (GetMagazineSlot(weapon)._weapon->_shotFromTurret)
                {
                    _gunClouds.Start(0.1f);
                }
                else
                {
                    _mGunClouds.Start(0.1f);
                    _mGunFire.Start(0.1f, 0.4f, true);
                    _mGunFireFrames = 1;
                    _mGunFireTime = Glob.uiTime;
                    _barrelRecoilStart = Glob.uiTime;
                    int newPhase;
                    while ((newPhase = toIntFloor(GRandGen.RandomValue() * 3)) == _mGunFirePhase)
                    {
                        ;
                    }
                    _mGunFirePhase = newPhase;
                }
            }
            break;
        }
    }

    base::FireWeaponEffects(weapon, magazine, target);
}

float Tank::HighAngleElevation(int weapon, float range, float dy) const
{
    if (weapon < 0 || weapon >= NMagazineSlots())
    {
        return -1;
    }
    const Magazine* magazine = GetMagazineSlot(weapon)._magazine;
    if (!magazine || !magazine->_type || magazine->_type->_initSpeed <= 0)
    {
        return -1;
    }
    const float full = magazine->_type->_initSpeed;
    float k = -0.0005f;
    if (const ParamEntry* friction = magazine->_type->_parClass->FindEntry("bulletAirFriction"))
    {
        k = *friction;
    }
    // (how far a round fired at `e` lands at the target's height: flown in steps
    // as ShotShell flies, its drag k v^2)
    float flight = 0; // (the last one flown's time, s)
    auto reach = [&](float v0, float e)
    {
        float x = 0, y = 0, vx = v0 * std::cos(e), vy = v0 * std::sin(e);
        const float dt = 0.05f;
        for (int i = 0; i < 4000; i++)
        {
            const float v = std::sqrt(vx * vx + vy * vy);
            const float ax = vx * v * k, ay = vy * v * k - G_CONST;
            const float nx = x + vx * dt, ny = y + vy * dt;
            vx += ax * dt;
            vy += ay * dt;
            flight = (i + 1) * dt;
            if (vy < 0 && ny <= dy)
            {
                const float f = (y - dy) / std::max(y - ny, 1e-4f);
                return x + (nx - x) * f;
            }
            x = nx;
            y = ny;
        }
        return x;
    };
    // the least charge reaching it; on the high-angle branch, where the reach
    // falls as the tube rises above its most
    const int n = std::max(Type()->_charges.Size(), 1);
    // (a howitzer's on the low-angle branch, where the reach grows as the tube
    // rises to 45 degrees)
    if (!Type()->_highAngle)
    {
        for (int c = 0; c < n; c++)
        {
            const float v0 = full * (Type()->_charges.Size() > 0 ? Type()->_charges[c] : 1.0f);
            float lo = -0.1f, hi = 0.25f * H_PI;
            if (reach(v0, hi) < range)
            {
                continue;
            }
            if (weapon == SelectedWeapon())
            {
                _charge = c;
                _chargeSpeed = v0;
            }
            if (reach(v0, lo) > range)
            {
                _flightTime = weapon == SelectedWeapon() ? flight : _flightTime;
                return lo;
            }
            for (int i = 0; i < 24; i++)
            {
                const float mid = 0.5f * (lo + hi);
                (reach(v0, mid) < range ? lo : hi) = mid;
            }
            reach(v0, 0.5f * (lo + hi));
            _flightTime = weapon == SelectedWeapon() ? flight : _flightTime;
            return 0.5f * (lo + hi);
        }
        return -1;
    }
    for (int c = 0; c < n; c++)
    {
        const float v0 = full * (Type()->_charges.Size() > 0 ? Type()->_charges[c] : 1.0f);
        float lo = 0.25f * H_PI, hi = 0.49f * H_PI;
        if (reach(v0, lo) < range)
        {
            continue;
        }
        if (weapon == SelectedWeapon())
        {
            _charge = c;
            _chargeSpeed = v0;
        }
        if (reach(v0, hi) > range)
        {
            _flightTime = weapon == SelectedWeapon() ? flight : _flightTime;
            return hi;
        }
        for (int i = 0; i < 24; i++)
        {
            const float mid = 0.5f * (lo + hi);
            (reach(v0, mid) > range ? lo : hi) = mid;
        }
        reach(v0, 0.5f * (lo + hi));
        _flightTime = weapon == SelectedWeapon() ? flight : _flightTime;
        return 0.5f * (lo + hi);
    }
    return -1;
}

float Tank::ShellInitSpeed(int weapon, float speed) const
{
    return LaidByRange() && Type()->_charges.Size() > 0 && _chargeSpeed > 0 ? _chargeSpeed : speed;
}

bool Tank::AimWeapon(int weapon, Vector3Par directionIn)
{
    // (tests: the player's aim tilted up this many degrees, clear of the ground)
    Vector3 direction = directionIn;
    if (const char* up = std::getenv("GPDBG_SIGHTUP"); up && Gunner() && Gunner()->QIsManual())
    {
        direction = (directionIn.Normalized() + VUp * std::tan(std::atof(up) / 57.29578f)).Normalized();
    }
    if (weapon < 0)
    {
        if (NMagazineSlots() <= 0)
        {
            return false;
        }
        weapon = 0;
    }
    SelectWeapon(weapon);
    // the player's guided missile in flight (wire- or radio-command):
    // SACLOS, kept on the line of his sight at its own range; MCLOS (the
    // Malyutka), the turret held where it fired and his aim steering it
    Missile* guided = Gunner() && Gunner()->QIsManual() ? dyn_cast<Missile, Vehicle>(_lastShot) : nullptr;
    if (guided && !guided->Type()->manualControl)
    {
        guided = nullptr;
    }
    const bool mclos = guided && guided->Type()->mclos;
    // move turret/gun accordingly to direction
    Vector3 relDir(VMultiply, DirWorldToModel(), direction);
    // (a mortar's player gunner, a howitzer's at its panoramic sight: turned where he looks, the tube laid by the
    // range set on its sight, as on level ground)
    if (LaidByRange() && Gunner() && Gunner()->QIsManual())
    {
        const float range = _fcRange > 0 ? _fcRange : 500.0f;
        const float e = HighAngleElevation(weapon, range, 0);
        const float sizeXZ = relDir.SizeXZ();
        if (e > -0.5f && sizeXZ > 1e-4f)
        {
            relDir = Vector3(relDir.X() / sizeXZ * std::cos(e), std::sin(e), relDir.Z() / sizeXZ * std::cos(e));
        }
    }
    if (!mclos)
    {
        _mainTurret.Aim(Type()->_mainTurret, relDir);
    }

    // (the line the missile is kept on: MissileSight)
    if (Gunner() && Gunner()->QIsManual() && direction.SquareSize() > 1e-6f)
    {
        _guideSight = direction.Normalized();
    }

    return true;
}

bool Tank::MissileSight(Vector3& from, Vector3& dir) const
{
    if (!Gunner() || !Gunner()->QIsManual() || _guideSight.SquareSize() < 0.5f)
    {
        return false;
    }
    from = PositionModelToWorld(GunTurretTransform().FastTransform(Type()->_missilePos));
    dir = _guideSight;
    // (a missile crosshair off the sight's centre, the Bradley's TOW: flown
    // along the line through it, missileSightOffset[] in mils right and down)
    if ((Type()->MissileSightX() != 0 || Type()->MissileSightY() != 0) && GScene && GScene->GetCamera())
    {
        const Camera& cam = *GScene->GetCamera();
        const float k = 6.2831853f / 6400;
        dir = (dir + cam.DirectionAside() * std::tan(Type()->MissileSightX() * k) -
               cam.DirectionUp() * std::tan(Type()->MissileSightY() * k)).Normalized();
    }
    return true;
}

bool Tank::CalculateAimObserver(Vector3& dir, Target* target)
{
    Vector3 weaponPos = Type()->_comTurret._pos;
    Vector3 tgtPos = target->LandAimingPosition();
    // predict his and my movement

    weaponPos = ObsGunTurretTransform().FastTransform(Type()->_mainTurret._pos);

    const float minPredTime = 0.25f;
    Vector3 myPos = PositionModelToWorld(weaponPos);
    myPos += Speed() * minPredTime;
    dir = tgtPos - myPos;
    return true;
}

bool Tank::CalculateAimWeapon(int weapon, Vector3& dir, Target* target)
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
    const Magazine* magazine = GetMagazineSlot(weapon)._magazine;
    const MagazineType* aInfo = magazine ? magazine->_type : nullptr;
    const WeaponModeType* mode = GetWeaponMode(weapon);
    const AmmoType* ammo = mode ? mode->_ammo : nullptr;
    Vector3 weaponPos = Type()->_mainTurret._pos;
    Vector3 tgtPos = target->LandAimingPosition();
    // predict his and my movement
    float dist2 = tgtPos.Distance2(Position());
    float time2 = 0;
    if (aInfo)
    {
        time2 = dist2 * Square(aInfo->_invInitSpeed * 1.2f);
    }
    if (ammo)
    {
        switch (ammo->_simulation)
        {
            case AmmoShotBullet:
                weaponPos = GunTurretTransform().FastTransform(Type()->_gunPos);
                break;
            case AmmoShotMissile:
                weaponPos = GunTurretTransform().FastTransform(Type()->_missilePos);
                time2 = 0;
                break;
            default:
                if (target->idExact && target->idExact->GetShape())
                {
                    if (target->idExact->GetShape()->GeometrySphere() < 1.5f)
                    {
                        // we do not expect direct hit on small target: hit ground instead
                        tgtPos[1] = GLOB_LAND->SurfaceY(tgtPos[0], tgtPos[2]);
                    }
                }
                weaponPos = GunTurretTransform().FastTransform(Type()->_mainTurret._pos);
                break;
        }
    }
    float time = sqrt(time2);
    const float minPredTime = 0.25f;
    float predTime = floatMax(time + 0.1f, minPredTime);
    Vector3 myPos = PositionModelToWorld(weaponPos);
    // tgtPos+=target->ObjectSpeed()*predTime;
    myPos += Speed() * minPredTime;
    float fall = 0.5f * G_CONST * time2;
    // calculate balistics
    tgtPos[1] += fall; // consider balistics
    if (aInfo)
    {
        Vector3 speedEst = target->speed;
        const float maxSpeedEst = aInfo->_maxLeadSpeed;
        if (speedEst.SquareSize() > Square(maxSpeedEst))
        {
            speedEst = speedEst.Normalized() * maxSpeedEst;
        }
        tgtPos += speedEst * predTime;
    }
    // an AI gunner with his sight destroyed: aimed off, a different way every
    // few seconds (lining up as best he can through what is left)
    if (OpticsSight() < 1 && !(Gunner() && Gunner()->QIsManual()))
    {
        const int period = toIntFloor(Glob.time.toFloat() / EffectTuning::BlindAimPeriod);
        uint32_t seed = static_cast<uint32_t>(period) * 2654435761u ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this));
        auto next = [&seed]()
        {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float>(seed >> 8) / static_cast<float>(1 << 24) * 2 - 1;
        };
        const float range =
            tgtPos.Distance(myPos) * (BackupSight(_gunner) ? EffectTuning::BackupAimError : EffectTuning::BlindAimError);
        tgtPos += Vector3(next() * range, next() * range * 0.5f, next() * range);
    }
    dir = tgtPos - myPos;
    // a mortar: lobbed high at it (the fall the flat aim allowed for taken back)
    if (LaidByRange())
    {
        dir[1] -= fall;
        const float sizeXZ = dir.SizeXZ();
        const float e = HighAngleElevation(weapon, sizeXZ, dir.Y());
        if (e <= -0.5f || sizeXZ < 1)
        {
            return false;
        }
        dir = Vector3(dir.X() / sizeXZ * std::cos(e), std::sin(e), dir.Z() / sizeXZ * std::cos(e));
    }
    return true;
}

bool Tank::AimWeapon(int weapon, Target* target)
{
    Vector3 dir;
    if (!CalculateAimWeapon(weapon, dir, target))
    {
        return false;
    }
    return AimWeapon(weapon, dir);
}

bool Tank::CitvPrimary() const
{
    return Type()->_hasCitv && !CitvBroken() && IsCommanderHidden() && !CommanderGunFromInside();
}

bool Tank::CommanderInGunnerSight() const
{
    const int mode = Type()->_commanderOverride;
    if (mode < 2 || !_commander || !IsCommanderHidden() || CommanderOutAtGun() || CommanderGunFromInside() ||
        _sightHit[0] >= 1 || Type()->_gunnerOpticsPos < 0)
    {
        return false; // (not with the gunner's own sight shot away: the GAS is his alone)
    }
    return mode == 3 ? IsManualFire() : Type()->_hasCitv && CitvBroken();
}

bool Tank::CommanderBlind() const
{
    return Type()->_commanderOverride == 2 && Type()->_hasCitv && CitvBroken() && _sightHit[0] >= 1 &&
           IsCommanderHidden() && !CommanderOutAtGun();
}

bool Tank::CitvSymbology(float& gunYaw, float& citvYaw, int& mode) const
{
    if (!CitvPrimary())
    {
        return false;
    }
    // (both in the hull's frame, its front +z, its right +x)
    const Vector3 gun = TurretTransform().Rotate(Type()->_mainTurret._dir);
    const Vector3 citv = CitvTransform().Rotate(Type()->_citvTurret._dir);
    gunYaw = std::atan2(gun.X(), gun.Z());
    citvYaw = std::atan2(citv.X(), citv.Z());
    float off = gunYaw - citvYaw;
    while (off > H_PI)
    {
        off -= 2 * H_PI;
    }
    while (off < -H_PI)
    {
        off += 2 * H_PI;
    }
    mode = !_comLay ? 0 : (std::fabs(off) < 0.015f ? 2 : 1);
    return true;
}

Vector3 Tank::GetCitvDirection() const
{
    if (!Type()->_hasCitv)
    {
        return GetEyeDirection();
    }
    return Transform().Rotate(CitvTransform().Rotate(Type()->_citvTurret._dir));
}

bool Tank::PipSightWorks() const
{
    // (the M1A2's: the CITV's picture, else the gunner's sight's)
    return !Type()->_hasCitv || !CitvBroken() || _sightHit[0] < 1;
}

bool Tank::GetOpticsCamera(Matrix4& transf, CameraType camType) const
{
    // (the gunner gone to load: his eyes at the loader's station)
    AIUnit* unit = GWorld->FocusOn();
    if (unit && unit->GetPerson() == _gunner && GunnerLoading())
    {
        for (const auto& c : Type()->_components)
        {
            if (c.kind == TankType::ComponentKind::CrewLoader)
            {
                const Matrix4 turret = TurretTransform();
                const Vector3 at((c.min.X() + c.max.X()) * 0.5f, c.max.Y() - 0.15f, (c.min.Z() + c.max.Z()) * 0.5f);
                transf.SetPosition(turret.FastTransform(at));
                transf.SetDirectionAndUp(turret.Rotate(VForward), turret.Rotate(VUp));
                return true;
            }
        }
    }
    return base::GetOpticsCamera(transf, camType);
}

LODShapeWithShadow* Tank::GetOpticsModel(Person* person)
{
    // (loading: no sight; the M1A1's commander turned in: the gunner's)
    if (person && person == _gunner && GunnerLoading())
    {
        return nullptr; // (loading: no sight)
    }
    // (through the GAS: a clear eyepiece, its own reticle drawn over it)
    if (person && person == _gunner && BackupSight(person) == 2)
    {
        // (never freed: a static shape would outlive the renderer at exit)
        static auto& clear = *new Ref<LODShapeWithShadow>(Shapes.New(::GetShapeName("optika_empty"), true, false));
        return clear;
    }
    if (person && person == _commander && CommanderInGunnerSight())
    {
        return Type()->_gunnerOpticsModel;
    }
    return base::GetOpticsModel(person);
}

bool Tank::CommanderOpticsCamera(Matrix4& transf) const
{
    // (the commander through the gunner's sight (the M1A1's extension of it,
    // manual fire on; the M1A2's, its CITV down): the gunner's sight's picture)
    if (CommanderInGunnerSight())
    {
        Shape* memory = _shape->MemoryLevel();
        const int index = Type()->_gunnerOpticsPos;
        transf.SetPosition(memory->Pos(memory->NamedSel(index)[0]));
        transf.SetOrientation(Matrix3(MRotationY, _gunner ? OpticsRestYaw(_gunner) : 0.0f));
        AnimateMatrix(transf, _shape->FindMemoryLevel(), index);
        return true;
    }
    // (turned in: the CITV's picture, from its head, where it looks)
    Shape* memory = _shape->MemoryLevel();
    const int index = memory ? memory->FindNamedSel("citv") : -1;
    if (!CitvPrimary() || index < 0)
    {
        return false;
    }
    const int level = GetShape()->FindMemoryLevel();
    const NamedSelection& sel = memory->NamedSel(index);
    if (sel.Size() <= 0)
    {
        return false;
    }
    const Matrix4 citv = CitvTransform();
    // (its window, a little up and ahead of the head's middle, out of its own box
    // and over the turret roof's stowage)
    const Vector3 dir = citv.Rotate(Type()->_citvTurret._dir);
    transf.SetPosition(AnimatePoint(level, sel[0]) + dir * 0.35f + VUp * 0.3f);
    transf.SetDirectionAndUp(dir, citv.Rotate(VUp));
    return true;
}

float Tank::ReactiveArmour(Vector3Par worldPos, Vector3Par travel, const AmmoType* ammo)
{
    const TankType* type = Type();
    // (its blocks the user's, each by itself: Tank::ComponentHit)
    if (!type->_era.empty())
    {
        return 1;
    }
    if (!ammo || type->_eraFactor >= 1 || travel.SquareSize() < 1)
    {
        return 1;
    }
    // (a shaped charge: a missile's or a rocket's, a HEAT shell's (config
    // shapedCharge); a tandem one's first charge sets the blocks off (config tandem))
    const ParamEntry& par = ammo->GetParamEntry();
    std::string name = static_cast<const char*>(ammo->GetName());
    for (char& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    bool shaped = ammo->_simulation == AmmoShotMissile || name.find("heat") != std::string::npos;
    if (const ParamEntry* entry = par.FindEntry("shapedCharge"))
    {
        shaped = static_cast<int>(*entry) != 0;
    }
    if (!shaped || (par.FindEntry("tandem") && static_cast<int>(par >> "tandem") != 0))
    {
        return 1;
    }
    // where it struck and from where, in the hull's frame and the turret's
    const Vector3 at = PositionWorldToModel(worldPos);
    const Vector3 dir = DirectionWorldToModel(travel).Normalized();
    const Vector3 lo = GetShape()->Min(), hi = GetShape()->Max();
    const bool onTurret = at.Y() > lo.Y() + (hi.Y() - lo.Y()) * 0.62f;
    int zone = -1;
    if (onTurret)
    {
        // (the turret's front: a round coming at it from within 60 degrees of its
        // nose, on its left or right half)
        const Matrix3 turret = TurretTransform().Orientation();
        const Vector3 tdir = turret.InverseRotation() * dir;
        const Vector3 tat = turret.InverseRotation() * (at - Type()->_mainTurret._yAxis);
        if (-tdir.Z() > 0.5f)
        {
            zone = tat.X() < 0 ? 0 : 1;
        }
    }
    else if (-dir.Z() > 0.6f && at.Z() > lo.Z() + (hi.Z() - lo.Z()) * 0.6f)
    {
        zone = 2; // (the glacis)
    }
    else if (std::fabs(dir.X()) > 0.6f && at.Z() > lo.Z() + (hi.Z() - lo.Z()) * 0.35f)
    {
        zone = dir.X() > 0 ? 3 : 4; // (the skirt it came at: from the left, the left one)
    }
    if (zone < 0 || type->_eraBlocks[zone] <= 0)
    {
        return 1;
    }
    // (on a block still there: the gaps between, the blocks already gone)
    const float left = 1.0f - static_cast<float>(_eraUsed[zone]) / type->_eraBlocks[zone];
    if (GRandGen.RandomValue() > type->_eraCoverage * left)
    {
        return 1;
    }
    _eraUsed[zone]++;
    if (std::getenv("GPDBG_ERA"))
    {
        LOG_INFO(AI, "GPDBG era zone {} block {} of {}: {} kept {:.2f}", zone, _eraUsed[zone], type->_eraBlocks[zone],
                 static_cast<const char*>(ammo->GetName()), type->_eraFactor);
    }
    return type->_eraFactor;
}

void Tank::HitParts(Vector3Par worldPos, Vector3Par dir, float hit)
{
    const TankType* type = Type();
    // (near a point: measured to the round's path through where it struck)
    auto near = [&](Vector3Par modelPos, float radius)
    {
        const Vector3 rel = PositionModelToWorld(modelPos) - worldPos;
        float along = rel * dir;
        saturate(along, -EffectTuning::SightHitDepth, EffectTuning::SightHitDepth);
        return (rel - dir * along).SquareSize() <= Square(radius);
    };
    const Matrix4 obs = ObsGunTurretTransform();
    if (CommanderGunSlot() >= 0 && near(obs.FastTransform(type->_comGunPos), EffectTuning::CommanderGunHitRadius))
    {
        _comGunHit = floatMin(_comGunHit + hit / EffectTuning::CommanderGunArmor, 1.0f);
    }
    if (type->_irCommander && near(obs.FastTransform(type->_irCommanderPos), EffectTuning::IRLightHitRadius))
    {
        _irHit[0] = floatMin(_irHit[0] + hit / EffectTuning::IRLightArmor, 1.0f);
    }
    if (type->_irGunner && near(TurretTransform().FastTransform(type->_irGunnerPos), EffectTuning::IRLightHitRadius))
    {
        _irHit[1] = floatMin(_irHit[1] + hit / EffectTuning::IRLightArmor, 1.0f);
    }
}

bool Tank::AimObserver(Vector3Val dir)
{
    // (the CITV, on the main turret, when he looks through it)
    if (CitvPrimary())
    {
        Matrix3 invTurretOrient = TurretTransform().Orientation().InverseRotation();
        _citvTurret.Aim(Type()->_citvTurret, invTurretOrient * (DirWorldToModel() * dir));
        return true;
    }
    // move turret/gun accordingly to direction
    if (Type()->_comTurretOnMainTurret)
    {
        Matrix3 invTurretOrient = TurretTransform().Orientation().InverseRotation();
        Vector3 relDir = invTurretOrient * (DirWorldToModel() * dir);
        // calculate current gun direction
        // compensate for neutral gun position

        _comTurret.Aim(Type()->_comTurret, relDir);
        return true;
    }
    else
    {
        Vector3 relDir = DirWorldToModel() * dir;
        // calculate current gun direction
        // compensate for neutral gun position
        _comTurret.Aim(Type()->_comTurret, relDir);
        return true;
    }
}

Vector3 Tank::GetEyeDirection() const
{
    if (!Type()->HasCommander())
    {
        return GetWeaponDirection(0);
    }
    if (CitvPrimary())
    {
        return GetCitvDirection();
    }
    // (along the gun as it rests pitched: a gun modelled pointing a little down
    // no longer creeps up, the cursor following it, the M60A1's M85)
    return Transform().Rotate(ObsGunTurretTransform().Rotate(ComRestDirection()));
}

int Tank::CommanderGunSlot() const
{
    const RStringB& name = Type()->_commanderWeapon;
    if (name.GetLength() == 0)
    {
        return -1;
    }
    // (its slot in the mode he has chosen: the M85's high or low rate)
    int first = -1;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = GetMagazineSlot(i);
        if (slot._weapon && stricmp(slot._weapon->GetName(), name) == 0)
        {
            if (slot._mode == _comGunMode)
            {
                return i;
            }
            first = first < 0 ? i : first;
        }
    }
    return first;
}

bool Tank::CommandersWeapon(int weapon) const
{
    // (any of its modes: not the gunner's to select)
    const RStringB& name = Type()->_commanderWeapon;
    if (weapon < 0 || weapon >= NMagazineSlots() || name.GetLength() == 0)
    {
        return false;
    }
    const WeaponType* w = GetMagazineSlot(weapon)._weapon;
    return w && stricmp(w->GetName(), name) == 0;
}

// the commander at his gun, the weapons key: its next rate (the M85's high
// and low rates, its modes)
void Tank::ToggleCommanderGunRate()
{
    const RStringB& name = Type()->_commanderWeapon;
    int modes = 0;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = GetMagazineSlot(i);
        if (slot._weapon && stricmp(slot._weapon->GetName(), name) == 0)
        {
            modes = std::max(modes, slot._mode + 1);
        }
    }
    if (modes < 2)
    {
        return;
    }
    _comGunMode = (_comGunMode + 1) % modes;
    const int slot = CommanderGunSlot();
    if (const WeaponModeType* mode = slot >= 0 ? GetWeaponMode(slot) : nullptr)
    {
        GlobalShowMessage(2000, "%s", (const char*)mode->GetDisplayName());
    }
}

bool Tank::CommanderMansGun() const
{
    return _comGunTarget != nullptr;
}

// The AI commander and his machine gun: out at it only for a known enemy
// helicopter in reach (EffectTuning::ComGun*), the cupola laid on it with
// lead, bursts once it is on.
void Tank::CommanderGunThink(AIUnit* unit, float deltaT)
{
    using namespace EffectTuning;
    const int slot = CommanderGunSlot();
    if (slot < 0 || !unit || !unit->GetGroup() || !unit->GetGroup()->GetCenter() || unit->GetPerson()->QIsManual() ||
        _isDead || Squad::StockSenses()) // (none in a stock mission; the owner 12-05)
    {
        _comGunTarget = nullptr;
        return;
    }
    const float now = Glob.time.toFloat();
    if (now >= _comGunThink)
    {
        _comGunThink = now + 1;
        static const EntityType* heli = VehicleTypes.New("Air"); // (helicopters and planes)
        static const EntityType* chute = VehicleTypes.New("ParachuteBase");
        AICenter* center = unit->GetGroup()->GetCenter();
        const TargetList& targets = unit->GetGroup()->GetTargetList();
        EntityAI* best = nullptr;
        float bestD2 = Square(ComGunRange);
        for (int i = 0; i < targets.Size(); i++)
        {
            const Target* t = targets[i];
            EntityAI* who = t && t->idExact ? t->idExact.GetLink() : nullptr;
            if (!who || t->destroyed || who->IsDammageDestroyed() || !t->IsKnown() || !center->IsEnemy(t->side) ||
                Glob.time - t->lastSeen > ComGunSeen || !heli || !who->GetType()->IsKindOf(heli) ||
                (chute && who->GetType()->IsKindOf(chute)))
            {
                continue;
            }
            const Vector3 at = who->Position();
            if (at.Y() < GLandscape->SurfaceYAboveWater(at.X(), at.Z()) + 5)
            {
                continue; // landed
            }
            const float d2 = at.Distance2(Position());
            if (d2 < bestD2)
            {
                bestD2 = d2;
                best = who;
            }
        }
        if (best)
        {
            if (_comGunTarget != best)
            {
                LOG_INFO(AI, "{}: the commander takes the NSV to {} at {:.0f} m", (const char*)GetDebugName(),
                         (const char*)best->GetDebugName(), std::sqrt(bestD2));
            }
            _comGunTarget = best;
            _comGunUntil = now + ComGunStay;
        }
        else if (now > _comGunUntil)
        {
            _comGunTarget = nullptr;
        }
    }
    EntityAI* target = _comGunTarget;
    if (!target || target->IsDammageDestroyed())
    {
        return;
    }
    const Magazine* magazine = GetMagazineSlot(slot)._magazine;
    Matrix4Val obs = ObsGunTurretTransform();
    const Vector3 muzzle = PositionModelToWorld(obs.FastTransform(Type()->_comGunPos));
    const float speed = magazine && magazine->_type ? std::max(magazine->_type->_initSpeed, 300.0f) : 850.0f;
    const Vector3 at = target->AimingPosition();
    const float dist = at.Distance(muzzle);
    const float time = dist / speed;
    // (a man behind an open-sighted machine gun: his lead judged by eye, off
    // by a good part of it, the range guessed; his aim wandering, the more
    // the farther and the faster the target crosses; changing every burst or
    // so, the same through one)
    const int period = toIntFloor(now / 1.2f);
    uint32_t seed = static_cast<uint32_t>(period) * 2654435761u ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this) >> 4);
    auto next = [&seed]()
    {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / static_cast<float>(1 << 24) * 2 - 1;
    };
    const float leadJudged = 1.0f + 0.45f * next();
    const float rangeJudged = 1.0f + 0.25f * next();
    Vector3 lead = at + target->Speed() * (time * leadJudged);
    lead[1] += 0.5f * G_CONST * time * time * rangeJudged * rangeJudged;
    const float wander = dist * (0.006f + 0.004f * target->Speed().Size() / 50.0f);
    lead += Vector3(next() * wander, next() * wander * 0.7f, next() * wander);
    const Vector3 dir = (lead - muzzle).Normalized();
    AimObserver(dir);
    if (IsCommanderHidden() || !magazine || magazine->_ammo <= 0)
    {
        return;
    }
    const Vector3 gunDir = DirectionModelToWorld(obs.Rotate(Type()->_comGunDir));
    if (gunDir.DotProduct(dir) < 0.996f)
    {
        return;
    }
    if (now >= _comNextBurst)
    {
        _comBurstUntil = now + 0.6f + GRandGen.RandomValue() * 0.8f;
        _comNextBurst = _comBurstUntil + 0.8f + GRandGen.RandomValue() * 1.2f;
    }
    if (now < _comBurstUntil)
    {
        FireWeapon(slot, target);
    }
}

// The infrared searchlights: on at night, the headlights off, the crew in;
// seen only through night vision (the viewer's).
void Tank::SimulateIRLights()
{
    using namespace EffectTuning;
    const TankType* type = Type();
    if (!type->_irCommander && !type->_irGunner)
    {
        return;
    }
    if (_irLights.Size() == 0)
    {
        LODShapeWithShadow* shape = GLOB_SCENE->Preloaded(CobraLight);
        for (int i = 0; i < 2; i++)
        {
            LightReflectorOnVehicle* light = new LightReflectorOnVehicle(
                shape, Color(0.9f, 0.9f, 0.85f), Color(0.05f, 0.05f, 0.05f), this, VZero, VForward, IRAngle);
            light->SetBrightness(IRBrightness);
            light->Switch(false);
            GScene->AddLight(light);
            _irLights.Add(light);
        }
    }
    // (the crew relaxed, safe or careless: the searchlights white, seen by all;
    // aware or in combat: infrared, seen only through night vision)
    // (an AI crewman's: a player's own follows no orders; the player's only if all are)
    AIUnit* crew = nullptr;
    for (AIUnit* u : {CommanderUnit(), GunnerUnit(), PilotUnit()})
    {
        if (u && !crew && !u->IsAnyPlayer())
        {
            crew = u;
        }
    }
    if (!crew)
    {
        crew = CommanderUnit() ? CommanderUnit() : GunnerUnit();
    }
    // (its ordered behaviour; an AI-led group in danger counts as in combat)
    const CombatMode mode = crew ? crew->GetCombatModeMajor() : CMAware;
    const AIGroup* group = crew ? crew->GetGroup() : nullptr;
    const AIUnit* leader = group ? group->Leader() : nullptr;
    const bool danger = group && leader && !leader->IsAnyPlayer() && group->GetCombatModeMinor() >= CMCombat;
    const bool white = (mode == CMSafe || mode == CMCareless) && !danger;
    const bool night = GScene->MainLight()->NightEffect() > IRNight && !_pilotLight && !_isDead &&
                       (white || GEngine->GetNightVision());
    Matrix4Val obs = ObsGunTurretTransform();
    // (the gunner's: on the turret, not elevating with the gun)
    Matrix4Val gun = TurretTransform();
    if (std::getenv("GPDBG_IR"))
    {
        LOG_INFO(AI, "GPDBG ir major {} minor {} night {:.2f} mode {} white {} on {} com {} gun {}", static_cast<int>(crew->GetCombatModeMajor()), crew->GetGroup() ? static_cast<int>(crew->GetGroup()->GetCombatModeMinor()) : -1, GScene->MainLight()->NightEffect(), static_cast<int>(mode), white, night, type->_irCommander, type->_irGunner);
    }
    _irLights[0]->SetAttachedPos(obs.FastTransform(type->_irCommanderPos), obs.Rotate(type->_mainTurret._dir));
    _irLights[0]->Switch(night && type->_irCommander && Commander() && GetHit(type->_turretHit) < 0.9f && _irHit[0] < 1);
    _irLights[1]->SetAttachedPos(gun.FastTransform(type->_irGunnerPos), gun.Rotate(type->_mainTurret._dir));
    _irLights[1]->Switch(night && type->_irGunner && Gunner() && GetHit(type->_gunHit) < 0.9f && _irHit[1] < 1);
}

Vector3 Tank::GetWeaponDirection(int weapon) const
{
    Vector3 dir = Type()->_mainTurret._dir;
    if (weapon < 0 || weapon >= NMagazineSlots())
    {
        return Direction();
    }
    if (weapon == CommanderGunSlot())
    {
        return Transform().Rotate(ObsGunTurretTransform().Rotate(Type()->_comGunDir));
    }
    const WeaponModeType* mode = GetWeaponMode(weapon);
    const AmmoType* ammo = mode ? mode->_ammo : nullptr;
    if (ammo)
    {
        switch (ammo->_simulation)
        {
            case AmmoShotMissile:
                dir = Type()->_missileDir;
                break;
            case AmmoShotBullet:
                dir = Type()->_gunDir;
                break;
        }
    }
    return Transform().Rotate(GunTurretTransform().Rotate(dir));
}

Vector3 Tank::GetWeaponDirectionWanted(int weapon) const
{
    Vector3 dir = Type()->_mainTurret._dir;
    if (weapon < 0 || weapon >= NMagazineSlots())
    {
        return Direction();
    }
    const WeaponModeType* mode = GetWeaponMode(weapon);
    const AmmoType* ammo = mode ? mode->_ammo : nullptr;
    if (ammo)
    {
        switch (ammo->_simulation)
        {
            case AmmoShotMissile:
                dir = Type()->_missileDir;
                break;
            case AmmoShotBullet:
                dir = Type()->_gunDir;
                break;
        }
    }
    Matrix3Val aim = _mainTurret.GetAimWanted();
    return Transform().Rotate(aim * dir);
}

Vector3 Tank::GetEyeDirectionWanted() const
{
    Vector3 dir = Direction();
    if (!Type()->HasCommander())
    {
        return GetWeaponDirection(0);
    }
    if (CitvPrimary())
    {
        return Transform().Rotate(_mainTurret.GetAimWanted() * _citvTurret.GetAimWanted().Direction());
    }
    if (Type()->_comTurretOnMainTurret)
    {
        return Transform().Rotate(_mainTurret.GetAimWanted() * (_comTurret.GetAimWanted() * ComRestDirection()));
    }
    return Transform().Rotate(_comTurret.GetAimWanted() * ComRestDirection());
}

// get absolute 3D-direction of turret
Vector3P Tank::GetTurretAbsDirection() const
{
    // calculating turret direction:
    // 1. rotate the vehicle (orientation of vehicle)
    // 2. rotate the turret (_yRot)
    // 3. rotate the gun (- _xRot)
    // step 2 and 3 refer to Turret::TurretTransform and Turret::GunTransform
    const Matrix3P& ori = Orientation();

    Matrix3P rotY;
    rotY.SetRotationY(_mainTurret._yRot);
    Matrix3P rotX;
    rotX.SetRotationX(-_mainTurret._xRot);

    return (ori * rotY * rotX).Direction();
}

Vector3 Tank::GetWeaponCenter(int weapon) const
{
    return _mainTurret.GetCenter(Type()->_mainTurret);
}

// (as FireWeapon fires it: the commander's gun from his turret, the main gun
// and the guns shot from it from its muzzle, the coax from its own)
void Tank::GetMuzzleWorld(int weapon, Vector3& pos, Vector3& dir) const
{
    Vector3 at, along;
    if (weapon == CommanderGunSlot())
    {
        Matrix4Val obs = ObsGunTurretTransform();
        at = obs.FastTransform(Type()->_comGunPos);
        along = obs.Rotate(Type()->_comGunDir);
    }
    else
    {
        Matrix4Val shoot = GunTurretTransform();
        const WeaponModeType* mode = GetWeaponMode(weapon);
        const AmmoType* ammo = mode ? mode->_ammo : nullptr;
        const WeaponType* gun = weapon >= 0 && weapon < NMagazineSlots() ? GetMagazineSlot(weapon)._weapon.GetRef() : nullptr;
        const bool coax = ammo && ammo->_simulation == AmmoShotBullet && !(gun && gun->_shotFromTurret);
        at = shoot.FastTransform(coax ? Type()->_gunPos : Type()->_mainTurret._pos);
        along = shoot.Rotate(coax ? Type()->_gunDir : Type()->_mainTurret._dir);
    }
    pos = PositionModelToWorld(at);
    dir = DirectionModelToWorld(along).Normalized();
}

static const float ObjPenalty1[] = {1.0, 1.05, 1.1, 1.4};

static const float ObjPenalty2[] = {1.0, 1.10, 1.25, 1.5};

static const float ObjRoadPenalty2[] = {1.0, 1.05, 1.1, 1.2};
static const float ObjRoadHardPenalty[] = {1.0, 1.1, 1.2, 1.6};

static const float ObjHardPenalty[] = {1.0, 1.5, 2.0, 4.0};

const float RoadFaster = 1.2;
float TankWithAI::GetFieldCost(const GeographyInfo& info) const
{
    // road fields are expected to be faster
    // fields with objects will be passed through slower
    int nObj = info.u.howManyObjects;
    int hObj = info.u.howManyHardObjects;
    PoseidonAssert(nObj <= 3);
    if (info.u.road || info.u.track)
    {
        return (1.0f / RoadFaster) * ObjRoadPenalty2[nObj] * ObjRoadHardPenalty[hObj];
    }
    else
    {
        return ObjPenalty2[nObj] * ObjHardPenalty[hObj];
    }
}

float TankWithAI::GetCost(const GeographyInfo& geogr) const
{
    float cost = Type()->GetMinCost() * RoadFaster;
    if (geogr.u.waterDepth >= 2 && !(geogr.u.road || geogr.u.track))
    {
        return (Type()->_canFloat ? 1.0f / 2 : 1e30f); // in water - speed 2 m/s
    }
    // avoid forests
    if (geogr.u.full)
    {
        return 1e30;
    }
    // penalty for objects
    int nObj = geogr.u.howManyObjects;
    PoseidonAssert(nObj <= 3);
    cost *= ObjPenalty1[nObj];
    // avoid steep hills
    // penalty for hills
    int grad = geogr.u.gradient;
    if (grad >= 6)
    {
        return 1e30;
    }
    static const float gradPenalty[6] = {1.0, 1.0, 1.05, 1.1, 2.0, 3.0};
    cost *= gradPenalty[grad];
    // penalty for water
    if (geogr.u.waterDepth == 1 && !(geogr.u.road || geogr.u.track))
    {
        cost += (1.0f / 6); // ford speed expected 6 m/s
    }
    return cost;
}

float TankWithAI::GetCostTurn(int difDir) const
{ // in sec
    if (difDir == 0)
    {
        return 0;
    }
    float aDir = fabs(difDir);
    float cost = aDir * 0.25f + aDir * aDir * 0.04f;
    if (difDir < 0)
    {
        return cost * 0.8f;
    }
    return cost;
}

float TankWithAI::GetTypeCost(OperItemType type) const
{
#define COST_BIG 50
    static const float costsSafe[] = {
        1.0,              // OITNormal,
        1.0,              // OITAvoidBush,
        3.0,              // OITAvoidTree,
        3.0,              // OITAvoid,
        SET_UNACCESSIBLE, // OITWater,
        SET_UNACCESSIBLE, // OITSpaceRoad,
        0.5,              // OITRoad
        1.0,              // OITSpaceBush,
        COST_BIG,         // OITSpaceTree,
        SET_UNACCESSIBLE, // OITSpace,
        1.0               // OITRoadForced,
    };
    static const float costsAware[] = {
        1.0,              // OITNormal,
        1.0,              // OITAvoidBush,
        3.0,              // OITAvoidTree,
        3.0,              // OITAvoid,
        SET_UNACCESSIBLE, // OITWater,
        SET_UNACCESSIBLE, // OITSpaceRoad,
        0.75,             // OITRoad
        1.0,              // OITSpaceBush,
        COST_BIG,         // OITSpaceTree,
        SET_UNACCESSIBLE, // OITSpace,
        1.0               // OITRoadForced,
    };
    static const float costsCombat[] = {
        1.0,              // OITNormal,
        1.0,              // OITAvoidBush,
        1.2,              // OITAvoidTree,
        3.0,              // OITAvoid,
        SET_UNACCESSIBLE, // OITWater,
        SET_UNACCESSIBLE, // OITSpaceRoad,
        1.0,              // OITRoad
        1.0,              // OITSpaceBush,
        1.5,              // OITSpaceTree,
        SET_UNACCESSIBLE, // OITSpace,
        1.0               // OITRoadForced,
    };
    static const float costsStealth[] = {
        1.0,              // OITNormal,
        1.0,              // OITAvoidBush,
        3.0,              // OITAvoidTree,
        3.0,              // OITAvoid,
        SET_UNACCESSIBLE, // OITWater,
        SET_UNACCESSIBLE, // OITSpaceRoad,
        1.2,              // OITRoad
        1.0,              // OITSpaceBush,
        SET_UNACCESSIBLE, // OITSpaceTree,
        SET_UNACCESSIBLE, // OITSpace,
        1.0               // OITRoadForced,
    };
    PoseidonAssert(sizeof(costsSafe) / sizeof(*costsSafe) == NOperItemType);
    PoseidonAssert(sizeof(costsAware) / sizeof(*costsAware) == NOperItemType);
    PoseidonAssert(sizeof(costsCombat) / sizeof(*costsCombat) == NOperItemType);
    PoseidonAssert(sizeof(costsStealth) / sizeof(*costsStealth) == NOperItemType);
    static const float* costs[] = {costsSafe, costsSafe, costsAware, costsCombat, costsStealth};

    if (type == OITWater && Type()->_canFloat)
    {
        return 1;
    }
    CombatMode cmode = CMCombat;
    AIUnit* unit = PilotUnit();
    if (unit)
    {
        cmode = unit->GetCombatMode();
        PoseidonAssert(cmode >= CMCareless && cmode <= CMStealth);
    }
    return costs[cmode - CMCareless][type];
}

NetworkMessageType TankWithAI::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCUpdateGeneric:
            return NMTUpdateTank;
        case NMCUpdatePosition:
            return NMTUpdatePositionTank;
        default:
            return base::GetNMType(cls);
    }
}

class IndicesUpdateTank : public IndicesUpdateTankOrCar
{
    typedef IndicesUpdateTankOrCar base;

  public:
    IndicesUpdateTank();
    NetworkMessageIndices* Clone() const override { return new IndicesUpdateTank; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesUpdateTank::IndicesUpdateTank() = default;

void IndicesUpdateTank::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesUpdateTank()
{
    using namespace Poseidon;
    return new IndicesUpdateTank();
}
namespace Poseidon
{

class IndicesUpdatePositionTank : public IndicesUpdatePositionVehicle
{
    typedef IndicesUpdatePositionVehicle base;

  public:
    int mainTurret;
    int comTurret;
    int rpmWanted;
    int thrustLWanted;
    int thrustRWanted;

    IndicesUpdatePositionTank();
    NetworkMessageIndices* Clone() const override { return new IndicesUpdatePositionTank; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesUpdatePositionTank::IndicesUpdatePositionTank()
{
    mainTurret = -1;
    comTurret = -1;
    rpmWanted = -1;
    thrustLWanted = -1;
    thrustRWanted = -1;
}

void IndicesUpdatePositionTank::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(mainTurret)
    SCAN(comTurret)
    SCAN(rpmWanted)
    SCAN(thrustLWanted)
    SCAN(thrustRWanted)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesUpdatePositionTank()
{
    using namespace Poseidon;
    return new IndicesUpdatePositionTank();
}
namespace Poseidon
{

NetworkMessageFormat& TankWithAI::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    switch (cls)
    {
        case NMCUpdateGeneric:
            base::CreateFormat(cls, format);
            break;
        case NMCUpdatePosition:
            base::CreateFormat(cls, format);
            format.Add("mainTurret", NDTObject, NCTNone, DEFVALUE_MSG(NMTUpdateTurret), DOC_MSG("Main turret object"),
                       ET_ABS_DIF, 1);
            format.Add("comTurret", NDTObject, NCTNone, DEFVALUE_MSG(NMTUpdateTurret),
                       DOC_MSG("Commander turret object"), ET_ABS_DIF, 1);
            format.Add("rpmWanted", NDTFloat, NCTFloat0To2, DEFVALUE(float, 0), DOC_MSG("Wanted value of RPM"),
                       ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("thrustLWanted", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0), DOC_MSG("Wanted left thrust"),
                       ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            format.Add("thrustRWanted", NDTFloat, NCTFloatM1ToP1, DEFVALUE(float, 0), DOC_MSG("Wanted right thrust"),
                       ET_ABS_DIF, ERR_COEF_VALUE_MAJOR);
            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

TMError TankWithAI::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCUpdateGeneric:
            TMCHECK(base::TransferMsg(ctx))
            break;
        case NMCUpdatePosition:
        {
            PoseidonAssert(dynamic_cast<const IndicesUpdatePositionTank*>(ctx.GetIndices()))
                const IndicesUpdatePositionTank* indices =
                    static_cast<const IndicesUpdatePositionTank*>(ctx.GetIndices());

            Matrix3 oldTrans = Orientation();
            Matrix3 oldTurretTrans = Orientation() * TurretTransform().Orientation();
            TMCHECK(base::TransferMsg(ctx))
            if (Poseidon::ShouldTransferNetworkTankTurretState(ctx.IsSending(),
                                                               GunnerUnit() && GunnerUnit()->GetPerson()->IsLocal()))
                TMCHECK(ctx.IdxTransferObject(indices->mainTurret, _mainTurret))
            if (Poseidon::ShouldTransferNetworkTankTurretState(
                    ctx.IsSending(), ObserverUnit() && ObserverUnit()->GetPerson()->IsLocal()))
                TMCHECK(ctx.IdxTransferObject(indices->comTurret, _comTurret))
            StabilizeTurrets(oldTrans, Orientation(), oldTurretTrans);

            ITRANSF(rpmWanted)
            ITRANSF(thrustLWanted)
            ITRANSF(thrustRWanted)
        }
        break;
        default:
            TMCHECK(base::TransferMsg(ctx))
            break;
    }
    return TMOK;
}

float TankWithAI::CalculateError(NetworkMessageContext& ctx)
{
    float error = 0;
    switch (ctx.GetClass())
    {
        case NMCUpdateGeneric:
            error += base::CalculateError(ctx);
            break;
        case NMCUpdatePosition:
        {
            error += base::CalculateError(ctx);

            PoseidonAssert(dynamic_cast<const IndicesUpdatePositionTank*>(ctx.GetIndices()))
                const IndicesUpdatePositionTank* indices =
                    static_cast<const IndicesUpdatePositionTank*>(ctx.GetIndices());

            int index = indices->mainTurret;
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
                    error += _mainTurret.CalculateError(subctx);
                }
            }
            index = indices->comTurret;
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
                    error += _comTurret.CalculateError(subctx);
                }
            }
            ICALCERR_ABSDIF(float, rpmWanted, ERR_COEF_VALUE_MAJOR)
            ICALCERR_ABSDIF(float, thrustLWanted, ERR_COEF_VALUE_MAJOR)
            ICALCERR_ABSDIF(float, thrustRWanted, ERR_COEF_VALUE_MAJOR)
        }
        break;
        default:
            error += base::CalculateError(ctx);
            break;
    }
    return error;
}

} // namespace Poseidon
