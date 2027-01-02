#include <Poseidon/World/Season.hpp>
#include <SDL3/SDL_scancode.h>

#include <Poseidon/Core/Application.hpp>
#include <Poseidon/Core/Config/EngineConfig.hpp>
#include <Poseidon/Core/Config/UserConfig.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/Graphics/Rendering/Effects/AirMoves.hpp>
#include <Poseidon/Graphics/Rendering/Effects/WindDust.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>
#include <Poseidon/World/WorldChatInput.hpp>
#include <Poseidon/World/WorldInputContext.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/AI/QuickCommand.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/World/Entities/Infantry/MoveActions.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Graphics/Rendering/Effects/HeatHaze.hpp>
#include <Poseidon/World/Entities/Weapons/CookOff.hpp>
#include <Poseidon/Input/CheatCode.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/Graphics/Rendering/Frame/WorldFrameObserver.hpp>
#include <Poseidon/Audio/Speaker.hpp>
#include <stdint.h>
#include <cmath>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Framework/AppFrame.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Memory/CheckMem.hpp>
#include <Poseidon/Foundation/Types/LLinks.hpp>
#include <Poseidon/Foundation/Types/Memtype.h>

using namespace Poseidon;
extern void SDLGamepad_SetEngine(float mag);
extern void SDLGamepad_PlayRamp(float beg, float end, float dur);
#include <Poseidon/Graphics/Rendering/Primitives/ClipVert.hpp>

#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Terrain/Roads.hpp>
#include <Poseidon/World/Terrain/Visibility.hpp>
#include <Random/randomGen.hpp>
#include <Poseidon/World/Scene/Camera/CamEffects.hpp>
#include <Poseidon/Game/TitEffects.hpp>
#include <Poseidon/Game/Scripting/Scripts.hpp>
#include <Poseidon/Dev/Debug/DebugCheats.hpp>
#include <Poseidon/Dev/Debug/DebugTrap.hpp>
#include <Poseidon/Dev/Diag/FrameProfiler.hpp>

#include <Poseidon/Dev/Diag/DiagModes.hpp>

#include <Poseidon/Core/Progress.hpp>

#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Scene/Camera/CameraHold.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/Airplane.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/Helicopter.hpp>
#include <Poseidon/World/Entities/Vehicles/Ground/Car.hpp>
#include <Poseidon/World/Entities/Vehicles/Ground/Tank.hpp>
#include <Poseidon/World/Entities/Vehicles/Misc/Ship.hpp>

#include <Poseidon/Game/Commands/GameStateExt.hpp>

#include <Poseidon/AI/AI.hpp>

#include <Poseidon/Game/Chat.hpp>

#include <Poseidon/Network/Network.hpp>

#include <Poseidon/Foundation/Platform/AppConfig.hpp>
#include <Poseidon/Graphics/Cursor/ICursorOverlay.hpp>
#include <Poseidon/UI/Controls/UIControls.hpp>
#include <Poseidon/UI/Map/UIMap.hpp>
#include <Poseidon/UI/Map/UIMapCommon.hpp>

#include <Poseidon/IO/Streams/QBStream.hpp>
#include <Poseidon/IO/Serialization/ParamArchive.hpp>

#include <Poseidon/UI/Locale/StringtableExt.hpp>

#include <Poseidon/World/WorldShared.hpp>
AbstractOptionsUI* CreateChannelUI();

namespace Poseidon
{
#undef GetObject
#undef DrawText
// #undef LoadString

} // namespace Poseidon
#include <Poseidon/Core/resincl.hpp>
#include <Poseidon/Graphics/Cursor/ICursorOverlay.hpp>
using namespace Poseidon::Dev;
using Poseidon::Foundation::IsOutOfMemory;
namespace Poseidon
{
extern int gPerfDrawCalls;

// The AH-64's gunner looking out of his cockpit (a helmet sight's, pilotIhadss:
// `ihadss`): his head follows his gun (the owner 12-01), his cursor fixed in the
// world (the gun chasing it, his view the gun), not on his view, which would
// carry it, the gun after it, round and round
static bool GunnerHeadFollowsAim(bool ihadss, const Object* cameraVehicle, const AIUnit* focus, CameraType camType)
{
    const EntityAI* manned = dyn_cast<const EntityAI>(cameraVehicle);
    return ihadss && camType == CamInternal && manned && focus && manned->GunnerUnit() == focus &&
           manned->PilotUnit() != focus;
}
}

// Time acceleration limits (PageUp/PageDown in-game)
constexpr double kTimeAccMin = 1.0;
constexpr double kTimeAccMax = 4.0;

#include <Poseidon/Dev/Diag/StutterLog.hpp>
#include <Poseidon/UI/Settings/GameSettingsConfig.hpp>
#include <Poseidon/World/WorldSimHelpers.inc>

// Test/debug render-view override.  When active, World::Simulate forces the
// scene camera to an exact world-space transform instead of the player-derived
// view.  Driven by the `triSetView` test verb; lets a dev-cheats position dump
// reproduce a captured view without a mission camera object.
static bool s_triViewActive = false;
static Matrix4 s_triViewTransform(MIdentity);

void World_SetTriViewOverride(Vector3Par pos, Vector3Par dir, Vector3Par up)
{
    s_triViewTransform.SetDirectionAndUp(dir, up);
    s_triViewTransform.SetPosition(pos);
    s_triViewActive = true;
}

void World_ClearTriViewOverride()
{
    s_triViewActive = false;
}

void World::UpdateInputContext()
{
    InputSubsystem::Instance().SetContext(ResolveInputContext());
}

// Puts the landscape's objects in view (of the scene camera) up for drawing.
void World::CollectObjectsForDrawing(Object* camInsideVehicle)
{
    LandBegEnd objBegEnd;
    Landscape::CalculBoundingRect(objBegEnd, *_scene.GetCamera(), _scene.GetFogMaxRange(), ObjGrid);

    int x, z;
    int xMin = objBegEnd.xBeg, xMax = objBegEnd.xEnd;
    int zMin = objBegEnd.zBeg, zMax = objBegEnd.zEnd;
    if (GScene->GetObjectShadows() || GScene->GetVehicleShadows())
    {
#define SHADOW_BORDER 2
        xMin -= SHADOW_BORDER, xMax += SHADOW_BORDER;
        zMin -= SHADOW_BORDER, zMax += SHADOW_BORDER;
    }
    if (xMin < 0)
    {
        xMin = 0;
    }
    if (xMin > ObjRange - 1)
    {
        xMin = ObjRange - 1;
    }
    if (xMax < 0)
    {
        xMax = 0;
    }
    if (xMax > ObjRange - 1)
    {
        xMax = ObjRange - 1;
    }
    if (zMin < 0)
    {
        zMin = 0;
    }
    if (zMin > ObjRange - 1)
    {
        zMin = ObjRange - 1;
    }
    if (zMax < 0)
    {
        zMax = 0;
    }
    if (zMax > ObjRange - 1)
    {
        zMax = ObjRange - 1;
    }
#define RECT_CLIPPERS 1
    for (z = zMin; z <= zMax; z++)
    {
        for (x = xMin; x <= xMax; x++)
        {
            // build if necessary
            const ObjectList& list = GLandscape->GetObjects(z, x);
            if (list.Null())
            {
                continue;
            }
            Vector3Val bCenter = list->GetBSphereCenter();
            float bRadius = list->GetBSphereRadius();
            // Point3 cPos(VFastTransform,GScene->ScaledInvTransform(),bCenter);
            const Camera& cam = *GScene->GetCamera();
#if RECT_CLIPPERS
            ClipFlags andClip = cam.IsClipped(bCenter, bRadius, 1);
            if (andClip && list->GetNonStaticCount() <= 0)
            {
                continue;
            }
#endif
            ClipFlags orClip = cam.MayBeClipped(bCenter, bRadius, 1);
            int n = list.Size();
            for (int i = 0; i < n; i++)
            {
                Object* obj = list[i];
                PoseidonAssert(obj);
                if (obj->Invisible())
                {
                    continue;
                }
                ClipFlags clip = orClip;
#if RECT_CLIPPERS
                if (obj->Static())
                {
                    if (andClip)
                    {
                        continue;
                    }
                }
                else
                {
                    clip = ClipAll;
                }
#endif
                if (obj == camInsideVehicle)
                {
                    _scene.ObjectForDrawing(obj, obj->InsideLOD(_camType), clip);
#if _ENABLE_CHEATS
                    if (DiagMode)
                    {
                        obj->DrawDiags();
                    }
#endif
                }
                else
                {
                    _scene.ObjectForDrawing(obj, -1, clip);
#if _ENABLE_CHEATS
                    if (DiagMode)
                    {
                        obj->DrawDiags();
                    }
#endif
                }
            }
        }
    }
    for (int i = 0; i < NCloudlets(); i++)
    {
        _scene.CloudletForDrawing(GetCloudlet(i));
    }
    _scene.EndObjects(); // prepare objects for drawing

    GEngine->EnableReorderQueues(true);
}

// Scope picture-in-picture, the surroundings: the scene drawn wide (the
// unmagnified field of view), with a shorter draw distance, then captured
// small and blurred by the engine, which clears the frame for the zoomed pass.
// Man::Draw composites it around the scope.
void World::DrawWeaponLasers()
{
    // infrared: seen only through night vision (goggles, a night sight)
    if (!GEngine->GetNightVision() || !_scene.GetCamera() || !GLandscape)
    {
        return;
    }
    const Camera& cam = *_scene.GetCamera();
    const float pixelsPerMetre = 0.5f * GEngine->Width() * cam.InvLeft();
    const PackedColor beam(Color(1, 1, 1, EffectTuning::LaserAlpha));
    const PackedColor dot(Color(1, 1, 1, EffectTuning::LaserDotAlpha));
    const int spec = IsAlpha | NoShadow | IsAlphaFog | IsColored;
    GEngine->SetLine3DTailAlpha(1);
    for (int i = 0; i < _vehicles.Size(); i++)
    {
        const Man* man = dyn_cast<Man>(_vehicles.Get(i));
        Vector3 from, to;
        if (!man || man->Position().Distance2(cam.Position()) > Square(2 * EffectTuning::LaserRange) ||
            !man->LaserBeam(from, to))
        {
            continue;
        }
        GEngine->SetLine3DWidth(EffectTuning::LaserWidth * pixelsPerMetre, EffectTuning::LaserMinPixels,
                                EffectTuning::LaserMaxPixels);
        // grainy: the air's dust and damp catch it unevenly, a speck brighter
        // here, fainter there, flickering (short pieces, each its own
        // brightness, about the same size on the screen whatever the range)
        {
            const Vector3 run = to - from;
            const float length = run.Size();
            const float flicker = std::floor(Glob.time.toFloat() * 24.0f);
            float t = 0;
            int piece = 0;
            while (t < length && piece < 400)
            {
                const Vector3 a = from + run * (t / length);
                const float range = a.Distance(cam.Position());
                const float step = std::max(0.2f, range * 0.012f);
                const float t1 = std::min(length, t + step);
                // (hashed from where along the beam it is and the moment)
                uint32_t h = static_cast<uint32_t>(piece) * 0x9e3779b9u ^ static_cast<uint32_t>(flicker) * 0x85ebca6bu ^
                             static_cast<uint32_t>(i) * 0xc2b2ae35u;
                h ^= h >> 15, h *= 0x2c1b3c6du, h ^= h >> 12;
                const float grain = static_cast<float>(h & 0xffff) / 65535.0f;
                const float k = 0.35f + 1.3f * grain * grain;
                const PackedColor bit(Color(1, 1, 1, std::min(EffectTuning::LaserAlpha * k, 1.0f)));
                GEngine->DrawLine3D(a, from + run * (t1 / length), bit, spec, true);
                t = t1;
                piece++;
            }
        }
        // the dot: bright and hard where the beam lands, drawn over itself
        // for strength, a softer spot round it (the goggles' halo adds its glow)
        const Vector3 side = cam.DirectionAside() * (EffectTuning::LaserDotSize * 0.5f);
        GEngine->SetLine3DWidth(EffectTuning::LaserDotSize * 2.2f * pixelsPerMetre, 4, 40);
        const Vector3 wide = side * 2.2f;
        GEngine->DrawLine3D(to - wide, to + wide, PackedColor(Color(1, 1, 1, 0.35f)), spec, true);
        GEngine->SetLine3DWidth(EffectTuning::LaserDotSize * pixelsPerMetre, 3, 24);
        GEngine->DrawLine3D(to - side, to + side, dot, spec, true);
        GEngine->DrawLine3D(to - side, to + side, dot, spec, true);
    }
    // the AH-64A's and D's designating laser (Helicopter::LaserDesignating),
    // the same through night vision, a little thicker (the owner 12-02)
    for (int i = 0; i < _vehicles.Size(); i++)
    {
        const Helicopter* heli = dyn_cast<Helicopter>(_vehicles.Get(i));
        Vector3 from, to;
        if (!heli || heli->Position().Distance2(cam.Position()) > Square(8000.0f) || !heli->LaserDesignating(from, to))
        {
            continue;
        }
        GEngine->SetLine3DWidth(EffectTuning::LaserWidth * 3 * pixelsPerMetre, EffectTuning::LaserMinPixels,
                                EffectTuning::LaserMaxPixels);
        GEngine->DrawLine3D(from, to, beam, spec, true);
        GEngine->SetLine3DWidth(EffectTuning::LaserDotSize * 2 * pixelsPerMetre, 2, 24);
        const Vector3 side = cam.DirectionAside() * EffectTuning::LaserDotSize;
        GEngine->DrawLine3D(to - side, to + side, dot, spec, true);
    }
    GEngine->ResetLine3DWidth();
}

// The air over hot gun barrels shimmering (HeatHaze.hpp; the owner 12-18/19): each
// gun's barrel as hot as the rounds it fired left it, cooling toward the air
// (EntityAI::BarrelShimmerOf, BarrelTemperature.hpp), so a pistol drawn after
// a long burst is cool and the machine gun stays hot. Along the barrel, from
// just behind the muzzle back; under a heat shield (WeaponType::HeatShielded)
// that length much less, the muzzle end as much. Vehicles: every gun, the
// main gun, the autocannon and the machine guns, each its own.
void World::AddHotBarrels()
{
    if (!Poseidon::HeatHaze::Enabled() || !_scene.GetCamera())
    {
        return;
    }
    const Vector3 cam = _scene.GetCamera()->Position();
    auto add = [](Vector3Par at, float radius, float strength, float rise, float blur = 0)
    {
        if (strength > 0.01f)
        {
            const float pos[3] = {at.X(), at.Y(), at.Z()};
            Poseidon::HeatHaze::AddFrame(pos, radius, strength, rise, blur);
        }
    };
    // (testing, GP_TEST_HEAT: every soldier's gun near cooking off, fired or not,
    // so the haze shows on a gun that has no barrel temperatures yet)
    static const bool testHeat = std::getenv("GP_TEST_HEAT") != nullptr;
    for (int i = 0; i < _vehicles.Size(); i++)
    {
        EntityAI* e = dyn_cast<EntityAI>(_vehicles.Get(i));
        if (!e || (e->_barrelTemps.empty() && !(testHeat && dyn_cast<Man>(e))) || e->IsDammageDestroyed())
        {
            continue;
        }
        const float range2 = e->Position().Distance2(cam);
        if (Man* man = dyn_cast<Man>(e))
        {
            // (in a vehicle: his gun not out in the air)
            if (range2 > Square(150.0f) || (man->Brain() && man->Brain()->GetVehicleIn()))
            {
                continue;
            }
            const int w = man->SelectedWeapon();
            const WeaponType* weapon = w >= 0 && w < man->NMagazineSlots() ? man->GetMagazineSlot(w)._weapon.GetRef() : nullptr;
            // (its rounds about to cook off: shimmering in full, and the view through it softened)
            const float nearness = weapon ? man->CookOffNearness(weapon, CookOff::WarnFrom) : 0.0f;
            const float blur = Poseidon::HeatHaze::CookOffBlur(nearness);
            const float shimmer = weapon ? std::max(man->BarrelShimmerOf(weapon), nearness) : 0.0f;
            if (shimmer <= 0.01f)
            {
                continue;
            }
            const bool shielded = weapon->HeatShielded();
            Vector3 muzzle, dir;
            man->GetMuzzleWorld(w, muzzle, dir);
            const WeaponModeType* mode = man->GetWeaponMode(w);
            if (mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotMissile)
            {
                // (a rocket launcher just fired: the hot gas at its muzzle, and
                // at the back of the tube, the owner 12-19)
                add(muzzle + dir * 0.05f, 0.17f, shimmer, 3.5f);
                add(muzzle - dir * 0.95f, 0.2f, shimmer * 0.8f, 3.0f);
                continue;
            }
            add(muzzle - dir * 0.1f, 0.11f, Poseidon::HeatHaze::BarrelShimmer(shimmer, false, true), 3.5f, blur);
            add(muzzle - dir * 0.33f, 0.13f, Poseidon::HeatHaze::BarrelShimmer(shimmer, shielded, false), 3.0f, blur);
            continue;
        }
        if (range2 > Square(500.0f))
        {
            continue;
        }
        const WeaponType* done[8] = {};
        int nDone = 0;
        for (int s = 0; s < e->NMagazineSlots() && nDone < 8; s++)
        {
            const WeaponType* weapon = e->GetMagazineSlot(s)._weapon.GetRef();
            const WeaponModeType* mode = e->GetWeaponMode(s);
            const AmmoType* ammo = mode ? mode->_ammo : nullptr;
            if (!weapon || !ammo || (ammo->_simulation != AmmoShotShell && ammo->_simulation != AmmoShotBullet) ||
                std::find(done, done + nDone, weapon) != done + nDone)
            {
                continue;
            }
            done[nDone++] = weapon;
            const float shimmer = e->BarrelShimmerOf(weapon);
            if (shimmer <= 0.01f)
            {
                continue;
            }
            Vector3 muzzle, dir;
            e->GetMuzzleWorld(s, muzzle, dir);
            if (ammo->_simulation == AmmoShotShell)
            {
                for (float back : {0.5f, 1.7f, 2.9f})
                {
                    add(muzzle - dir * back, 0.35f, shimmer * (back < 1 ? 1.0f : 0.85f), 2.5f);
                }
            }
            else if (ammo->explosive || ammo->hit >= 30)
            {
                add(muzzle - dir * 0.3f, 0.22f, shimmer, 3.0f);
                add(muzzle - dir * 1.0f, 0.22f, shimmer * 0.85f, 3.0f);
            }
            else
            {
                add(muzzle - dir * 0.15f, 0.13f, shimmer, 3.0f);
                add(muzzle - dir * 0.45f, 0.13f, shimmer * 0.85f, 3.0f);
            }
        }
    }
}

// Rain on the glass the player looks through, or in his own eyes on foot
// (EngineGL33::ApplyScreenRain). Glass: as wet as the rain, drying over a
// minute or two after it, the drops running down, back and sideways as the
// vehicle moves. On foot: drops gather looking up into the rain, are blinked
// and shaken off looking down, and stay few.
void World::DrawScreenRain(Object* camInsideVehicle)
{
    static float glassWet = 0, eyeWet = 0, lastTime = -1;
    const float now = Glob.time.toFloat();
    float dt = lastTime < 0 ? 0.0f : now - lastTime;
    lastTime = now;
    if (dt < 0 || dt > 5)
        dt = 0;
    const Camera* cam = _scene.GetCamera();
    // (under the sea: none, and the water washes the glass and goggles clean)
    const bool underSea = cam && GLandscape && cam->Position().Y() < GLandscape->GetSeaLevel();
    if (underSea)
        glassWet = eyeWet = 0;
    // (snow: no drops on the glass or the goggles)
    const float rain = GLandscape && !underSea && !Poseidon::Season().snowPrecip
                           ? std::clamp(GLandscape->GetRainDensity(), 0.0f, 1.0f)
                           : 0.0f;
    const bool firstPerson = cam && camInsideVehicle && (_camType == CamInternal || _camType == CamGunner) &&
                             !_showMap && !_cameraEffect;
    // (a soldier sitting in a vehicle, in its cargo or an open seat: no drops on
    // his face; the vehicle's glass has them)
    Man* camMan = firstPerson ? dyn_cast<Man>(camInsideVehicle) : nullptr;
    Object* seatIn = camMan && camMan->Brain() ? camMan->Brain()->GetVehicleIn() : nullptr;
    if (seatIn)
        camInsideVehicle = seatIn;
    const bool onFoot = camMan != nullptr && !seatIn;
    const bool inVehicle = firstPerson && !onFoot;
    Engine::ScreenRainFrame f;
    f.time = now;
    float speed = 0, fwd = 0, side = 0;
    if (inVehicle)
    {
        const Vector3 v = camInsideVehicle->ObjectSpeed();
        speed = v.Size();
        fwd = v.DotProduct(cam->Direction());
        side = v.DotProduct(cam->DirectionAside());
    }
    // the glass: wets with the rain (faster driving into it), dries slowly
    if (rain > 0.02f)
        glassWet = std::min(rain, glassWet + dt * (0.15f + 0.02f * std::max(fwd, 0.0f)) * (0.3f + rain));
    else
        glassWet = std::max(0.0f, glassWet - dt * (1.0f + speed * 0.05f) / 90.0f);
    // the eye: looking up into it gathers drops, looking down sheds them
    const float pitch = cam ? cam->Direction().Y() : 0.0f;
    if (onFoot && rain > 0.02f && pitch > -0.15f)
        eyeWet = std::min(0.75f * rain + 0.1f, eyeWet + dt * rain * (0.02f + 0.3f * (pitch + 0.15f)));
    else if (onFoot && pitch < -0.35f)
        eyeWet = std::max(0.0f, eyeWet - dt / 2.5f);
    else
        eyeWet = std::max(0.0f, eyeWet - dt / 25.0f);
    static float travelFront = 0, travelSide = 0;
    if (inVehicle)
    {
        f.glass = glassWet;
        // (the drops sit on the vehicle's glass: where the camera looks in the
        // vehicle's own frame, so turning the head doesn't move them)
        const Vector3 vx = camInsideVehicle->DirectionAside(), vy = camInsideVehicle->DirectionUp(),
                      vz = camInsideVehicle->Direction();
        const Vector3 v = camInsideVehicle->ObjectSpeed();
        const float vFwd = v.DotProduct(vz), vSide = v.DotProduct(vx);
        auto toVehicle = [&](Vector3Par w, float out[3])
        {
            out[0] = w.DotProduct(vx);
            out[1] = w.DotProduct(vy);
            out[2] = w.DotProduct(vz);
        };
        toVehicle(cam->DirectionAside(), f.camAside);
        toVehicle(cam->DirectionUp(), f.camUp);
        toVehicle(cam->Direction(), f.camFwd);
        f.tanX = cam->Left();
        f.tanY = cam->Top();
        f.vehicleFrame = f.tanX > 0.01f && f.tanY > 0.01f;
        // (on the windscreen: down under its own weight, pushed up at speed, and
        // aside; on the side and back windows just down)
        f.flow[0] = std::clamp(-vSide * 0.02f, -0.8f, 0.8f);
        f.flow[1] = std::clamp(-0.22f + std::max(vFwd, 0.0f) * 0.03f, -0.4f, 1.5f);
        travelFront = std::fmod(travelFront + dt * std::hypot(f.flow[0], f.flow[1]), 1000.0f);
        travelSide = std::fmod(travelSide + dt * 0.22f, 1000.0f);
        f.travelFront = travelFront;
        f.travelSide = travelSide;
        f.speed = speed;
        f.coverHeight = 5.0f; // (above the vehicle's own roof)
    }
    else if (onFoot)
    {
        f.eye = eyeWet;
        f.flow[0] = 0;
        f.flow[1] = -0.15f;
        f.coverHeight = 0.4f;
    }
    if (f.glass > 0.01f || f.eye > 0.01f)
        GEngine->ApplyScreenRain(f);
}

bool World::NightVisionSurroundFromFrame()
{
    static const bool fromFrame = [] {
        const char* e = std::getenv("GHOSTPOINT_NV_SURROUND_PASS");
        return !(e && std::atoi(e) != 0);
    }();
    return fromFrame;
}

// The rifle round the scope the player aims through, as the eye behind it sees
// it, over the blurred view: Man::Draw sets the magnified picture in its eyepiece.
void World::DrawScopeRifle()
{
    Man* man = dyn_cast<Man>(CameraOn());
    Camera& camera = *_scene.GetCamera();
    if (!man || !man->AimScopeWeapon(camera.Transform()) || !GEngine->PaintScopeBackground())
    {
        return;
    }
    Poseidon::AspectSettings aspect;
    GEngine->GetAspectSettings(aspect);
    const float half = man->ScopeHalfHeight();
    camera.SetPerspective(0.05f, 50.0f, half * aspect.leftFOV / aspect.topFOV, half);
    camera.Adjust(GEngine);
    man->DrawScopeWeapon();
    GEngine->FlushQueues();
    GEngine->CaptureScopeRifle();
}

void World::DrawScopeSurroundings(Object* camInsideVehicle, bool nightVision, bool noGain)
{
    Dev::Stutter::Scope timed(Dev::Stutter::Work::Scope);
    // What the other eye sees around the scope: the unmagnified view, the same
    // as down iron sights (about life size on a monitor), so the scope's image
    // is its magnification times larger than its surroundings. The Ghost Recon
    // mod sets scope zooms from it (UnmagnifiedZoom in the gr tool).
    constexpr float WideFov = 0.35f;
    constexpr float WideDrawDistance = 500;
    constexpr float WideNear = 0.1f;
    Camera& camera = *_scene.GetCamera();
    const float savedObjectsZ = ENGINE_CONFIG.objectsZ;
    _scopeSurroundingsPass = true;
    const float drawDistance = floatMin(_scene.GetFogMaxRange(), WideDrawDistance);
    ENGINE_CONFIG.objectsZ = floatMin(savedObjectsZ, drawDistance);
    _scene.SetFogMaxRangeOverride(drawDistance);
    camera.SetPerspectiveForView(GEngine, WideNear, drawDistance, nightVision ? _drawFov : WideFov);
    camera.Adjust(GEngine);
    if (nightVision || noGain)
    {
        // the naked eye around the goggles (or a night sight): no gain
        GEngine->SetNightVision(false);
        GEngine->UpdateEyeAccommodation();
        _scene.MainLightChanged();
    }

    // Shown a quarter of the frame's size, blurred: so drawn at half its size, and
    // without the fine shading, the copy for reflections, the shimmer of hot air
    // and shadow maps of its own (its shadows are the scope view's last ones, as
    // they were: the maps are drawn after what they fall on). At full size, with
    // all of that, it cost as much as the scope's own view.
    static const bool full = std::getenv("GPDBG_SCOPE_FULL") != nullptr;
    _plainSurroundings = !full && !nightVision;
    if (_plainSurroundings)
    {
        GEngine->BeginSmallView();
    }

    _scene.BeginObjects();
    _scene.SelectActiveLights(camInsideVehicle);
    CollectObjectsForDrawing(camInsideVehicle);
    _scene.GetLandscape()->Draw(_scene);
    GEngine->EnableReorderQueues(false);
    GEngine->FlushQueues();
    _scene.ObjectsDrawn(); // the scope overlay is skipped in this pass (Man::Draw)
    GEngine->FlushQueues();
    GEngine->CaptureScopeBackground(nightVision ? 0.0f : WideNear);
    _plainSurroundings = false;
    if (!nightVision)
    {
        DrawScopeRifle();
        float right, up, radius;
        if (Man* man = dyn_cast<Man>(CameraOn()); man && man->ScopeCircle(right, up, radius))
        {
            GEngine->MaskOutsideScope(0.5f * GEngine->Width() / GEngine->Height() + right, 0.5f - up, radius);
        }
    }
    if (nightVision || noGain)
    {
        GEngine->SetNightVision(true);
        GEngine->UpdateEyeAccommodation();
        _scene.MainLightChanged();
    }

    _scene.SetFogMaxRangeOverride(0);
    _scopeSurroundingsPass = false;
    ENGINE_CONFIG.objectsZ = savedObjectsZ;
    camera.SetPerspectiveForView(GEngine, _drawNear, _scene.GetFogMaxRange(), _drawFov);
    camera.Adjust(GEngine);
}

// The goggles put on or taken off: dark over 0.15 s, switched at 0.2 s (the
// eye's gain settling in the dark), light again by 0.45 s.
constexpr float NvFadeOut = 0.15f, NvSwitch = 0.2f, NvFadeInFrom = 0.25f, NvFadeIn = 0.2f;

void World::StartNvSwitch(Person* who, bool on)
{
    if (!who)
    {
        return;
    }
    if (_nvSwitchAt >= 0 && _nvSwitchWho == who && !_nvSwitchMade)
    {
        _nvSwitchTo = on; // (pressed again before the switch: the last press counts)
        return;
    }
    _nvSwitchWho = who;
    _nvSwitchTo = on;
    _nvSwitchMade = false;
    _nvSwitchAt = Glob.uiTime.toFloat();
}

void World::UpdateNvSwitch()
{
    if (_nvSwitchAt < 0)
    {
        return;
    }
    float t = Glob.uiTime.toFloat() - _nvSwitchAt;
    if (!_nvSwitchMade && (t >= NvSwitch || t < 0))
    {
        _nvSwitchMade = true;
        // (a long frame passed the dark: the switch made now, in the dark again,
        // or the frame after it would show the new view undimmed)
        if (t > NvSwitch + 0.02f || t < 0)
        {
            _nvSwitchAt = Glob.uiTime.toFloat() - NvSwitch;
            t = NvSwitch;
        }
        if (Person* who = _nvSwitchWho)
        {
            who->SetNVWanted(_nvSwitchTo);
        }
    }
    if (t >= NvFadeInFrom + NvFadeIn || t < 0)
    {
        _nvSwitchAt = -1;
    }
}

float World::NvSwitchDarkness() const
{
    // (the sight just lowered: the view already the eye's, the night vision
    // still on until the next frame's switch; that frame flashed bright)
    if (_nvSightOnly && _camType != CamGunner)
    {
        return 1;
    }
    float cut = AdsFadeDarkness();
    if (_nvCutAt >= 0)
    {
        const float t = Glob.uiTime.toFloat() - _nvCutAt;
        // (dark for 0.1 s, the gain settled meanwhile, light again over 0.25 s)
        cut = std::max(cut, t < 0 || t >= 0.35f ? 0.0f : t < 0.1f ? 1.0f : std::clamp(1 - (t - 0.1f) / 0.25f, 0.0f, 1.0f));
    }
    if (_nvSwitchAt < 0)
    {
        return cut;
    }
    const float t = Glob.uiTime.toFloat() - _nvSwitchAt;
    if (t < NvFadeOut)
    {
        return std::max(cut, std::clamp(t / NvFadeOut, 0.0f, 1.0f));
    }
    if (t < NvFadeInFrom)
    {
        return 1;
    }
    return std::max(cut, std::clamp(1 - (t - NvFadeInFrom) / NvFadeIn, 0.0f, 1.0f));
}

float World::AdsFadeDarkness() const
{
    if (_adsFadeAt < 0)
    {
        return 0;
    }
    const float t = Glob.uiTime.toFloat() - _adsFadeAt;
    return t < 0 ? 0.0f
           : t < NvFadeOut ? t / NvFadeOut
           : t < NvFadeInFrom ? 1.0f
                              : std::clamp(1 - (t - NvFadeInFrom) / NvFadeIn, 0.0f, 1.0f);
}

void World::DrawPipScreen(Object* camInsideVehicle, EntityAI* vehicle, bool pnvs)
{
    Dev::Stutter::Scope timed(Dev::Stutter::Work::Screen);
    const ParamEntry& par = *vehicle->GetType()->_par;
    Camera& camera = *_scene.GetCamera();
    const Matrix4 saved = camera.Transform();
    // (the main view's own thermal picture, the PNVS's, kept over the screen's
    // pass: it had been switched off after it; the owner 11-26)
    const int mainThermal = GEngine->GetThermal();
    const Color mainScreen = GEngine->GetThermalScreen(), mainGain = GEngine->GetThermalGain();
    // the gunner's sight: its eye (the gunner's optics point, else the pilot's
    // view), along the gunner's weapon
    Shape* memory = vehicle->GetShape()->MemoryLevel();
    Vector3 eye = vehicle->Position();
    if (memory)
    {
        int index = memory->FindNamedSel("gunnerview");
        if (index < 0)
        {
            index = memory->FindNamedSel("pilot");
        }
        if (index >= 0 && memory->NamedSel(index).Size() > 0)
        {
            eye = vehicle->PositionModelToWorld(memory->Pos(memory->NamedSel(index)[0]));
        }
    }
    // (the camera's own place: pipEye[], model x y z, the V-80's under its nose)
    if (const ParamEntry* at = par.FindEntry("pipEye"); at && at->GetSize() >= 3)
    {
        eye = vehicle->PositionModelToWorld(Vector3((*at)[0], (*at)[1], (*at)[2]));
        if (std::getenv("GPDBG_PIPEYE"))
        {
            const LODShape* shape = vehicle->GetShape();
            LOG_INFO(AI, "GPDBG pipeye {:.2f} {:.2f} {:.2f} min {:.2f} {:.2f} {:.2f} max {:.2f} {:.2f} {:.2f} centre {:.2f} {:.2f} {:.2f}",
                     (*at)[0].GetFloat(), (*at)[1].GetFloat(), (*at)[2].GetFloat(), shape->Min().X(), shape->Min().Y(), shape->Min().Z(),
                     shape->Max().X(), shape->Max().Y(), shape->Max().Z(), shape->BoundingCenter().X(),
                     shape->BoundingCenter().Y(), shape->BoundingCenter().Z());
        }
    }
    // (the M1A2's CITV shot away: its commander's screen shows the gunner's
    // sight's picture)
    const ParamEntry* commanderSight = par.FindEntry("pipCommander");
    const Transport* withCitv = dynamic_cast<const Transport*>(vehicle);
    const bool citvDown = commanderSight && static_cast<int>(*commanderSight) != 0 && withCitv && withCitv->CitvBroken();
    // (or a memory point, turned as its turret is: pipEyeMemory, the M1A2's CITV head)
    if (const ParamEntry* point = par.FindEntry("pipEyeMemory"); point && memory && !citvDown)
    {
        const int index = memory->FindNamedSel(RString(*point));
        if (index >= 0 && memory->NamedSel(index).Size() > 0)
        {
            const int level = vehicle->GetShape()->FindMemoryLevel();
            eye = vehicle->PositionModelToWorld(vehicle->AnimatePoint(level, memory->NamedSel(index)[0]));
        }
    }
    // (the commander's own sight, not the gunner's: pipCommander, the M1A2's CITV,
    // looking where he looks)
    const bool ofCommander = commanderSight && static_cast<int>(*commanderSight) != 0 && !citvDown;
    // (where the gunner aims: his target, else a little down ahead)
    Vector3 dir = vehicle->Direction() - VUp * 0.12f;
    AIUnit* gunner = vehicle->GunnerUnit();
    if (ofCommander)
    {
        dir = vehicle->GetCitvDirection();
    }
    else if ((gunner && gunner == FocusOn()) || citvDown)
    {
        const int weapon = std::max(vehicle->SelectedWeapon(), 0);
        if (weapon < vehicle->NMagazineSlots())
        {
            dir = vehicle->GetWeaponDirection(weapon);
        }
    }
    else if (const Target* target = vehicle->GetFireTarget(); target && target->idExact)
    {
        dir = target->idExact->AimingPosition() - eye;
    }
    // (the A-10's Maverick: unlocked, its seeker where the pilot looks, the lights
    // key's lock: pipFollowsView)
    if (Vector3 seeker; par.FindEntry("pipFollowsView") && vehicle->SeekerDirection(seeker))
    {
        dir = seeker;
    }
    // (its sight held on a point or a vehicle: on it)
    if (Vector3 held; !ofCommander && vehicle->UpdateSightPoint(eye, held))
    {
        dir = held - eye;
    }
    if (dir.SquareSize() < 1e-4f)
    {
        dir = vehicle->Direction();
    }
    // (the pilot's PNVS: on the nose, where its turret is slewed now)
    if (pnvs)
    {
        const float cy = std::cos(_pnvsYaw), sy = std::sin(_pnvsYaw), cp = std::cos(_pnvsPitch), sp = std::sin(_pnvsPitch);
        dir = vehicle->DirectionModelToWorld(Vector3(sy * cp, sp, cy * cp));
        // (on top of the nose's sensor turret, as the real one sits on the
        // TADS's, clear of the cockpit's frame: the outside model's highest
        // point within 0.8 m of its nose, near its middle; the owner 11-22)
        static const LODShape* lastShape = nullptr;
        static Vector3 sensor;
        const LODShape* lodShape = vehicle->GetShape();
        if (lodShape != lastShape)
        {
            lastShape = lodShape;
            sensor = Vector3(0, 0.3f, 0.5f * lodShape->Max().Z());
            if (const Shape* outside = lodShape->NLevels() > 0 ? lodShape->Level(0) : nullptr)
            {
                float front = -FLT_MAX;
                for (int i = 0; i < outside->NPos(); i++)
                {
                    front = std::max(front, outside->Pos(i).Z());
                }
                float top = -FLT_MAX, topZ = front;
                for (int i = 0; i < outside->NPos(); i++)
                {
                    const Vector3& p = outside->Pos(i);
                    if (p.Z() > front - 0.8f && std::fabs(p.X()) < 0.3f && p.Y() > top)
                    {
                        top = p.Y(), topZ = p.Z();
                    }
                }
                if (top > -FLT_MAX)
                {
                    const Vector3 old = sensor;
                    sensor = Vector3(0, top + 0.08f, std::min(topZ, front - 0.15f));
                    LOG_INFO(AI, "PNVS: camera on the nose turret at {:.2f} {:.2f} {:.2f} (model), {:.2f} m from the old place",
                             sensor.X(), sensor.Y(), sensor.Z(), (sensor - old).Size());
                }
            }
        }
        eye = vehicle->PositionModelToWorld(sensor);
    }
    dir.Normalize();
    if (std::getenv("GPDBG_PIPEYE"))
    {
        LOG_INFO(AI, "GPDBG pip camera at {:.1f} {:.1f} {:.1f} looking {:.3f} {:.3f} {:.3f} (vehicle at {:.1f} {:.1f} {:.1f})", eye.X(),
                 eye.Y(), eye.Z(), dir.X(), dir.Y(), dir.Z(), vehicle->Position().X(), vehicle->Position().Y(), vehicle->Position().Z());
        LOG_INFO(AI, "GPDBG main camera looking {:.3f} {:.3f} {:.3f}, vehicle {:.3f} {:.3f} {:.3f}, pnvs {:.3f} {:.3f}",
                 camera.Direction().X(), camera.Direction().Y(), camera.Direction().Z(), vehicle->Direction().X(),
                 vehicle->Direction().Y(), vehicle->Direction().Z(), _pnvsYaw, _pnvsPitch);
    }
    if (const ParamEntry* rect = par.FindEntry("pipScreenUV"); rect && rect->GetSize() >= 4)
    {
        GEngine->SetPipScreenRect((*rect)[0], (*rect)[1], (*rect)[2], (*rect)[3]);
    }
    else
    {
        GEngine->SetPipScreenRect(0, 0, 1, 1);
    }
    GEngine->SetPipKeepAlpha(par.FindEntry("pipKeepAlpha") && static_cast<int>(par >> "pipKeepAlpha") != 0);
    GEngine->SetPipMirror(par.FindEntry("pipMirror") && static_cast<int>(par >> "pipMirror") != 0);
    if (const ParamEntry* res = par.FindEntry("pipResolution"); res && res->GetSize() >= 2)
    {
        GEngine->SetPipScreenResolution((*res)[0], (*res)[1]);
    }
    else
    {
        GEngine->SetPipScreenResolution(640, 480);
    }
    if (const ParamEntry* scan = par.FindEntry("pipScanlines"); scan && scan->GetSize() >= 2)
    {
        GEngine->SetPipScanlines((*scan)[0], (*scan)[1]);
    }
    else
    {
        GEngine->SetPipScanlines(60, 0.4f);
    }
    {
        // (black and white by day; through the FLIR its own tint, pipThermalColor)
        const ParamEntry* mono = par.FindEntry("pipMono");
        const ParamEntry* flir = par.FindEntry("thermalOptics");
        const ParamEntry* ownFlir = par.FindEntry("pipThermal");
        const bool thermalNow = (flir && static_cast<int>(*flir) && _thermalMode != 0) ||
                                (ownFlir && static_cast<int>(*ownFlir) != 0);
        GEngine->SetPipMono(mono && static_cast<int>(*mono) != 0 && !thermalNow);
        // (its screen's own colour, the AH-64A's green: pipTint[])
        const ParamEntry* tint = par.FindEntry("pipTint");
        if (tint && tint->GetSize() >= 3 && !thermalNow)
        {
            GEngine->SetPipTint((*tint)[0], (*tint)[1], (*tint)[2]);
        }
        else
        {
            GEngine->SetPipTint(1, 1, 1);
        }
    }
    Matrix4 sight;
    sight.SetPosition(eye + dir * 1.5f);
    // (the PNVS on the airframe: its picture rolls with it, as his view does)
    sight.SetDirectionAndUp(dir, pnvs ? vehicle->DirectionUp() : VUp);
    float fov = 0.15f;
    if (const ParamEntry* entry = par.FindEntry("pipFov"))
    {
        fov = *entry;
    }
    fov /= vehicle->PipZoom();
    if (pnvs)
    {
        fov = 0.364f; // (the PNVS: 40 by 30 degrees)
    }
    // (how far its picture is drawn: pipDrawDistance, the A-10's Maverick 5 km)
    const float PipDrawDistance = par.FindEntry("pipDrawDistance") ? static_cast<float>(par >> "pipDrawDistance") : 2500.0f;
    const float savedObjectsZ = ENGINE_CONFIG.objectsZ;
    const float drawDistance = floatMin(_scene.GetFogMaxRange(), PipDrawDistance);
    ENGINE_CONFIG.objectsZ = floatMin(savedObjectsZ, drawDistance);
    _scene.SetFogMaxRangeOverride(drawDistance);
    camera.SetTransform(sight);
    camera.SetPerspectiveForView(GEngine, 0.5f, drawDistance, fov);
    camera.Adjust(GEngine);
    // the thermal sight's picture, in its last mode
    const ParamEntry* optics = par.FindEntry("thermalOptics");
    int thermal = optics && static_cast<int>(*optics) ? _thermalMode : 0;
    // (its gunner not the player, at night: his thermal sight on, white hot, as
    // any gunner would have it; the owner 11-22, the AH-64s' gunners never used it)
    if (optics && static_cast<int>(*optics) && !thermal && vehicle->GunnerUnit() && vehicle->GunnerUnit() != FocusOn() &&
        _scene.MainLight() && _scene.MainLight()->NightEffect() > 0.3f)
    {
        thermal = 1;
    }
    if (pnvs)
    {
        thermal = 1; // (the PNVS: a FLIR alone, white hot)
    }
    // (a sight of its own always thermal, in that mode: pipThermal, the CITV's)
    if (const ParamEntry* own = par.FindEntry("pipThermal"); own && static_cast<int>(*own) != 0)
    {
        thermal = static_cast<int>(*own);
    }
    if (thermal)
    {
        const LightSun* sun = _scene.MainLight();
        const Color light = sun ? sun->DiffuseNoMoon() + sun->AmbientNoMoon() : Color(1, 1, 1); // (FLIR: moonlight changes nothing)
        const float level = 0.3f * light.R() + 0.59f * light.G() + 0.11f * light.B();
        const float gain = std::clamp(0.55f / std::max(level, 0.01f), 0.3f, 20.0f);
        GEngine->SetThermalGain(Color(gain, gain, gain));
        // (the cockpit screen's own tint, the AH-64A's green: pipThermalColor[];
        // else the sight's)
        Color screen(1, 1, 1);
        const ParamEntry* color = par.FindEntry("pipThermalColor");
        if (pnvs)
        {
            color = nullptr; // (the PNVS: green on the IHADSS, set below)
        }
        if (!color && !pnvs)
        {
            color = par.FindEntry("thermalColor");
        }
        if (color && color->GetSize() >= 3)
        {
            screen = Color((*color)[0], (*color)[1], (*color)[2]);
        }
        if (pnvs)
        {
            screen = Color(0.45f, 1.0f, 0.5f); // (green, as the IHADSS shows it)
        }
        GEngine->SetThermalScreen(screen);
        GEngine->SetThermal(thermal);
        GEngine->UpdateEyeAccommodation();
        _scene.MainLightChanged();
    }
    _scopeSurroundingsPass = true; // (no sights' overlays drawn in it)
    _scene.BeginObjects();
    _scene.SelectActiveLights(nullptr);
    CollectObjectsForDrawing(nullptr);
    _scene.GetLandscape()->Draw(_scene);
    GEngine->EnableReorderQueues(false);
    GEngine->FlushQueues();
    _scene.ObjectsDrawn();
    GEngine->FlushQueues();
    if (thermal)
    {
        GEngine->ApplyThermal();
        GEngine->SetThermalApplied(false);
        GEngine->SetThermal(0);
        GEngine->UpdateEyeAccommodation();
        _scene.MainLightChanged();
    }
    // (the gunner's reticle on it, as his own sight shows it)
    if (!pnvs)
    {
        vehicle->DrawPipReticle();
    }
    GEngine->FlushQueues();
    GEngine->CapturePip();
    _scopeSurroundingsPass = false;
    _scene.SetFogMaxRangeOverride(0);
    ENGINE_CONFIG.objectsZ = savedObjectsZ;
    camera.SetTransform(saved);
    camera.SetPerspectiveForView(GEngine, _drawNear, _scene.GetFogMaxRange(), _drawFov);
    camera.Adjust(GEngine);
    if (mainThermal && GEngine->GetThermal() != mainThermal)
    {
        GEngine->SetThermalGain(mainGain);
        GEngine->SetThermalScreen(mainScreen);
        GEngine->SetThermal(mainThermal);
        GEngine->UpdateEyeAccommodation();
        _scene.MainLightChanged();
    }
}

void World::DrawMfdScreen(EntityAI* vehicle)
{
    Dev::Stutter::Scope timed(Dev::Stutter::Work::Screen);
    GEngine->SetPipScreenRect(0, 0, 1, 1);
    GEngine->SetPipKeepAlpha(false);
    GEngine->SetPipMirror(false);
    GEngine->SetPipScreenResolution(1280, 960);
    GEngine->SetPipScanlines(0, 0); // (drawn, not a TV's picture: clean)
    GEngine->SetPipMono(false);
    GEngine->SetPipTint(1, 1, 1);
    if (!vehicle->ScreensPowered())
    {
        GEngine->BlankPip();
        return;
    }
    GEngine->EnableReorderQueues(false);
    GEngine->FlushQueues();
    vehicle->DrawMfdPages();
    GEngine->FlushQueues();
    GEngine->CapturePip();
}

// A sheet of the island's map, as a period paper map: the sea pale blue,
// its coast darker, the land tinted by its height and shaded from the
// north-west, a brown contour every 50 m (every 250 m bolder), the forests
// green (the forest blocks, and where the trees stand thick), the roads (the
// road net: the main roads red, the asphalt ones orange, both edged dark,
// the tracks a thin dark line),
// the kilometre grid. The sheet `width` metres across, as wide as the box
// is, about (cx, cz).
void World::MakeMapScreenImage(float aspect, float cx, float cz, float width)
{
    const float size = LandSize;
    const float height = width / aspect;
    _mapArea[0] = cx - width * 0.5f;
    _mapArea[2] = cx + width * 0.5f;
    _mapArea[1] = cz + height * 0.5f;
    _mapArea[3] = cz - height * 0.5f;
    const int h = 640, w = std::clamp(static_cast<int>(h * aspect), 64, 2048);
    const float cell = width / w;
    std::vector<float> y(static_cast<size_t>(w) * h);
    auto worldX = [&](float i) { return _mapArea[0] + (i + 0.5f) * width / w; };
    auto worldZ = [&](float j) { return _mapArea[1] - (j + 0.5f) * height / h; };
    for (int j = 0; j < h; j++)
    {
        for (int i = 0; i < w; i++)
        {
            const float x = worldX(i), z = worldZ(j);
            y[static_cast<size_t>(j) * w + i] = x < 0 || z < 0 || x >= size || z >= size ? -50 : GLandscape->SurfaceY(x, z);
        }
    }
    auto at = [&](int i, int j)
    {
        i = std::clamp(i, 0, w - 1);
        j = std::clamp(j, 0, h - 1);
        return y[static_cast<size_t>(j) * w + i];
    };
    // (the forest: the forest blocks' squares and triangles filled, the
    // trees each a little, softened, then where it is half or more)
    const int range = LandRange;
    const float grid = LandGrid;
    std::vector<float> wood(static_cast<size_t>(w) * h, 0.0f);
    {
        auto pixelOf = [&](float x, float z, float& i, float& j)
        {
            i = (x - _mapArea[0]) / width * w - 0.5f;
            j = (_mapArea[1] - z) / height * h - 0.5f;
        };
        auto fillPoly = [&](const float (*p)[2], int n)
        {
            float i0 = 1e9f, i1 = -1e9f, j0 = 1e9f, j1 = -1e9f;
            for (int k = 0; k < n; k++)
            {
                i0 = std::min(i0, p[k][0]), i1 = std::max(i1, p[k][0]);
                j0 = std::min(j0, p[k][1]), j1 = std::max(j1, p[k][1]);
            }
            for (int j = std::max(static_cast<int>(j0), 0); j <= std::min(static_cast<int>(j1) + 1, h - 1); j++)
            {
                for (int i = std::max(static_cast<int>(i0), 0); i <= std::min(static_cast<int>(i1) + 1, w - 1); i++)
                {
                    // (inside a convex polygon: on the same side of every edge)
                    int sign = 0;
                    bool inside = true;
                    for (int k = 0; k < n && inside; k++)
                    {
                        const float* a = p[k];
                        const float* b = p[(k + 1) % n];
                        const float c = (b[0] - a[0]) * (j - a[1]) - (b[1] - a[1]) * (i - a[0]);
                        const int s = c > 0 ? 1 : c < 0 ? -1 : 0;
                        if (s != 0)
                        {
                            inside = sign == 0 || s == sign;
                            sign = s;
                        }
                    }
                    if (inside)
                    {
                        wood[static_cast<size_t>(j) * w + i] = 1;
                    }
                }
            }
        };
        const int gx0 = std::max(static_cast<int>(_mapArea[0] / grid) - 1, 0);
        const int gx1 = std::min(static_cast<int>(_mapArea[2] / grid) + 1, range - 1);
        const int gz0 = std::max(static_cast<int>(_mapArea[3] / grid) - 1, 0);
        const int gz1 = std::min(static_cast<int>(_mapArea[1] / grid) + 1, range - 1);
        for (int gz = gz0; gz <= gz1; gz++)
        {
            for (int gx = gx0; gx <= gx1; gx++)
            {
                const ObjectList& list = GLandscape->GetObjects(gz, gx);
                for (int k = 0; k < list.Size(); k++)
                {
                    const Object* object = list[k];
                    const LODShapeWithShadow* shape = object ? object->GetShape() : nullptr;
                    if (!shape)
                    {
                        continue;
                    }
                    const char* name = shape->Name();
                    const char* base = strrchr(name, '\\');
                    base = base ? base + 1 : name;
                    if (strncmp(base, "les ", 4) == 0 || strncmp(base, "les_", 4) == 0)
                    {
                        // (its footprint: the box's corners; a triangle's the
                        // three about the middle of its own points)
                        const Vector3 mn = shape->Min(), mx = shape->Max();
                        const Vector3 corner[4] = {Vector3(mn.X(), 0, mn.Z()), Vector3(mx.X(), 0, mn.Z()),
                                                   Vector3(mx.X(), 0, mx.Z()), Vector3(mn.X(), 0, mx.Z())};
                        float p[4][2];
                        int n = 4, skip = -1;
                        if (strstr(base, "trojuhelnik"))
                        {
                            const Vector3 mid = shape->BoundingCenter();
                            float far = -1;
                            const Shape* level = shape->NLevels() > 0 ? shape->Level(0) : nullptr;
                            Vector3 avg = VZero;
                            if (level && level->NPos() > 0)
                            {
                                for (int v = 0; v < level->NPos(); v++)
                                {
                                    avg += level->Pos(v);
                                }
                                avg = avg / static_cast<float>(level->NPos());
                            }
                            (void)mid;
                            for (int c = 0; c < 4; c++)
                            {
                                const float d = Square(corner[c].X() - avg.X()) + Square(corner[c].Z() - avg.Z());
                                if (d > far)
                                {
                                    far = d, skip = c;
                                }
                            }
                            n = 3;
                        }
                        int m = 0;
                        for (int c = 0; c < 4; c++)
                        {
                            if (c == skip)
                            {
                                continue;
                            }
                            const Vector3 world = object->PositionModelToWorld(corner[c]);
                            pixelOf(world.X(), world.Z(), p[m][0], p[m][1]);
                            m++;
                        }
                        fillPoly(p, n);
                    }
                    else if (strncmp(base, "str", 3) == 0 || strncmp(base, "oliva", 5) == 0)
                    {
                        float i, j;
                        pixelOf(object->Position().X(), object->Position().Z(), i, j);
                        const int ii = static_cast<int>(std::lround(i)), jj = static_cast<int>(std::lround(j));
                        if (ii >= 0 && jj >= 0 && ii < w && jj < h)
                        {
                            wood[static_cast<size_t>(jj) * w + ii] += 0.45f;
                        }
                    }
                }
            }
        }
        // (softened: a 5 by 5 box)
        std::vector<float> soft(wood.size(), 0.0f);
        for (int j = 0; j < h; j++)
        {
            for (int i = 0; i < w; i++)
            {
                float sum = 0;
                for (int dj = -2; dj <= 2; dj++)
                {
                    for (int di = -2; di <= 2; di++)
                    {
                        const int x = std::clamp(i + di, 0, w - 1), z = std::clamp(j + dj, 0, h - 1);
                        sum += std::min(wood[static_cast<size_t>(z) * w + x], 1.0f);
                    }
                }
                soft[static_cast<size_t>(j) * w + i] = sum / 25;
            }
        }
        wood.swap(soft);
    }
    auto forestAt = [&](int i, int j) { return wood[static_cast<size_t>(j) * w + i]; };
    std::vector<unsigned char> rgba(static_cast<size_t>(w) * h * 4);
    auto put = [&](int i, int j, float r, float g, float b)
    {
        if (i < 0 || j < 0 || i >= w || j >= h)
        {
            return;
        }
        unsigned char* p = &rgba[(static_cast<size_t>(j) * w + i) * 4];
        p[0] = static_cast<unsigned char>(std::clamp(r, 0.0f, 1.0f) * 255);
        p[1] = static_cast<unsigned char>(std::clamp(g, 0.0f, 1.0f) * 255);
        p[2] = static_cast<unsigned char>(std::clamp(b, 0.0f, 1.0f) * 255);
        p[3] = 255;
    };
    for (int j = 0; j < h; j++)
    {
        for (int i = 0; i < w; i++)
        {
            const float e = at(i, j);
            float r, g, b;
            if (e <= 0)
            {
                // (the sea; along the coast darker)
                const bool coast = at(i - 1, j) > 0 || at(i + 1, j) > 0 || at(i, j - 1) > 0 || at(i, j + 1) > 0;
                r = coast ? 0.35f : 0.68f, g = coast ? 0.5f : 0.8f, b = coast ? 0.65f : 0.86f;
            }
            else
            {
                // (low green-cream to high brown, the forest green, shaded)
                const float t = std::clamp(e / 400.0f, 0.0f, 1.0f);
                r = 0.84f + (0.78f - 0.84f) * t, g = 0.87f + (0.66f - 0.87f) * t, b = 0.68f + (0.48f - 0.68f) * t;
                if (forestAt(i, j) >= 0.4f)
                {
                    r = 0.66f, g = 0.83f, b = 0.56f;
                }
                const float dx = (at(i + 1, j) - at(i - 1, j)) / (2 * cell), dz = (at(i, j - 1) - at(i, j + 1)) / (2 * cell);
                const float shade = std::clamp(1.0f + (dx - dz) * 0.35f, 0.7f, 1.15f);
                r *= shade, g *= shade, b *= shade;
                // (contours: where the 50 m step is crossed to the next pixel)
                const int c0 = static_cast<int>(std::floor(e / 50)), c1 = static_cast<int>(std::floor(at(i + 1, j) / 50)),
                          c2 = static_cast<int>(std::floor(at(i, j + 1) / 50));
                if (c0 != c1 || c0 != c2)
                {
                    const int c = std::max({c0, c1, c2});
                    const float k = c % 5 == 0 ? 0.55f : 0.75f;
                    r = r * k + 0.45f * (1 - k), g = g * k + 0.3f * (1 - k), b = b * k + 0.15f * (1 - k);
                }
            }
            put(i, j, r, g, b);
        }
    }
    // the roads: each link's ends joined, as wide as its kind
    auto toPixel = [&](Vector3Par p, float& i, float& j)
    {
        i = (p.X() - _mapArea[0]) / width * w - 0.5f;
        j = (_mapArea[1] - p.Z()) / height * h - 0.5f;
    };
    auto stroke = [&](Vector3Par a, Vector3Par b, float halfWidth, float r, float g, float bl)
    {
        float ax, ay, bx, by;
        toPixel(a, ax, ay);
        toPixel(b, bx, by);
        const int i0 = static_cast<int>(std::floor(std::min(ax, bx) - halfWidth - 1)),
                  i1 = static_cast<int>(std::ceil(std::max(ax, bx) + halfWidth + 1));
        const int j0 = static_cast<int>(std::floor(std::min(ay, by) - halfWidth - 1)),
                  j1 = static_cast<int>(std::ceil(std::max(ay, by) + halfWidth + 1));
        if (i1 < 0 || j1 < 0 || i0 >= w || j0 >= h)
        {
            return;
        }
        const float dx = bx - ax, dy = by - ay, len2 = std::max(dx * dx + dy * dy, 1e-6f);
        for (int j = std::max(j0, 0); j <= std::min(j1, h - 1); j++)
        {
            for (int i = std::max(i0, 0); i <= std::min(i1, w - 1); i++)
            {
                const float t = std::clamp(((i - ax) * dx + (j - ay) * dy) / len2, 0.0f, 1.0f);
                const float px = ax + dx * t - i, py = ay + dy * t - j;
                if (px * px + py * py <= halfWidth * halfWidth)
                {
                    put(i, j, r, g, bl);
                }
            }
        }
    };
    if (GRoadNet)
    {
        // (the fast roads drawn last, over the tracks; each in two passes: dark
        // edges, then its fill)
        for (int pass = 0; pass < 4; pass++)
        {
            for (int zz = 0; zz < range; zz++)
            {
                for (int xx = 0; xx < range; xx++)
                {
                    const RoadList& list = GRoadNet->GetRoadList(xx, zz);
                    for (int k = 0; k < list.Size(); k++)
                    {
                        const RoadLink* link = list[k];
                        if (!link || link->NConnections() < 2)
                        {
                            continue;
                        }
                        const Object* object = link->GetObject();
                        const char* shape = object && object->GetShape() ? object->GetShape()->Name() : "";
                        // (kinds: 0 a track, 1 an asphalt road, 2 a main road)
                        const int kind = strstr(shape, "silnice") || strstr(shape, "kr_sil") ? 2
                                         : strstr(shape, "asf")                               ? 1
                                                                                              : 0;
                        if ((pass == 0) != (kind == 0) || (pass == 2 && kind != 1) || (pass == 3 && kind != 2))
                        {
                            continue;
                        }
                        const Vector3* p = link->PosConnections();
                        const Vector3 c = link->GetCenter();
                        for (int n = 0; n < link->NConnections(); n++)
                        {
                            if (pass == 0)
                            {
                                stroke(c, p[n], 0.7f, 0.3f, 0.22f, 0.15f);
                            }
                            else if (pass == 1)
                            {
                                stroke(c, p[n], kind == 2 ? 2.6f : 2.0f, 0.25f, 0.15f, 0.1f);
                            }
                            else if (pass == 2)
                            {
                                stroke(c, p[n], 1.1f, 0.97f, 0.66f, 0.25f);
                            }
                            else
                            {
                                stroke(c, p[n], 1.7f, 0.88f, 0.25f, 0.15f);
                            }
                        }
                    }
                }
            }
        }
    }
    // the kilometre grid, over all
    for (int j = 0; j < h; j++)
    {
        for (int i = 0; i < w; i++)
        {
            const float gx = std::fmod(worldX(i), 1000.0f), gz = std::fmod(worldZ(j), 1000.0f);
            if ((gx >= 0 && gx < cell) || (gz >= 0 && gz < height / h))
            {
                unsigned char* p = &rgba[(static_cast<size_t>(j) * w + i) * 4];
                p[0] = static_cast<unsigned char>(p[0] * 0.7f);
                p[1] = static_cast<unsigned char>(p[1] * 0.62f);
                p[2] = static_cast<unsigned char>(p[2] * 0.75f);
            }
        }
    }
    GEngine->SetMapScreenImage(w, h, rgba.data());
}

void World::UpdateMapScreen(EntityAI* vehicle, bool show)
{
    const ParamEntry* screen = show && vehicle ? vehicle->GetType()->_par->FindEntry("mapScreen") : nullptr;
    if (!screen || !GLandscape)
    {
        GEngine->ComposeMapScreen(nullptr, nullptr, 0, 0);
        return;
    }
    const ParamEntry& par = *vehicle->GetType()->_par;
    const RString name = *screen;
    if (!_mapScreenTexture || _mapScreenName != name)
    {
        _mapScreenTexture = GlobLoadTexture(RStringB(name));
        _mapScreenName = name;
    }
    float aspect = 1;
    if (const ParamEntry* entry = par.FindEntry("mapScreenAspect"))
    {
        aspect = *entry;
    }
    // the sheet: mapScreenScale metres across (8 km, a 1:50,000 sheet on the
    // box), about the aircraft; once it is near the sheet's edge, the next
    // sheet, about where it is then (its middle on a kilometre)
    float width = 8000;
    if (const ParamEntry* entry = par.FindEntry("mapScreenScale"))
    {
        width = std::max(1000.0f, static_cast<float>(*entry));
    }
    const Vector3 at = vehicle->Position();
    const float height = width / aspect;
    const bool nearEdge = std::fabs(at.X() - _mapSheet[0]) > width * 0.4f || std::fabs(at.Z() - _mapSheet[1]) > height * 0.4f;
    if (_mapImageWorld != RString(Glob.header.worldname) || _mapImageAspect != aspect || _mapImageWidth != width || nearEdge)
    {
        _mapSheet[0] = std::round(at.X() / 1000) * 1000;
        _mapSheet[1] = std::round(at.Z() / 1000) * 1000;
        MakeMapScreenImage(aspect, _mapSheet[0], _mapSheet[1], width);
        _mapImageWorld = Glob.header.worldname;
        _mapImageAspect = aspect;
        _mapImageWidth = width;
    }
    float rect[4] = {0, 0, 1, 1};
    if (const ParamEntry* entry = par.FindEntry("mapScreenUV"); entry && entry->GetSize() >= 4)
    {
        for (int i = 0; i < 4; i++)
        {
            rect[i] = (*entry)[i];
        }
    }
    // (the face's texture running right to left: mapScreenFlip)
    const ParamEntry* flip = par.FindEntry("mapScreenFlip");
    if (flip && static_cast<int>(*flip))
    {
        std::swap(rect[0], rect[2]);
    }
    // a US screen's blue force tracker: NATO symbols for our own (one for each
    // gathering of a kind within 200 m: infantry, armour, aircraft,
    // artillery) and the enemy our side knows of (its intel), the same way
    {
        std::vector<float> marks;
        AICenter* ours = vehicle->GetTargetSide() == TWest ? GetWestCenter() : nullptr;
        if (ours)
        {
            static const EntityType* air = VehicleTypes.New("Air");
            static const EntityType* tank = VehicleTypes.New("Tank");
            auto kindOf = [&](const EntityType* type) -> int
            {
                if (!type)
                {
                    return 0;
                }
                std::string name = static_cast<const char*>(type->GetName());
                for (char& c : name)
                {
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                if (name.find("mortar") != std::string::npos || name.find("m252") != std::string::npos ||
                    name.find("podnos") != std::string::npos || name.find("howitzer") != std::string::npos ||
                    name.find("m198") != std::string::npos || name.find("d30") != std::string::npos)
                {
                    return 3;
                }
                if (air && type->IsKindOf(air))
                {
                    return 2;
                }
                return tank && type->IsKindOf(tank) ? 1 : 0;
            };
            struct Mark
            {
                float x, z;
                int kind, side;
            };
            std::vector<Mark> found;
            auto add = [&](float x, float z, int kind, int side)
            {
                for (const Mark& m : found)
                {
                    if (m.kind == kind && m.side == side && Square(m.x - x) + Square(m.z - z) < Square(200.0f))
                    {
                        return;
                    }
                }
                found.push_back({x, z, kind, side});
            };
            std::vector<const EntityAI*> seen;
            for (int g = 0; g < ours->NGroups(); g++)
            {
                const AIGroup* group = ours->GetGroup(g);
                for (int i = 1; group && i <= MAX_UNITS_PER_GROUP; i++)
                {
                    const AIUnit* unit = group->UnitWithID(i);
                    const EntityAI* in = unit ? unit->GetVehicle() : nullptr;
                    if (!in || in == vehicle || in->IsDammageDestroyed() || std::find(seen.begin(), seen.end(), in) != seen.end())
                    {
                        continue;
                    }
                    seen.push_back(in);
                    add(in->Position().X(), in->Position().Z(), kindOf(in->GetType()), 0);
                }
            }
            for (int t = 0; t < ours->NTargets(); t++)
            {
                const AITargetInfo& info = ours->GetTarget(t);
                if (info._destroyed || info._vanished || !ours->IsEnemy(info._side))
                {
                    continue;
                }
                add(info._pos.X(), info._pos.Z(), kindOf(info._type), 1);
            }
            for (const Mark& m : found)
            {
                const float mu = (m.x - _mapArea[0]) / (_mapArea[2] - _mapArea[0]);
                const float mv = (m.z - _mapArea[1]) / (_mapArea[3] - _mapArea[1]);
                if (mu < 0 || mv < 0 || mu > 1 || mv > 1 || marks.size() >= 4 * 32)
                {
                    continue;
                }
                marks.insert(marks.end(), {mu, mv, static_cast<float>(m.kind), static_cast<float>(m.side)});
            }
        }
        // (the target locked, the Longbow's radar Hellfire's or the sight held
        // on it: a box round it, the owner 11-22)
        {
            const EntityAI* locked = vehicle->SightTarget();
            if (!locked)
            {
                const Target* t = vehicle->GetFireTarget();
                locked = t ? t->idExact.GetLink() : nullptr;
            }
            if (locked && _mapArea[2] > _mapArea[0] && _mapArea[3] > _mapArea[1])
            {
                const float mu = (locked->Position().X() - _mapArea[0]) / (_mapArea[2] - _mapArea[0]);
                const float mv = (locked->Position().Z() - _mapArea[1]) / (_mapArea[3] - _mapArea[1]);
                if (mu >= 0 && mv >= 0 && mu <= 1 && mv <= 1)
                {
                    if (marks.size() >= 4 * 32)
                    {
                        marks.resize(4 * 31);
                    }
                    marks.insert(marks.end(), {mu, mv, 0.0f, 2.0f});
                }
            }
        }
        GEngine->SetMapMarks(marks.data(), static_cast<int>(marks.size() / 4));
    }
    const Vector3 pos = vehicle->Position();
    const float u = std::clamp((pos.X() - _mapArea[0]) / (_mapArea[2] - _mapArea[0]), 0.0f, 1.0f);
    const float v = std::clamp((pos.Z() - _mapArea[1]) / (_mapArea[3] - _mapArea[1]), 0.0f, 1.0f);
    // (a heading-up moving map, the AH-64D's: mapScreenHeadingUp)
    const ParamEntry* headingUp = par.FindEntry("mapScreenHeadingUp");
    const Vector3 facing = vehicle->Direction();
    GEngine->ComposeMapScreen(_mapScreenTexture.GetRef(), rect, u, v, std::atan2(facing.X(), facing.Z()),
                              headingUp && static_cast<int>(*headingUp) != 0, !vehicle->ScreensPowered());
}

// The view's shake. The player's own weapons, as hard as they hit: in a
// vehicle all of them (a machine gun's rounds a tremor, a 30 mm a jolt,
// rockets and missiles leaving the rails more), on foot his launchers and
// grenades (the rifles have their recoil).
void World::ShakeFromShot(const EntityAI* shooter, const AmmoType* ammo)
{
    // (and the cloth round a tank's or a howitzer's gun, a mounted machine gun: pushed by its muzzle blast)
    if (shooter && ammo && !dyn_cast<const Person>(shooter))
    {
        const bool big = ammo->_simulation != AmmoShotBullet && ammo->hit >= 100;
        if (big || ammo->_simulation == AmmoShotBullet || ammo->_simulation == AmmoShotShell)
        {
            AirMoves::NoteShot(shooter, shooter->Position() + VUp * 1.5f + shooter->Direction() * (big ? 4.0f : 1.0f), big,
                               Glob.time.toFloat());
        }
    }
    if (!shooter || !ammo || shooter != CameraOn())
    {
        return;
    }
    const bool onFoot = dyn_cast<const Person>(shooter) != nullptr;
    if (onFoot && (ammo->_simulation == AmmoShotBullet || ammo->_simulation == AmmoShotStroke))
    {
        return;
    }
    if (ammo->_simulation == AmmoShotLaser || ammo->_simulation == AmmoShotSmoke ||
        ammo->_simulation == AmmoShotIlluminating)
    {
        return;
    }
    const float hit = std::max(ammo->hit, onFoot ? 150.0f : 0.0f);
    const float amount = std::min(0.0012f * std::sqrt(std::max(hit, 0.0f)), 0.016f);
    // (a machine gun's or cannon's rounds: a steady tremble while it fires, as
    // strong as one round's, not piling up shot on shot: the Vulcan's)
    if (ammo->_simulation == AmmoShotBullet)
    {
        // (a heavy machine gun, 12.7 mm and up, mounted: shaking his view
        // as it hammers, the owner 11-22: the HMMWV M2's did not)
        _shake = std::max(_shake, amount * (ammo->hit >= 12 ? 0.8f : 0.2f));
        return;
    }
    AddShake(amount);
}

// An explosion's: as strong as its blast (indirectHit over its range), less
// as it is farther from the camera.
void World::ShakeFromExplosion(Vector3Par pos, const AmmoType* ammo)
{
    if (!ammo || !_scene.GetCamera())
    {
        return;
    }
    const float energy = ammo->indirectHit * ammo->indirectHitRange;
    if (energy < 5)
    {
        return;
    }
    AirMoves::NoteExplosion(pos, energy, ammo->indirectHitRange, Glob.time.toFloat());
    const float d = pos.Distance(_scene.GetCamera()->Position());
    const float reach = 10 + 2 * ammo->indirectHitRange;
    // (the bushes and trees round it thrown back, springing upright again)
    GEngine->AddVegetationBlast(pos.X(), pos.Y(), pos.Z(), 4 + 1.5f * ammo->indirectHitRange,
                                std::min(0.04f * std::sqrt(energy), 2.5f), Glob.time.toFloat());
    const float amount = 0.004f * std::sqrt(energy) / (1 + Square(d / reach));
    if (amount > 0.0005f)
    {
        AddShake(amount);
    }
}

void World::AddShake(float amount)
{
    _shake = std::min(_shake + amount, 0.025f);
}

// The player sees from the camera: it is on him, or on the vehicle he is in.
static bool PlayerLooksFromCamera(Person* person)
{
    AIUnit* unit = person ? person->Brain() : nullptr;
    Object* camera = GWorld->CameraOn();
    return person && camera && (camera == person || (unit && camera == unit->GetVehicle()));
}

void World::Simulate(float deltaT, bool& enableDraw)
{
    // Frame-phase profiler ??? feeds the dev panel Perf tab and triPerfStats.
    Dev::FrameProfiler& perf = Dev::GFrameProfiler();
    perf.BeginFrame();
    float noAccDeltaT = deltaT;
    UpdateInputContext();
    auto& input = InputSubsystem::Instance();

    // Viewer-mode controls run BEFORE the rest of the simulation step
    // so the viewer can consume scancodes (Esc, F5, Space, R, O, ?)
    // before any game-side handler sees them.  No-op outside viewer mode.
    TickViewerControls(deltaT);

    OLink<Object> cameraVehicle = _cameraOn;
    OLink<Entity> camVehicle = dyn_cast<Entity, Object>(cameraVehicle);
    OLink<EntityAI> camAI = dyn_cast<EntityAI, Entity>(camVehicle);
    OLink<Person> person = FocusOn() ? FocusOn()->GetPerson() : nullptr;

    if (input.CheatActivated() == CheatCrash)
    {
        input.CheatServed();
        volatile int a = *(int*)nullptr;
        (void)a;
    }

    if (_editor)
    {
#if _ENABLE_CHEATS
        if (input.GetCheat1ToDo(SDL_SCANCODE_C))
        {
            AbstractOptionsUI* CreateDebugConsole();
            if (!_options)
                _options = CreateDebugConsole();
        }
#endif
    }
    else
    {
        ProcessNetwork();

#if _ENABLE_CHEATS
        if (input.GetCheat1ToDo(SDL_SCANCODE_R))
        {
            USER_CONFIG.easyMode = !USER_CONFIG.easyMode;
            Foundation::GlobalShowMessage(500, "%s", USER_CONFIG.easyMode ? "Cadet" : "Veteran");
        }
        if (input.GetCheat2ToDo(SDL_SCANCODE_Z))
        {
            ENGINE_CONFIG.super = !ENGINE_CONFIG.super;
            Foundation::GlobalShowMessage(500, "Immortality %s", ENGINE_CONFIG.super ? "On" : "Off");
        }
        if (input.GetCheat1ToDo(SDL_SCANCODE_M))
        {
            showCinemaBorder = !showCinemaBorder;
        }
        if (input.GetCheat2ToDo(SDL_SCANCODE_SLASH))
        {
            void ExportOperMaps(RString prefix);
            ExportOperMaps(Glob.header.worldname);
        }
#endif

        if (_mode == GModeNetware)
        {
            if (AppConfig::Instance().IsSimulateMode())
                _acceleratedTime = (float)AppConfig::Instance().GetTimeScale();
            else
                _acceleratedTime = 1;
        }
        else
#if !_ENABLE_CHEATS
            if (!_cameraEffect)
#endif
        {
            if (input.GetActionToDo(UATimeInc))
            {
                _acceleratedTime *= 2;
                saturate(_acceleratedTime, kTimeAccMin, kTimeAccMax);
                Foundation::GlobalShowMessage(1000, LocalizeString(IDS_TIME_ACC_FORMAT), _acceleratedTime);
                // SetActiveChannels();
            }
            if (input.GetActionToDo(UATimeDec))
            {
                _acceleratedTime *= 0.5;
                input.ConsumeKeyPress(SDL_SCANCODE_PAGEDOWN);
                saturate(_acceleratedTime, kTimeAccMin, kTimeAccMax);
                Foundation::GlobalShowMessage(1000, LocalizeString(IDS_TIME_ACC_FORMAT), _acceleratedTime);
                // SetActiveChannels();
            }
        }
        deltaT *= _acceleratedTime;
    }

    if (input.CheatActivated() == CheatGodMode)
    {
        if (_mode != GModeNetware)
            Dev::DebugCheats::Cmd_God::SetActive(true);
        input.CheatServed();
    }

    if (input.CheatActivated() == CheatSaveGame)
    {
        if (_mode != GModeNetware)
        {
            RString name = GetSaveDirectory() + RString("save.fps");
            GWorld->SaveBin(name, IDS_SAVE_GAME);
        }
        input.CheatServed();
    }
#if _ENABLE_CHEATS
    if (input.GetCheat1ToDo(SDL_SCANCODE_P))
    {
        _enableSimulation = !_enableSimulation;
    }
    if (input.GetCheat1ToDo(SDL_SCANCODE_S))
    {
        RString dir = GetTmpSaveDirectory();
        char filename[256];
        for (int i = 1; i <= 99999; i++)
        {
            snprintf(filename, sizeof(filename), "%sTMP%05d.fps", (const char*)dir, i);
            if (!QIFStream::FileExists(filename))
            {
                SaveBin(filename, IDS_SAVE_GAME);
                break;
            }
        }
    }
    if (input.GetCheat1ToDo(SDL_SCANCODE_L))
    {
        RString dir = GetTmpSaveDirectory();
        char filename[256];
        snprintf(filename, sizeof(filename), "%sTMP%05d.fps", (const char*)dir, 1);
        if (QIFStream::FileExists(filename))
        {
            // some binary save exist
            for (int i = 1; i <= 99999; i++)
            {
                snprintf(filename, sizeof(filename), "%sTMP%05d.fps", (const char*)dir, i);
                if (!QIFStream::FileExists(filename))
                {
                    if (i > 1)
                    {
                        snprintf(filename, sizeof(filename), "%sTMP%05d.fps", (const char*)dir, i - 1);
                        LoadBin(filename, IDS_LOAD_GAME);
                    }
                    break;
                }
            }
        }
        else
        {
            for (int i = 1; i <= 99999; i++)
            {
                snprintf(filename, sizeof(filename), "%sTMP%05d.sqg", (const char*)dir, i);
                if (!QIFStream::FileExists(filename))
                {
                    if (i > 1)
                    {
                        snprintf(filename, sizeof(filename), "%sTMP%05d.sqg", (const char*)dir, i - 1);
                        Load(filename, IDS_LOAD_GAME);
                    }
                    break;
                }
            }
        }
    }
    if (input.GetCheat2ToDo(SDL_SCANCODE_B))
    {
        DebugOperMapTrouble();
    }
    if (input.GetCheat2ToDo(SDL_SCANCODE_M))
    {
        DebugOperMap();
    }
    if (input.GetCheat2ToDo(SDL_SCANCODE_X))
    {
        EntityAI* veh = dyn_cast<EntityAI>(CameraOn());
        AIUnit* unit = veh ? veh->PilotUnit() : nullptr;
        DebugOperMap(unit);
    }
    if (input.GetCheat2ToDo(SDL_SCANCODE_PERIOD))
    {
        Pars.SaveBin("bin\\config.bin");
        Res.SaveBin("bin\\resource.bin");
    }
    if (input.GetCheat2ToDo(SDL_SCANCODE_BACKSLASH))
    {
        forceControlsPaused = !forceControlsPaused;
        if (forceControlsPaused)
            GEngine->ShowMessage(500, "controls paused on");
        else
            GEngine->ShowMessage(500, "controls paused off");
    }
    const static int cheatVar[] = {SDL_SCANCODE_0, SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4,
                                   SDL_SCANCODE_5, SDL_SCANCODE_6, SDL_SCANCODE_7, SDL_SCANCODE_8, SDL_SCANCODE_9};
    for (int i = 0; i < sizeof(cheatVar) / sizeof(*cheatVar); i++)
    {
        if (input.GetCheat1ToDo(cheatVar[i]))
        {
            char varName[64];
            snprintf(varName, sizeof(varName), "cheat%d", i);
            GetGameState()->VarSet(varName, true, false);
            break;
        }
    }
#endif

    Glob.uiTime += noAccDeltaT;
    if (IsSimulationEnabled())
    {
        Glob.time += deltaT;
    }

    // multiplayer chat control
    if (GetNetworkManager().GetGameState() >= NGSCreate &&
        Poseidon::ShouldHandleMultiplayerChatShortcut(_chat != nullptr))
    {
        if (IsPlayerDead())
        {
            if (ActualChatChannel() != CCGlobal)
            {
                SetChatChannel(CCGlobal);
                if (_channel)
                {
                    _channel->ResetHUD();
                }
                if (_voiceChat)
                {
                    _voiceChat->ResetHUD();
                }
                OnChannelChanged();
            }
        }
        else
        {
            if (input.GetActionToDo(UAPrevChannel, true, false))
            {
                PrevChatChannel();
                if (_channel)
                {
                    _channel->ResetHUD();
                }
                if (_voiceChat)
                {
                    _voiceChat->ResetHUD();
                }
                OnChannelChanged();
            }

            if (input.GetActionToDo(UANextChannel, true, false))
            {
                NextChatChannel();
                if (_channel)
                {
                    _channel->ResetHUD();
                }
                if (_voiceChat)
                {
                    _voiceChat->ResetHUD();
                }
                OnChannelChanged();
            }
        }

        HandleVoiceChatShortcuts();
    }

    if (_chat || _voiceChat || _channelChanged >= Glob.uiTime - 3.0f)
    {
        if (!_channel)
        {
            _channel = CreateChannelUI();
        }
    }
    else
    {
        if (_channel)
        {
            _channel = nullptr;
        }
    }

    DisplayMap* map = static_cast<DisplayMap*>((AbstractOptionsUI*)_map);
    _showCompass = map && map->IsShownCompass() && input.GetAction(UACompass) > 0;
    _showWatch = map && map->IsShownWatch() && input.GetAction(UAWatch) > 0;

    bool enableOptics = false;
    bool forceOptics = false;

    if (camAI && !_cameraEffect)
    {
        if (!camAI->DisableWeapons())
        {
            if (person)
            {
                enableOptics = camAI->GetOpticsModel(person) != nullptr;
                forceOptics = camAI->GetForceOptics(person);
            }
        }
    }

    bool isNV = GEngine->GetNightVision();
    bool enableNV = false;
    bool wantNV = false;
    if (person)
    {
        enableNV = person->IsNVEnabled();
        wantNV = person->IsNVWanted();
        // a weapon's night sight (the M240's AN/PVS-4): night vision while
        // aiming through it, goggles or not
        const Man* man = dynamic_cast<const Man*>(person.GetLink());
        const WeaponType* weapon = man ? man->GetCurrentWeaponType() : nullptr;
        const ParamEntry* nightSight = weapon ? weapon->_parClass->FindEntry("opticsNightVision") : nullptr;
        const bool aiming = _camType == CamGunner && CameraOn() == person;
        if (nightSight && static_cast<int>(*nightSight) && aiming)
        {
            enableNV = wantNV = true;
        }
        else if (aiming && weapon)
        {
            // the goggles don't fit an eye to iron sights or a scope's eyepiece:
            // aimed through either, they're off (on again with the weapon
            // lowered); a red dot (opticsGoggles) is aimed through them
            const ParamEntry* goggles = weapon->_parClass->FindEntry("opticsGoggles");
            if (!goggles || !static_cast<int>(*goggles))
            {
                wantNV = false;
            }
        }
        _nvSightOnly = nightSight && static_cast<int>(*nightSight) && aiming;
    }
    else
    {
        _nvSightOnly = false;
    }
    // On foot the zoom button tapped puts him on his sights or off them, and held
    // zooms (the owner 12-14). Not with the binoculars, nor a launcher that locks on:
    // there it is as it was.
    bool zoomTapped = false, zoomTaps = false;
    if (const Man* man = FocusOn() ? dynamic_cast<const Man*>(FocusOn()->GetVehicle()) : nullptr)
    {
        const int slot = man->SelectedWeapon();
        const MuzzleType* muzzle = slot >= 0 && slot < man->NMagazineSlots() ? man->GetMagazineSlot(slot)._muzzle : nullptr;
        const bool locks = muzzle && (muzzle->_canBeLocked == 2 ||
                                      (muzzle->_canBeLocked == 1 && USER_CONFIG.IsEnabled(DTAutoGuideAT)));
        zoomTaps = muzzle && !locks && !man->BinocularSelected();
    }
    {
        // (the order menu open: the right button held looks round, no sight, no zoom; the owner 12-31)
        const bool allowed = zoomTaps && !_cameraEffect && IsSimulationEnabled() && !HasMap() && !QuickCommand::IsOpen();
        zoomTapped = _zoomKey.Update(input.GetAction(UALockTarget) > 0, input.GetActionToDo(UALockTarget, false), allowed,
                                     Glob.uiTime - _zoomKeyTime);
        _zoomKeyTime = Glob.uiTime;
    }
    const bool zoomHeld = !QuickCommand::IsOpen() && (zoomTaps ? _zoomKey.Held() : input.GetAction(UALockTarget) > 0);

    if (!_cameraEffect && IsSimulationEnabled())
    {
        // Ghost Recon squad keys: take over another soldier, select a fire team
        Squad::Update();
        if (!HasMap() || _map->IsTopmost())
        {
            if (input.GetActionToDo(UAPersonView))
            {
                if (_cameraExternal)
                {
                    if (_camTypeMain == CamExternal && !_showMap)
                    {
                        _cameraExternal = false;
                        _camTypeMain = CamInternal;
                    }
                    else
                    {
                        _camTypeMain = CamExternal;
                    }
                }
                else
                {
                    if (_camTypeMain == CamInternal && !_showMap)
                    {
                        _cameraExternal = true;
                        _camTypeMain = CamExternal;
                    }
                    else
                    {
                        _camTypeMain = CamInternal;
                    }
                }
                _showMap = false;
            }
            // (the AH-64's pilot: the optics key his helmet sight's symbology,
            // over his own view, not a sight to look through: config pilotIhadss)
            const EntityAI* flown = FocusOn() ? FocusOn()->GetVehicle() : nullptr;
            const ParamEntry* ihadss = flown ? flown->GetType()->_par->FindEntry("pilotIhadss") : nullptr;
            // (and its gunner, his own helmet sight and its thermal picture in its box,
            // looking out of his cockpit, not through the TADS; the owner 11-28)
            const bool ihadssPilot = ihadss && static_cast<int>(*ihadss) > 0 &&
                                     (flown->PilotUnit() == FocusOn() || flown->GunnerUnit() == FocusOn());
            _ihadssPilot = ihadssPilot;
            if (!ihadssPilot)
            {
                _ihadss = false;
                _pnvs = false;
            }
            // (test: GP_TEST_PNVS=<seconds>, the PNVS switched on then, once)
            static bool pnvsTested = false;
            if (const char* at = std::getenv("GP_TEST_PNVS");
                at && ihadssPilot && !pnvsTested && Glob.time.toFloat() > std::atof(at))
            {
                pnvsTested = true;
                TogglePnvs();
            }
            // (its PNVS turret shot away: no picture to put on; the owner 11-25)
            if (const Transport* pnvsOf = dynamic_cast<const Transport*>(flown); pnvsOf && pnvsOf->PilotSightBroken())
            {
                _pnvs = false;
            }
            // (the gunner's optics key his TADS sight still: his helmet sight on with his PNVS)
            if (ihadssPilot && flown->PilotUnit() == FocusOn() && input.GetActionToDo(UAOptics))
            {
                _ihadss = !_ihadss;
                _camTypeMain = _cameraExternal ? CamExternal : CamInternal;
                _showMap = false;
            }
            // (a jet's pilot, no sight to look through: the optics key locks, as
            // the lights key does; config pilotSightLockOnOptics, the A-10's and
            // Su-25's; the owner 11-24)
            else if (const ParamEntry* lockKey = flown ? flown->GetType()->_par->FindEntry("pilotSightLockOnOptics") : nullptr;
                     lockKey && static_cast<int>(*lockKey) && flown->PilotUnit() == FocusOn() &&
                     input.GetActionToDo(UAOptics))
            {
                if (Transport* jet = dynamic_cast<Transport*>(const_cast<EntityAI*>(flown)))
                {
                    jet->PilotSightLock();
                }
            }
            else if (input.GetActionToDo(UAOptics) || zoomTapped)
            {
                if (_camTypeMain == CamGunner && !_showMap)
                {
                    if (_cameraExternal)
                    {
                        _camTypeMain = CamExternal;
                    }
                    else
                    {
                        _camTypeMain = CamInternal;
                    }
                }
                else
                {
                    _camTypeMain = CamGunner;
                }
                _showMap = false;
            }
            // (tests: GP_TEST_SIGHTVIEW=<s>: into the sight's view from then, as the optics key would)
            if (const char* at = std::getenv("GP_TEST_SIGHTVIEW"); at && Glob.time.toFloat() > std::atof(at) && !_showMap)
            {
                _camTypeMain = CamGunner;
            }
            if (input.GetActionToDo(UATacticalView))
            {
                if (_camTypeMain == CamGroup && !_showMap)
                {
                    if (_cameraExternal)
                    {
                        _camTypeMain = CamExternal;
                    }
                    else
                    {
                        _camTypeMain = CamInternal;
                    }
                }
                else if (FocusOn() && FocusOn()->IsGroupLeader() && FocusOn()->GetGroup()->NUnits() > 1)
                {
                    _camTypeMain = CamGroup;
                    if (UI())
                    {
                        UI()->ShowMe();
                    }
                }
                _showMap = false;
            }
            if (input.GetActionToDo(UAMap))
            {
                if (_showMap)
                {
                    _showMap = false;
                }
                else
                {
                    if (_map)
                    {
                        _map->ResetHUD();
                    }
                    _showMap = true;
                }
            }
        }
    }
    if (_cameraEffect)
    {
        _showMap = false;
    }
    // reloading takes the rifle off the eye: out of the sights (he aims again
    // himself once the new magazine is in)
    if (const Man* man = person ? dynamic_cast<const Man*>(person.GetLink()) : nullptr;
        man && _camTypeMain == CamGunner && (man->IsActionInProgress(MFReload) || man->ClearingStoppage()))
    {
        _camTypeMain = _cameraExternal ? CamExternal : CamInternal;
    }

    bool enableExternal = USER_CONFIG.IsEnabled(DT3rdPersonView);
    if (!enableExternal)
    {
        _cameraExternal = false;
        if (_camTypeMain == CamExternal)
        {
            _camTypeMain = CamInternal;
        }
    }

    bool forcedZoom = false;
    if (FocusOn())
    {
#if _ENABLE_CHEATS
        static bool enableAnyCamera = false;
        if (input.GetCheat2ToDo(SDL_SCANCODE_P))
        {
            enableAnyCamera = !enableAnyCamera;
        }
        if (enableAnyCamera)
        {
            _camTypeMain = CamGroup;
            goto CameraOK;
        }
#endif
        if (_camTypeMain == CamGroup)
        {
            if (FocusOn()->IsGroupLeader() && FocusOn()->GetGroup()->NUnits() > 1 && enableExternal)
            {
                goto CameraOK;
            }
            else if (_cameraExternal)
            {
                _camTypeMain = CamExternal;
            }
            else
            {
                _camTypeMain = CamInternal;
            }
        }
        // _camTypeMain != CamGroup

    CameraOK:

        _camType = _camTypeMain;
        if (_camType == CamGunner)
        {
            if (enableOptics)
            {
            }
            else if (_cameraExternal)
            {
                _camType = CamExternal;
            }
            else
            {
                _camType = CamInternal;
            }
        }
        // _camType != CamGunner
        if ((_camType == CamInternal || _camType == CamExternal) && forceOptics)
        {
            _camType = CamGunner;
        }
        // to his sights on foot: his eye part of the way to the weapon first
        bool raising = false;
        {
            Man* onFoot = dynamic_cast<Man*>(FocusOn()->GetVehicle());
            const bool toSights = _camType == CamGunner;
            const bool eased = onFoot && onFoot == _sightsOf && onFoot == CameraOn() && !forceOptics && !_cameraExternal &&
                               !_showMap && !_cameraEffect && (toSights || _camType == CamInternal);
            _sightsOf = onFoot;
            raising = !_sights.Update(toSights, eased, noAccDeltaT) && toSights;
            if (raising)
            {
                _camType = CamInternal;
            }
            if (onFoot)
            {
                onFoot->EaseToSights(_sights.Share());
            }
            // (plain sights always unzoomed at first: the field was kept from the
            // last time he used them, zoomed in if he left them so)
            const int slot = onFoot ? onFoot->SelectedWeapon() : -1;
            const MuzzleType* muzzle =
                slot >= 0 && slot < onFoot->NMagazineSlots() ? onFoot->GetMagazineSlot(slot)._muzzle : nullptr;
            if (_sights.Entered() && muzzle && muzzle->_opticsZoomMin > WeaponHandling::ScopeZoomMax &&
                !onFoot->BinocularSelected())
            {
                _camFOV[CamGunner] = _camFOVWanted[CamGunner] = muzzle->_opticsZoomMax;
            }
        }
        // (the goggles on, his own eye: on his sights or off them behind a fade to black and
        // back, the view switched in the dark, whatever the sight; the owner 12-27)
        {
            Man* onFoot = dynamic_cast<Man*>(FocusOn()->GetVehicle());
            const bool wanted = _camType == CamGunner;
            const float now = Glob.uiTime.toFloat();
            const bool goggles = onFoot && onFoot == CameraOn() && onFoot->IsNVWanted() && !_cameraExternal &&
                                 !_showMap && !_cameraEffect && (wanted || _camType == CamInternal);
            if (_adsFadeAt >= 0 && now - _adsFadeAt >= NvFadeInFrom + NvFadeIn)
            {
                _adsFadeAt = -1;
            }
            if (!goggles)
            {
                _adsShown = wanted;
                _adsFadeAt = -1;
            }
            else if (wanted != _adsShown)
            {
                if (_adsFadeAt < 0 || _adsSwitched)
                {
                    _adsFadeAt = now;
                    _adsSwitched = false;
                }
                if (now - _adsFadeAt >= NvSwitch)
                {
                    _adsShown = wanted;
                    _adsSwitched = true;
                }
                else
                {
                    _camType = _adsShown ? CamGunner : CamInternal;
                }
            }
            else if (_adsFadeAt >= 0 && !_adsSwitched)
            {
                _adsFadeAt = -1; // (changed his mind before the switch: no fade)
            }
        }
        if (zoomHeld && !raising && (_camType == CamInternal || _camType == CamExternal))
        {
            EntityAI* veh = FocusOn()->GetVehicle();
            PoseidonAssert(veh);
            int curWeapon = veh->SelectedWeapon();
            bool allowZoom = true;
            if (curWeapon >= 0 && curWeapon < veh->NMagazineSlots())
            {
                const MagazineSlot& slot = veh->GetMagazineSlot(curWeapon);
                const MuzzleType* muzzle = slot._muzzle;
                bool canLock =
                    muzzle->_canBeLocked == 2 || muzzle->_canBeLocked == 1 && USER_CONFIG.IsEnabled(DTAutoGuideAT);
                if (canLock)
                {
                    allowZoom = false;
                }
            }
            if (allowZoom)
            {
                // zoom in
                forcedZoom = true;
            }
        }
    }
    else
    {
        if (_cameraExternal)
        {
            _camTypeMain = CamExternal;
        }
        else
        {
            _camTypeMain = CamInternal;
        }
        _camType = _camTypeMain;
        if (input.GetAction(UALockTarget) && !QuickCommand::IsOpen() && (_camType == CamInternal || _camType == CamExternal))
        {
            // zoom in
            forcedZoom = true;
        }
    }

    // (a cutscene's camera is not seen through the player's goggles)
    // (and only looked through: not from outside him, on foot or in a vehicle)
    const bool firstPerson = _camType == CamInternal || _camType == CamGunner;
    if (!IsSimulationEnabled() || _showMap || !enableNV || _cameraEffect || !firstPerson)
    {
        wantNV = false;
    }

    {
        // The goggles: the West's AN/PVS-7B (third generation: more gain, a
        // whiter green, little noise); everyone else's older second-generation
        // tubes, the stock look.
        const bool gen3 = person && person->GetTargetSide() == TWest;
        // Looked through (first person: the goggles' round view, a night
        // sight's scope), the image is drawn monochrome on the phosphor's green
        // (the scope pass's shader), whatever colour the lights are: the gain
        // here is neutral, brighter the darker it is, so day or night the
        // view is a bright green picture.
        const bool lookedThrough = person && firstPerson && PlayerLooksFromCamera(person);
        if (lookedThrough)
        {
            const LightSun* sun = _scene.MainLight();
            // Moonlight: the tube's gain follows only half of it, so a moonlit night shows
            // brighter and clearer than a moonless one (lit ground stands out of its shadows).
            const Color light = sun ? (sun->DiffuseNoMoon() + sun->AmbientNoMoon()) * 0.5f + (sun->Diffuse() + sun->Ambient()) * 0.5f : Color(1, 1, 1);
            const float level = 0.3f * light.R() + 0.59f * light.G() + 0.11f * light.B();
            // Unlit ground comes to about NightVisionHeadroom of full: lighting is capped
            // at 1, so more gain would leave what a flare, headlight or street lamp
            // lights no brighter than the rest. The goggles' shader brings the picture
            // back up by the same factor (ScopeWarp's tube gain).
            // (his own set's most gain and phosphor, through the goggles: CfgNVGoggles)
            const Man* wearer = _nvSightOnly ? nullptr : dynamic_cast<const Man*>(person.GetLink());
            const ManType::NvgLook* look = wearer && wearer->Type()->_nvgLook.valid ? &wearer->Type()->_nvgLook : nullptr;
            const float maxGain = look ? look->gain : gen3 ? 18.0f : 12.0f;
            const float gain = std::clamp(0.95f / std::max(level, 0.01f), 0.75f, maxGain) * NightVisionHeadroom;
            GEngine->SetNightVisionTint(Color(gain, gain, gain));
            GEngine->SetNightVisionScreen(look ? look->screen : gen3 ? Color(0.55f, 1.0f, 0.42f) : Color(0.3f, 1.0f, 0.18f));
        }
        else
        {
            GEngine->SetNightVisionTint(gen3 ? Color(1.3f, 13.0f, 2.4f) : Color(0, 8.0f, 0));
            GEngine->SetNightVisionScreen(gen3 ? Color(0.55f, 1.0f, 0.42f) : Color(0.3f, 1.0f, 0.18f));
        }
        // FLIR: through a vehicle's thermal sight (config thermalOptics, its
        // screen thermalColor[]), the night vision key going off, white hot,
        // black hot. Lit the same day or night (the gain), drawn in grey.
        {
            const ParamEntry* par = camAI && person && camAI != person ? static_cast<const ParamEntry*>(camAI->GetType()->_par) : nullptr;
            const ParamEntry* optics = par ? par->FindEntry("thermalOptics") : nullptr;
            _thermalAvailable = optics && static_cast<int>(*optics) && _camType == CamGunner && !_showMap &&
                                !_cameraEffect && IsSimulationEnabled();
            // (through the M1's GAS, his backup: by day only, 8x, no zoom)
            const Transport* gasOf = dynamic_cast<const Transport*>(camAI.GetLink());
            if (gasOf && _camType == CamGunner && gasOf->BackupSight(person) == 2)
            {
                _thermalAvailable = false;
                _camFOV[CamGunner] = _camFOVWanted[CamGunner] = EffectTuning::AuxSightFov;
            }
            // (the commander's sight no FLIR of its own: commanderThermal=0, the M1A1's
            // binoculars, which he can put the goggles to)
            if (gasOf && person && person == gasOf->Commander() && par)
            {
                if (const ParamEntry* own = par->FindEntry("commanderThermal"); own && !static_cast<int>(*own))
                    _thermalAvailable = false;
            }
            // (his sight shot away, the OH-58's mast sight, the AH-64's TADS: no
            // thermal picture either; the owner 11-25)
            if (gasOf && person && gasOf->SightDestroyed(person))
            {
                _thermalAvailable = false;
            }
            if (const char* forced = std::getenv("GP_TEST_THERMAL"))
            {
                _thermalMode = std::atoi(forced); // (tests: the mode, not the key)
            }
            // (the AH-64's pilot's PNVS: its picture in its box on his helmet's sight
            // only, not his whole view; the owner 11-27)
            const bool pnvsView = false;
            const int thermal = _thermalAvailable ? _thermalMode : 0;
            if (thermal)
            {
                wantNV = false;
                const LightSun* sun = _scene.MainLight();
                const Color light = sun ? sun->DiffuseNoMoon() + sun->AmbientNoMoon() : Color(1, 1, 1); // (FLIR: moonlight changes nothing)
                const float level = 0.3f * light.R() + 0.59f * light.G() + 0.11f * light.B();
                const float gain = std::clamp(0.55f / std::max(level, 0.01f), 0.3f, 20.0f);
                GEngine->SetThermalGain(Color(gain, gain, gain));
                Color screen(1, 1, 1);
                if (const ParamEntry* color = par->FindEntry(pnvsView ? "pipThermalColor" : "thermalColor");
                    color && color->GetSize() >= 3)
                {
                    screen = Color((*color)[0], (*color)[1], (*color)[2]);
                }
                GEngine->SetThermalScreen(screen);
            }
            if (GEngine->GetThermal() != thermal)
            {
                GEngine->SetThermal(thermal);
                _scene.MainLightChanged();
            }
            // an image-intensifier night channel (nightOptics: the T-72B's
            // 1K13-49): night vision through it, its own field (nightFov in
            // ViewOptics), the day sight's again when it is switched off
            const ParamEntry* night = par ? par->FindEntry("nightOptics") : nullptr;
            _nightSightAvailable = night && static_cast<int>(*night) && _camType == CamGunner && !_showMap &&
                                   !_cameraEffect && IsSimulationEnabled();
            if (std::getenv("GP_TEST_NIGHTSIGHT"))
            {
                _nightSightOn = true; // (tests: the channel, not the key)
            }
            // (the gunner's day sight shot away: his night channel his sight, on)
            const Transport* sightOf = dynamic_cast<const Transport*>(camAI.GetLink());
            const bool backupNight = _nightSightAvailable && sightOf && sightOf->BackupSight(person) == 1;
            if (backupNight)
            {
                _nightSightOn = true;
            }
            const bool nightOn = NightSightOn();
            if (nightOn)
            {
                wantNV = true;
            }
            if (nightOn != _nightSightWas && _nightSightAvailable)
            {
                const ParamEntry* optics = par->FindEntry("ViewOptics");
                const ParamEntry* fov = optics ? optics->FindEntry(nightOn ? "nightFov" : "initFov") : nullptr;
                if (fov)
                {
                    _camFOV[CamGunner] = _camFOVWanted[CamGunner] = static_cast<float>(*fov);
                }
            }
            _nightSightWas = nightOn;
        }
        if (isNV != wantNV)
        {
            GEngine->SetNightVision(wantNV);
            _scene.MainLightChanged();
            // (switched another way than the goggles' own fade: a night sight
            // raised or lowered, a sight's night channel; the eye's gain caught
            // up a frame or two late and the sky flashed bright: dark at once,
            // light again as on the goggles; the owner 11-30)
            if (_nvSwitchAt < 0)
            {
                _nvCutAt = Glob.uiTime.toFloat();
            }
        }
    }

    {
        SimulateLandscape(deltaT);

#if _ENABLE_CHEATS
        {
            if (input.GetCheat1(SDL_SCANCODE_U))
            {
                _actualOvercast += noAccDeltaT * 0.1 * input.GetCheat1(SDL_SCANCODE_U);
                saturate(_actualOvercast, 0, 1);
                _wantedOvercast = _actualOvercast;
                GLOB_LAND->SetOvercast(_actualOvercast);
            }
            if (input.GetCheat1(SDL_SCANCODE_I))
            {
                _actualOvercast -= noAccDeltaT * 0.1 * input.GetCheat1(SDL_SCANCODE_I);
                saturate(_actualOvercast, 0, 1);
                _wantedOvercast = _actualOvercast;
                GLOB_LAND->SetOvercast(_actualOvercast);
            }
            if (input.GetCheat1(SDL_SCANCODE_COMMA))
            {
                _actualFog += noAccDeltaT * 0.1 * input.GetCheat1(SDL_SCANCODE_COMMA);
                saturate(_actualFog, 0, 1);
                _wantedFog = _actualFog;
                GLOB_LAND->SetFog(_actualFog);
            }
            if (input.GetCheat1(SDL_SCANCODE_PERIOD))
            {
                _actualFog -= noAccDeltaT * 0.1 * input.GetCheat1(SDL_SCANCODE_PERIOD);
                saturate(_actualFog, 0, 1);
                _wantedFog = _actualFog;
                GLOB_LAND->SetFog(_actualFog);
            }

#if _ENABLE_CHEATS
            if (!_showMap && input.GetCheat1ToDo(SDL_SCANCODE_V))
            {
                // cycle through diagnostic modes
                if (DiagMode != 0)
                {
                    DiagMode = 0;
                    Foundation::GlobalShowMessage(100, "Diag off");
                }
                else
                {
                    DiagMode = (1 << DECombat) | (1 << DEPath);
                    Foundation::GlobalShowMessage(100, "Diag: Combat + Path");
                }
            }
#endif

            if (!_showMap && input.GetCheat1ToDo(SDL_SCANCODE_X))
            {
                DisableTextures = !DisableTextures;
            }
        }

        if (input.GetCheat1ToDo(SDL_SCANCODE_J))
        {
            BrowseCamera(-1);
            InitCameraPars();
        }
        if (input.GetCheat1ToDo(SDL_SCANCODE_K))
        {
            BrowseCamera(+1);
            InitCameraPars();
        }
        if (input.GetCheat2ToDo(SDL_SCANCODE_L))
        {
            for (int i = 0; i < NAnimals(); i++)
            {
                Entity* vehicle = GetAnimal(i);
                if (!vehicle->GetName())
                    continue;
                if (!strcmpi(vehicle->GetName(), "SeaGull"))
                {
                    BrowseCamera(vehicle);
                    break;
                }
            }
        }
        if (input.GetCheat2ToDo(SDL_SCANCODE_K))
        {
            QOFStream out;
            Object* camOn = _cameraOn;
            if (camOn)
            {
                char buf[1024];
                Vector3Val pos = camOn->Position();
                Vector3Val dir = camOn->Direction();
                float posSY = GLandscape->SurfaceYAboveWater(pos.X(), pos.Z());
                snprintf(buf, sizeof(buf), "'%s' setPos [%.3f,%.3f,%.3f]\r\n", (const char*)camOn->GetDebugName(),
                         pos.X(), pos.Z(), pos.Y() - posSY);
                out.write(buf, strlen(buf));
                float head = atan2(dir.X(), dir.Z());
                snprintf(buf, sizeof(buf), "'%s' setDir %.0f\r\n", (const char*)camOn->GetDebugName(),
                         head * (180 / H_PI));
                out.write(buf, strlen(buf));
                out.export_clip("clipboard.txt");
            }
        }

        if (input.GetCheat1ToDo(SDL_SCANCODE_F))
        {
            int fps = GLOB_ENGINE->ShowFps() + 1;
            if (fps > 3)
                fps = 0;
            GLOB_ENGINE->ToggleFps(fps);
        }
#endif
    }

    // (held for the frame: a vehicle removed while it runs, as the mission
    // editor starting, is not freed under the cockpit screen's look at it)
    Ref<Entity> camInsideVehicle;

    if (_cameraOn != nullptr)
    {
#if _ENABLE_CHEATS
        bool manToggle = input.GetCheat1ToDo(SDL_SCANCODE_SCROLLLOCK);
#endif
        bool manual = false;
        {
            Object* camOn = _cameraOn;
            EntityAI* ai = dyn_cast<EntityAI>(camOn);
            if (ai)
            {
                manual = ai->QIsManual();
#if _ENABLE_CHEATS
                if (manToggle)
                {
                    manual = !manual;
                    if (PlayerOn())
                    {
                        Log("SetManual(%d) %s", manual, (const char*)PlayerOn()->GetDebugName());
                    }
                    if (manual)
                    {
                        Transport* transp = dyn_cast<Transport>(ai);
                        if (transp && transp->Driver())
                        {
                            SwitchPlayerTo(transp->Driver());
                        }
                        else
                        {
                            Person* soldier = dyn_cast<Person>(ai);
                            PoseidonAssert(soldier);
                            SwitchPlayerTo(soldier);
                        }
                    }
                    else
                    {
                        AIUnit* unit = ai->CommanderUnit();
                        if (unit)
                            DoVerify(unit->SetState(AIUnit::Wait));
                    }
                    SetPlayerManual(manual);
                }
                KeyState.SetScrollLock(!manual);
#endif
            }
            else
            {
                CameraHolder* camHolder = dyn_cast<CameraHolder, Object>(_cameraOn);
                if (camHolder)
                {
                    manual = camHolder->GetManual();
#if _ENABLE_CHEATS
                    if (manToggle)
                    {
                        manual = !manual;
                        camHolder->SetManual(manual);
                    }
                    KeyState.SetScrollLock(!manual);
#endif
                }
            }
        }
    }

#if _ENABLE_CHEATS
    if (input.GetCheat2ToDo(SDL_SCANCODE_R))
    {
        _noDisplay = !_noDisplay;
    }
#endif

    if (IsSimulationEnabled())
    {
        if (_titleEffect && _titleEffect->IsTerminated())
        {
            _titleEffect.Free();
            Log("_titleEffect.Free()");
        }

        if (_cutEffect && _cutEffect->IsTerminated())
        {
            _cutEffect.Free();
        }

        if (_titleEffect)
        {
            _titleEffect->Simulate(deltaT);
        }
        if (_cutEffect)
        {
            _cutEffect->Simulate(deltaT);
        }
    }

    if (camVehicle)
    {
        if (IsSimulationEnabled())
        {
            FFEffects eff;
            camVehicle->PerformFF(eff);
            SDLGamepad_SetEngine(eff.engineMag);
        }
        else
        {
            SDLGamepad_SetEngine(0);
        }
    }

    {
        SimulateScripts();

        if (_cameraEffect && _cameraEffect->IsTerminated())
        {
            _cameraEffect.Free();
            _playerSuspended = false;
        }

        Camera& camera = *_scene.GetCamera();
        float fov = 0.7;
        Matrix4 transform = camera.Transform();
        float cameraRotate = 0;

        if (_cameraEffect)
        {
            _cameraEffect->Simulate(deltaT);
            fov = _cameraEffect->GetFOV();
            if (fov < 0)
            { // default fov
                Object* object = _cameraEffect->GetObject();
                fov = object ? object->CamEffectFOV() : 0.7f;
            }
            transform = _cameraEffect->GetTransform();

            if (_cameraEffect->IsInside())
            {
                camInsideVehicle = dyn_cast<Entity, Object>(_cameraEffect->GetObject());
            }
        }
        else if (cameraVehicle)
        {
            fov = ViewWithSetting(_camFOV[_camType], GetFieldOfView());
            transform = cameraVehicle->Transform();
            // if any vehicle control key is pressed, set to manual control
            // check vehicle control keys

            if (!HasOptions())
            {
                cameraVehicle->SimulateHUD(_camType, deltaT);
                bool isVirtual = cameraVehicle->IsVirtual(_camType);
                //// isGunner was: cameraVehicle->IsGunner(_camType);
                bool isGunner = cameraVehicle->IsGunner(_camType);
                if (isGunner || isVirtual)
                { // gunner camera
                    // if( !isGunner || camAI->GetType()->IsKindOf(GWorld->Preloaded(VTypeMan)) )
                    if (_ui && !_showMap)
                    {
                        _ui->SetCursorMode(cameraVehicle->GetCursorRelMode(_camType) == CMouseAbs ||
                                           GunnerHeadFollowsAim(_ihadssPilot, cameraVehicle, FocusOn(), _camType));
                        Vector3 cursorDir = _ui->GetCursorDirection();
                        float scale = _camFOV[_camType];
                        float moveX = input.ConsumeCursorDeltaX() * scale;
                        float moveY = -input.ConsumeCursorDeltaY() * scale;
                        // (debug: what moves the gunner's aim, each frame: GPDBG_CURSOR)
                        static Vector3 dbgCursorSet = VZero;
                        const bool dbgCursor = std::getenv("GPDBG_CURSOR") != nullptr;
                        if (dbgCursor)
                        {
                            static float seen = -10;
                            if (Glob.time.toFloat() - seen > 2)
                            {
                                seen = Glob.time.toFloat();
                                LOG_INFO(AI, "GPDBG cursor block cam {} world {} t {:.2f} cursor pitch {:.3f} set pitch {:.3f}", static_cast<int>(_camType), _ui->GetCursorMode(), Glob.time.toFloat(), std::asin(std::clamp(cursorDir.Y(), -1.0f, 1.0f)) * 57.3f, std::asin(std::clamp(dbgCursorSet.Y(), -1.0f, 1.0f)) * 57.3f);
                            }
                        }
                        if (dbgCursor)
                        {
                            const Vector3 now = cursorDir;
                            if (dbgCursorSet.SquareSize() > 0.5f && (now.Distance2(dbgCursorSet) > 1e-12f || moveX != 0 || moveY != 0))
                            {
                                LOG_INFO(AI, "GPDBG cursor t {:.3f} moved elsewhere {:.6f} {:.6f} {:.6f} input {:.6f} {:.6f}",
                                         Glob.time.toFloat(), now.X() - dbgCursorSet.X(), now.Y() - dbgCursorSet.Y(),
                                         now.Z() - dbgCursorSet.Z(), moveX, moveY);
                            }
                        }
                        // an armoured vehicle's gunner down his sight (a tank's, a
                        // fire control's car's: not a static gun's), as in GHPC: the
                        // mouse moves a stick off the sight's centre and the gun turns
                        // on at a rate by how far it is out (the square of it: fine
                        // aim near the middle), until the stick is brought back
                        const Transport* armour = dyn_cast<Transport>(static_cast<Object*>(cameraVehicle));
                        // (and a helicopter's gunner, the AH-1's, the Mi-24's, the AH-64's,
                        // down his sight: the same stick, the owner 12-02)
                        const bool heliGunner = dyn_cast<Helicopter>(static_cast<Object*>(cameraVehicle)) != nullptr;
                        // (not a door gun swung by hand, gunnerStickAim=0: the mouse turns it as
                        // it does a static gun; the owner 12-25)
                        const ParamEntry* stickAim = armour ? armour->GetType()->_par->FindEntry("gunnerStickAim") : nullptr;
                        const bool rateAim =
                            _camType == CamGunner && (!stickAim || static_cast<int>(*stickAim) != 0) && armour && armour->Type()->HasDriver() && !input.IsJoystickActive() &&
                            (dyn_cast<Tank>(static_cast<Object*>(cameraVehicle)) || heliGunner || (dyn_cast<Car>(static_cast<Object*>(cameraVehicle)) && armour->HasFireControl())) &&
                            FocusOn() && FocusOn()->GetPerson() == armour->Gunner();
                        if (rateAim)
                        {
                            constexpr float StickGain = 1.4f;  // stick per radian of mouse at the view's 1x
                            constexpr float MaxRate = 0.70f;   // rad/s, the stick full out (40 degrees a second)
                            const float fovScale = std::max(scale, 0.01f);
                            _aimStickX = std::clamp(_aimStickX + moveX / fovScale * StickGain * 0.7f, -1.0f, 1.0f);
                            _aimStickY = std::clamp(_aimStickY + moveY / fovScale * StickGain * 0.7f, -1.0f, 1.0f);
                            _aimStickOn = true;
                            auto rate = [](float s)
                            {
                                const float dead = 0.02f;
                                const float a = std::max(std::fabs(s) - dead, 0.0f) / (1 - dead);
                                return (s < 0 ? -1.0f : 1.0f) * a * a * MaxRate;
                            };
                            // (from where the gun looks now: the sight is the gun; a
                            // helicopter's gunner from where his aim already is, held
                            // in the world: his sight sits off the gun's bore, and taken
                            // from it his aim crept away by itself, the owner 12-01)
                            if (!heliGunner)
                            {
                                cursorDir = GScene->GetCamera()->Direction();
                            }
                            // (the turret follows its aim at 4x the gap a second, Turret::
                            // MoveWeapons: the aim put that far ahead, it turns at the rate)
                            // (the helicopter's: his aim itself turned at the rate)
                            moveX = heliGunner ? rate(_aimStickX) * noAccDeltaT : rate(_aimStickX) / 4;
                            moveY = heliGunner ? rate(_aimStickY) * noAccDeltaT : rate(_aimStickY) / 4;
                        }
                        else
                        {
                            _aimStickX = _aimStickY = 0;
                            _aimStickOn = false;
                        }
                        // (on foot the view follows the aim smoothly: the mouse's own
                        // steps, uneven from frame to frame, shook the weapon in it)
                        const bool eased = _camType == CamInternal && !input.IsJoystickActive() &&
                                           dyn_cast<Man>(static_cast<Object*>(cameraVehicle));
                        moveX = WeaponHandling::EaseMouse(_mouseLeftX, moveX, eased ? noAccDeltaT : -1);
                        moveY = WeaponHandling::EaseMouse(_mouseLeftY, moveY, eased ? noAccDeltaT : -1);
                        const float maxRotX = H_PI / 2;
                        const float maxRotY = H_PI / 2;
                        saturate(moveX, -maxRotX, +maxRotX);
                        saturate(moveY, -maxRotY, +maxRotY);
                        Vector3 rot(moveX, moveY, 0);
                        // user moves cursor in camera space
                        // we need to convert it into world space
                        Vector3 curCam = GScene->GetCamera()->Transform().Rotate(rot);

                        // Matrix3 cursorOrient(MDirection,cursorDir,VUp);
                        // cursorDir=cursorOrient*rot;
                        cursorDir += curCam;
                        cursorDir.Normalize();

                        cameraVehicle->LimitCursorHard(_camType, cursorDir);
                        cursorDir.Normalize();

                        _ui->SetCursorDirection(cursorDir);
                        if (dbgCursor)
                        {
                            dbgCursorSet = _ui->GetCursorDirection();
                        }
                    }
                }

                if (cameraVehicle->IsVirtual(_camType))
                {
                    // (tests: the cockpit view turned, degrees left and down: GP_TEST_COCKPITLOOK=yaw,pitch)
                    if (const char* look = std::getenv("GP_TEST_COCKPITLOOK"); look && _camType == CamInternal)
                    {
                        float yaw = 0, pitch = 0;
                        if (std::sscanf(look, "%f,%f", &yaw, &pitch) == 2)
                        {
                            _camHeading[_camType] = _camHeadingWanted[_camType] = yaw * 0.0174533f;
                            _camDive[_camType] = _camDiveWanted[_camType] = pitch * 0.0174533f;
                        }
                    }
                    const float diag = 0.5 * H_SQRT2;
                    float headSpeed = (input.GetAction(UALookLeft) + input.GetAction(UALookLeftUp) * diag +
                                       input.GetAction(UALookLeftDown) * diag - input.GetAction(UALookRight) -
                                       input.GetAction(UALookRightUp) * diag - input.GetAction(UALookRightDown) * diag);
                    float diveSpeed = (input.GetAction(UALookDown) + input.GetAction(UALookLeftDown) * diag +
                                       input.GetAction(UALookRightDown) * diag - input.GetAction(UALookUp) -
                                       input.GetAction(UALookRightUp) * diag - input.GetAction(UALookLeftUp) * diag);
                    float headChange = noAccDeltaT * headSpeed;
                    float diveChange = noAccDeltaT * diveSpeed;
                    if (!cameraVehicle->IsContinuous(_camType) && !cameraVehicle->IsExternal(_camType) &&
                        (cameraVehicle->GetCursorRelMode(_camType) == CKeyboard || input.IsJoystickActive()))
                    {
                        headChange = 0;
                        // discrete movement
                        // float dummy=0;
                        float initDive, initHead, initFOV;
                        cameraVehicle->InitVirtual(_camType, initHead, initDive, initFOV);
                        if (input.GetAction(UALookLeftUp))
                        {
                            _camHeadingWanted[_camType] = initHead + H_PI / 4;
                            diveChange = 0;
                        }
                        else if (input.GetAction(UALookLeft))
                        {
                            _camHeadingWanted[_camType] = initHead + H_PI / 2;
                            diveChange = 0;
                        }
                        else if (input.GetAction(UALookLeftDown))
                        {
                            _camHeadingWanted[_camType] = initHead + H_PI * 0.99;
                            diveChange = 0;
                        }
                        else if (input.GetAction(UALookRightUp))
                        {
                            _camHeadingWanted[_camType] = initHead - H_PI / 4;
                            diveChange = 0;
                        }
                        else if (input.GetAction(UALookRight))
                        {
                            _camHeadingWanted[_camType] = initHead - H_PI / 2;
                            diveChange = 0;
                        }
                        else if (input.GetAction(UALookRightDown))
                        {
                            _camHeadingWanted[_camType] = initHead - H_PI * 0.99;
                            diveChange = 0;
                        }
                        else
                        {
                            _camHeadingWanted[_camType] = initHead;
                        }
                    }
                    if (input.GetActionToDo(UALookCenter))
                    {
                        cameraVehicle->InitVirtual(_camType, _camHeadingWanted[_camType], _camDiveWanted[_camType],
                                                   _camFOVWanted[_camType]);
                        _camNear[_camType] = 1.0;
                        _camMaxDist[_camType] = 1e10;
                        headChange = 0;
                        diveChange = 0;

                        if (_ui)
                        {
                            // cursor must be set to the screen center
                            _ui->SetCursorDirection(camera.Direction());
                            _ui->SetCursorMode(false);
                        }
                    }
                    // if mouse cursor is on screen edge, rotate view
                    if (headChange || diveChange)
                    {
                        // keep ui cursor in screen range
                        if (_ui)
                        {
                            cameraRotate = fabs(headSpeed) + fabs(diveSpeed);
                            _camHeading[_camType] += headChange;
                            _camDive[_camType] += diveChange;
                        }
                        _camHeadingWanted[_camType] = _camHeading[_camType];
                        _camDiveWanted[_camType] = _camDive[_camType];
                    }
                    if (_ui && !_showMap)
                    {
                        const Vector3 dbgVirtualBefore = _ui->GetCursorDirection();
                        bool cursorMode = _ui->GetCursorMode();
                        _ui->SetCursorMode(false);
                        if (cursorMode && !ENGINE_CONFIG.landEditor)
                        {
                            // rotate camera so that cursor stays in the neutral zone
                            Vector3 curDir = _ui->GetCursorDirection();
                            cameraVehicle->LimitCursor(GetCameraType(), curDir);

                            Matrix4Val camInvTransform = camera.GetInvTransform();

                            Vector3 pos = camInvTransform.Rotate(curDir);
                            float cursorX = 0, cursorY = 0;
                            if (pos.Z() > 0)
                            {
                                float invZ = 1.0 / pos.Z();

                                cursorX = pos.X() * invZ * camera.InvLeft();
                                cursorY = -pos.Y() * invZ * camera.InvTop();

                                saturate(cursorX, -0.95, +0.95);
                                saturate(cursorY, -0.95, +0.95);
                            }

                            if (cameraVehicle->IsVirtualX(_camType))
                            {
                                KeepNZone(_camHeading[_camType], cursorX, 0, 0.8, camera.Left());
                                _camHeadingWanted[_camType] = _camHeading[_camType];
                            }
                            else
                            {
                                float initDive, initHead, initFOV;
                                cameraVehicle->InitVirtual(_camType, initHead, initDive, initFOV);
                                _camHeadingWanted[_camType] = initHead;
                            }
                            KeepNZone(_camDive[_camType], -cursorY, 0, 0.5, camera.Top());
                            _camDiveWanted[_camType] = _camDive[_camType];
                        }
                        Vector3 cursor = _ui->GetModelCursor();

                        saturateMax(cursor[2], 0.01);
                        cursor *= 1 / cursor[2];
                        float xLimit = camera.Left();
                        float yLimit = camera.Top();
                        if (!cursorMode)
                        {
                            xLimit *= 0.8, yLimit *= 0.8;
                        }
                        // (a soldier's sights: the same room for every one, however narrow)
                        if (_camType == CamGunner && dyn_cast<Man>(static_cast<Object*>(cameraVehicle)))
                        {
                            const float room = WeaponHandling::SightAimRoom(_camFOV[_camType]);
                            xLimit *= room, yLimit *= room;
                        }
                        saturate(cursor[0], -xLimit, +xLimit);
                        saturate(cursor[1], -yLimit, +yLimit);
                        cursor.Normalize();

                        _ui->SetModelCursor(cursor);
                        // return cursor mode
                        _ui->SetCursorMode(cursorMode);
                        if (std::getenv("GPDBG_CURSOR") && _ui->GetCursorDirection().Distance2(dbgVirtualBefore) > 1e-12f)
                        {
                            const Vector3 after = _ui->GetCursorDirection();
                            LOG_INFO(AI, "GPDBG cursor t {:.3f} moved by the view block {:.6f} {:.6f} {:.6f}", Glob.time.toFloat(),
                                     after.X() - dbgVirtualBefore.X(), after.Y() - dbgVirtualBefore.Y(), after.Z() - dbgVirtualBefore.Z());
                        }
                    }
                    cameraVehicle->LimitVirtual(_camType, _camHeading[_camType], _camDive[_camType], _camFOV[_camType]);
                    cameraVehicle->LimitVirtual(_camType, _camHeadingWanted[_camType], _camDiveWanted[_camType],
                                                _camFOVWanted[_camType]);
                }
            }
            if (cameraVehicle->IsExternal(_camType))
            {
                float expChange = input.GetAction(UAZoomOut) - input.GetAction(UAZoomIn);
                if (expChange)
                {
                    float change = pow(ZoomSpeed, expChange * noAccDeltaT);
                    _camNear[_camType] *= change;
                    if (!ENGINE_CONFIG.landEditor)
                    {
                        saturate(_camNear[_camType], 0.25, 4);
                    }
                    else
                    {
                        saturate(_camNear[_camType], 0.01, 100);
                    }
                }
            }
            else
            {
                // a sight of two fields only (the M1's and M60's 3x and 10x: its
                // ViewOptics' discreteZoom): the zoom keys switch between them
                const EntityAI* sightOwner = _camType == CamGunner ? dyn_cast<EntityAI, Object>(cameraVehicle.GetLink()) : nullptr;
                const ParamEntry* optics = sightOwner ? sightOwner->GetType()->_par->FindEntry("ViewOptics") : nullptr;
                const ParamEntry* discrete = optics ? optics->FindEntry("discreteZoom") : nullptr;
                // a soldier on an unmagnified sight (iron sights, a red dot): its
                // own field, closer with the right mouse button held, as far as
                // ArmA's go (WeaponHandling::IronSightZoomCap)
                const Man* sighting = _camType == CamGunner ? dyn_cast<const Man, Object>(cameraVehicle.GetLink()) : nullptr;
                const int sightWeapon = sighting ? sighting->SelectedWeapon() : -1;
                const MuzzleType* sightMuzzle = sightWeapon >= 0 && sightWeapon < sighting->NMagazineSlots()
                                                    ? sighting->GetMagazineSlot(sightWeapon)._muzzle
                                                    : nullptr;
                if (sightMuzzle && sightMuzzle->_opticsZoomMin > WeaponHandling::ScopeZoomMax && !sighting->BinocularSelected())
                {
                    _camFOVWanted[_camType] = zoomHeld && _sights.MayZoom() ? WeaponHandling::IronSightZoomCap : sightMuzzle->_opticsZoomMax;
                    cameraVehicle->LimitVirtual(_camType, _camHeadingWanted[_camType], _camDiveWanted[_camType],
                                                _camFOVWanted[_camType]);
                }
                else if (discrete && static_cast<int>(*discrete) != 0 && cameraVehicle->IsContinuous(_camType))
                {
                    const bool in = input.GetActionToDo(UAZoomIn), out = input.GetActionToDo(UAZoomOut);
                    // (a fixed day sight with a night channel, the T-72B's: its field
                    // changes with the channel only)
                    if ((in || out) && !_nightSightAvailable)
                    {
                        const float fov = static_cast<float>((*optics) >> (in ? "minFov" : "maxFov"));
                        _camFOV[_camType] = _camFOVWanted[_camType] = fov;
                        cameraVehicle->LimitVirtual(_camType, _camHeading[_camType], _camDive[_camType],
                                                    _camFOV[_camType]);
                        cameraVehicle->LimitVirtual(_camType, _camHeadingWanted[_camType], _camDiveWanted[_camType],
                                                    _camFOVWanted[_camType]);
                    }
                }
                else if (cameraVehicle->IsContinuous(_camType))
                {
                    float expChange = input.GetAction(UAZoomOut) - input.GetAction(UAZoomIn);
                    if (expChange)
                    {
                        float change = pow(ZoomSpeed, expChange * noAccDeltaT);
                        _camFOV[_camType] *= change;
                        _camFOVWanted[_camType] = _camFOV[_camType];
                        cameraVehicle->LimitVirtual(_camType, _camHeading[_camType], _camDive[_camType],
                                                    _camFOV[_camType]);
                        cameraVehicle->LimitVirtual(_camType, _camHeadingWanted[_camType], _camDiveWanted[_camType],
                                                    _camFOVWanted[_camType]);
                    }
                }
                else
                {
                    float initHead, initDive, initFOV;
                    cameraVehicle->InitVirtual(_camType, initHead, initDive, initFOV);
                    if (input.GetAction(UAZoomIn) || forcedZoom)
                    {
                        initFOV *= 0.25;
                    }
                    else if (input.GetAction(UAZoomOut))
                    {
                        initFOV *= 4;
                    }
                    cameraVehicle->LimitVirtual(_camType, initHead, initDive, initFOV);
                    _camFOVWanted[_camType] = initFOV;
                }
            }

            // if it is, you can use AngleDifference instead of operator -
            float delta;
            delta = _camHeadingWanted[_camType] - _camHeading[_camType];
            saturate(delta, -4 * deltaT, +4 * deltaT);
            _camHeading[_camType] += delta;

            delta = _camDiveWanted[_camType] - _camDive[_camType];
            saturate(delta, -2 * deltaT, +2 * deltaT);
            _camDive[_camType] += delta;

            delta = _camFOVWanted[_camType] / _camFOV[_camType];

            float changeMax = pow(ZoomSpeed, noAccDeltaT);
            saturate(delta, 1 / changeMax, changeMax);
            _camFOV[_camType] *= delta;

            _camMaxDist[_camType] += deltaT;
            saturateMin(_camMaxDist[_camType], 1e10);

            {
                Matrix3 camChange = CameraChange(_camHeading[_camType], _camDive[_camType]);
                switch (_camType)
                {
                    case CamGunner:
                    {
                        transform = cameraVehicle->Transform() * cameraVehicle->InsideCamera(_camType);
                        camInsideVehicle = dyn_cast<Entity, Object>(cameraVehicle);
                    }
                    break;
                    default: // case CamInternal:
                    {
                        transform = cameraVehicle->Transform() * cameraVehicle->InsideCamera(_camType);
                        camInsideVehicle = dyn_cast<Entity, Object>(cameraVehicle);
                        transform.SetOrientation(transform.Orientation() * camChange);
                        // the AH-64's gunner (a helmet sight's, pilotIhadss): his head
                        // follows his gun, its aim kept in the middle of his view, as
                        // the TADS's picture and his monocle's show it (the owner 12-01)
                        const EntityAI* manned = dyn_cast<const EntityAI>(cameraVehicle.GetLink());
                        if (manned && GunnerHeadFollowsAim(_ihadssPilot, cameraVehicle, FocusOn(), _camType))
                        {
                            const int weapon = std::max(manned->SelectedWeapon(), 0);
                            if (weapon < manned->NMagazineSlots())
                            {
                                Vector3 aim = manned->GetWeaponDirection(weapon);
                                if (aim.SquareSize() > 0.5f)
                                {
                                    aim.Normalize();
                                    transform.SetDirectionAndUp(aim, cameraVehicle->DirectionUp());
                                }
                            }
                        }
                    }
                    break;
                    case CamExternal:
                    {
                        Matrix3 vehOrient;
                        Vector3Val dist = cameraVehicle->ExternalCameraPosition(_camType);
                        Vector3 dir = cameraVehicle->GetCameraDirection(_camType);
                        vehOrient.SetUpAndDirection(VUp, dir);
                        vehOrient = vehOrient * camChange;
                        transform.SetOrientation(vehOrient);
                        Vector3 focPos = cameraVehicle->CameraPosition();
                        Vector3 camPos = vehOrient * dist + focPos;
                        ClipCamera(camPos, cameraVehicle, focPos, _camMaxDist[_camType]);
                        transform.SetPosition(camPos);
                        camChange = M3Identity;
                        camInsideVehicle = nullptr;
                    }
                    break;
                    case CamGroup:
                    {
                        Matrix3 vehOrient;
                        vehOrient.SetUpAndDirection(VUp, _cameraOn->Direction());
                        float dist = cameraVehicle->OutsideCameraDistance(_camType) * _camNear[_camType];
                        Matrix3Val orient = ENGINE_CONFIG.landEditor ? camChange : vehOrient * camChange;
                        transform.SetOrientation(orient);
                        Vector3 focPos = cameraVehicle->CameraPosition();
                        Vector3 camPos = focPos - orient.Direction() * dist;
                        transform.SetPosition(camPos);
                        camChange = M3Identity;
                        camInsideVehicle = nullptr;
                    }
                    break;
                }
            }
        }
        {
            Vector3 camPos = transform.Position();
            float minCamY = _scene.GetLandscape()->SurfaceYAboveWater(camPos.X(), camPos.Z());
            minCamY += 0.1;
            if (camPos.Y() < minCamY)
            {
                camPos[1] = minCamY;
            }
            transform.SetPosition(camPos);
        }
        if (s_triViewActive)
        {
            transform = s_triViewTransform;
        }
        // (the vegetation's sway: the wind and the time)
        if (GLandscape)
        {
            const Vector3 wind = GLandscape->GetWind();
            GEngine->SetSwayScene(wind.X(), wind.Z(), Glob.time.toFloat());
            static Foundation::Time dusted = Glob.time;
            WindDust::Simulate(std::clamp(Glob.time - dusted, 0.0f, 0.2f));
            dusted = Glob.time;
        }
        // the view's shake: a jitter about its own axes, wearing off
        {
            const float now = Glob.uiTime.toFloat();
            const float dt = _shakeTime >= 0 && now >= _shakeTime ? std::min(now - _shakeTime, 0.1f) : 0;
            _shakeTime = now;
            _shake *= std::exp(-7.0f * dt);
            if (_shake > 1e-4f)
            {
                const float yaw = _shake * (std::sin(now * 103.0f) * 0.6f + std::sin(now * 61.0f + 1.3f) * 0.4f);
                const float pitch = _shake * (std::sin(now * 89.0f + 0.7f) * 0.6f + std::sin(now * 47.0f + 2.1f) * 0.4f);
                const Matrix3 jitter = Matrix3(MRotationY, yaw) * Matrix3(MRotationX, pitch);
                transform.SetOrientation(transform.Orientation() * jitter);
            }
            else
            {
                _shake = 0;
            }
        }
        camera.SetTransform(transform);
        // (the goggles' illuminator on the man the view is from, turned with it this frame)
        if (Man* viewer = dyn_cast<Man>(CameraOn()))
        {
            viewer->AimGearLightAtView();
        }

        if (cameraVehicle)
        {
            camera.SetSpeed(cameraVehicle->ObjectSpeed());
        }
        else
        {
            camera.SetSpeed(VZero);
        }
        if (camVehicle)
        {
            float visualSpeed = camVehicle->Speed().SquareSize() * (1.0 / 900.0);
            float visualRotate = camVehicle->AngVelocity().SquareSize() * (2.5);
            saturateMax(visualSpeed, visualRotate + cameraRotate);
            Glob.dropDown = visualSpeed;
            saturate(Glob.dropDown, 0, 1);
        }
        Glob.fullDropDown += Glob.fullDropDownChange;
        Glob.fullDropDown -= noAccDeltaT * 0.33;
        saturate(Glob.fullDropDown, 0, 1);
        Glob.fullDropDownChange = 0;

        // normal soldier fov is about 0.85
        float cNear = 0.067f / fov;
        saturate(cNear, 0.07f, 0.2f);
        camera.SetPerspectiveForView(GEngine, cNear, _scene.GetFogMaxRange(), fov);
        _drawFov = fov;
        _drawNear = cNear;
        camera.Adjust(GEngine);
    }

#if BACKGROUND_AI
    SecondaryContext context;
    context.deltaT = deltaT;
    context.noAccDeltaT = noAccDeltaT;
    context.cameraVehicle = camInsideVehicle;
    context.insideVehicle = camInsideVehicle != nullptr;
    context.world = this;
#endif

    bool clear = true;

    if (_warningMessage)
    {
        _warningMessage->OnSimulate(nullptr);
        if (_warningMessage->GetExitCode() >= 0)
        {
            _warningMessage = nullptr;
        }
    }
    else
    {
        if (_voiceChat)
        {
            _voiceChat->SimulateHUD(nullptr);
        }
        if (!HasOptions() && _cameraOn != nullptr)
        {
            if (_userDlg)
            {
                _userDlg->SimulateHUD(nullptr);
            }
            else if (_map && _showMap)
            {
                _map->SimulateHUD(camAI);
            }
        }
        if (_options)
        {
            _options->SimulateHUD(nullptr);
        }
        if (!HasOptions() && _cameraOn != nullptr && !_userDlg)
        {
            if (_ui && IsUIEnabled())
            {
                if (camAI)
                {
                    _ui->SimulateHUD(*_scene.GetCamera(), camAI, _camType, deltaT);
                }
                else if (camVehicle)
                {
                    _ui->SimulateHUDNonAI(*_scene.GetCamera(), camVehicle, _camType, deltaT);
                }
            }
        }
    }
    input.ConsumeCursorScroll();

    bool quiet = false;
    // bool isSimEnabled = IsSimulationEnabled();
    // bool simEnabledEdge = isSimEnabled && !wasSimEnabled;

    if (_firstFrame /*|| simEnabledEdge*/)
    {
        // LOG_DEBUG(World, "_firstFrame {}, simEnabledEdge {}",_firstFrame,simEnabledEdge);
        enableDraw = false, _firstFrame = false, quiet = true;

        // Static landscape objects (street lamps) evaluated their on/off state
        // against the world's default daytime clock during InitLandscape, before
        // the mission start time was applied.  Re-broadcast a time-skip on the
        // first simulated frame so they sync to the actual mission clock ??? auto
        // lamps would otherwise stay dark until they happened to re-simulate
        // (which is why they only appeared after a mission retry).
        if (GLandscape)
        {
            GLandscape->OnTimeSkipped();
        }
    }
    _scopePip = false;
    _nvPip = false;
    if (enableDraw)
    {
        enableDraw = GEngine->IsAbleToDraw();
    }
    if (enableDraw && _scene.GetLandscape() && cameraVehicle && !_cameraEffect)
    {
        _scene.GetLandscape()->PrepareGroundAhead(cameraVehicle->Position(), cameraVehicle->ObjectSpeed());
    }
    perf.Mark(Dev::FrameProfiler::PhaseSetup);
    if (enableDraw)
    {
        PackedColor color(GEngine->FogColor());
        // Viewer mode: solid charcoal background ??? no fog-color cast on the model
        // (same reasoning as Blender/Maya default mid-grey backgrounds).
        if (AppConfig::Instance().IsViewerMode())
            color = PackedColor(Color(0.18f, 0.18f, 0.20f, 1.0f));
        GEngine->InitDraw(clear, color);
        // Scope picture-in-picture: the surroundings are drawn first, wide and
        // low-detail, captured blurred, then the frame is cleared for the scope.
        Man* scopeMan = dyn_cast<Man>(CameraOn());
        _scopePip = scopeMan && _camType == CamGunner && scopeMan == PlayerOn() && scopeMan->HasMagnifiedScope() &&
                    !_showMap && IsDisplayEnabled() && _scene.GetLandscape() && !_cameraEffect;
        if (_scopePip)
        {
            // a night sight (the M240's AN/PVS-4; the goggles are off aiming
            // through it): night vision in the scope only
            const bool sightOnly = GEngine->GetNightVision() && _nvSightOnly;
            DrawScopeSurroundings(camInsideVehicle, false, sightOnly);
        }
        // Night vision goggles likewise: the goggles' round view, the night around it.
        {
            Person* looker = PlayerOn();
            _nvPip = !_scopePip && looker && PlayerLooksFromCamera(looker) && GEngine->GetNightVision() &&
                     looker->IsNVWanted() && looker->IsNVEnabled() && (_camType == CamInternal || _camType == CamGunner) &&
                     !_showMap && IsDisplayEnabled() && _scene.GetLandscape() && !_cameraEffect;
        }
        if (_nvPip && !NightVisionSurroundFromFrame())
        {
            // (the old way: a second, wide pass of the scene without the tube's
            // gain. GHOSTPOINT_NV_SURROUND_EVERY=n draws it every n frames)
            static const int every = [] {
                const char* e = std::getenv("GHOSTPOINT_NV_SURROUND_EVERY");
                return e ? std::max(1, std::atoi(e)) : 1;
            }();
            static uint32_t lastFrame = 0, drawnFrame = 0;
            const uint32_t frame = GEngine->GetFrameCounter();
            const bool fresh = frame != lastFrame + 1; // (just put on: draw it now)
            lastFrame = frame;
            if (fresh || every <= 1 || frame - drawnFrame >= static_cast<uint32_t>(every))
            {
                DrawScopeSurroundings(camInsideVehicle, true);
                drawnFrame = frame;
            }
        }
        // a cockpit screen showing the gunner's sight (config pipScreen), seen
        // from inside the cockpit
        {
            EntityAI* vehicle = _camType == CamInternal && !_cameraEffect ? dyn_cast<EntityAI>(camInsideVehicle.GetRef()) : nullptr;
            // (its panel lit at night; the last one seen from inside dark again)
            if (_cockpitLit && _cockpitLit.GetLink() != vehicle)
            {
                _cockpitLit->CockpitLight(false);
            }
            _cockpitLit = vehicle;
            if (vehicle)
            {
                vehicle->CockpitLight(true);
            }
            const ParamEntry* screen = vehicle ? vehicle->GetType()->_par->FindEntry("pipScreen") : nullptr;
            // (the commander's screen: drawn for him alone, the only one seeing it)
            const ParamEntry* commanderSight = vehicle ? vehicle->GetType()->_par->FindEntry("pipCommander") : nullptr;
            const bool forViewer = !commanderSight || !static_cast<int>(*commanderSight) ||
                                   (FocusOn() && vehicle->CommanderUnit() == FocusOn());
            // (screens with pages of their own, the MH-60K's: with the goggles on too)
            const ParamEntry* pages = vehicle ? vehicle->GetType()->_par->FindEntry("mfdPages") : nullptr;
            const bool mfd = pages && static_cast<int>(*pages) != 0;
            const bool show = screen && forViewer && _camType == CamInternal && !_showMap && IsDisplayEnabled() &&
                              _scene.GetLandscape() && !_cameraEffect && !_scopePip && (!_nvPip || mfd);
            if (show)
            {
                const RString name = *screen;
                if (!_pipScreenTexture || _pipScreenName != name)
                {
                    _pipScreenTexture = GlobLoadTexture(RStringB(name));
                    _pipScreenName = name;
                }
                // (a TV's: 30 pictures a second, pipRate[] to change it; the screen
                // keeps the last between them)
                float rate = 30;
                if (const ParamEntry* entry = vehicle->GetType()->_par->FindEntry("pipRate"))
                {
                    rate = std::max(1.0f, static_cast<float>(*entry));
                }
                const float now = Glob.uiTime.toFloat();
                // the pilot's PNVS turret slewed after where he looks, 120
                // degrees a second, as far as it turns (90 degrees either
                // side, 20 up, 45 down)
                const bool pnvs = PnvsOn();
                if (pnvs)
                {
                    const float dt = _pnvsLast >= 0 && now > _pnvsLast ? std::min(now - _pnvsLast, 0.1f) : 0.0f;
                    _pnvsLast = now;
                    const Vector3 look = vehicle->DirectionWorldToModel(_scene.GetCamera()->Direction());
                    const float wantYaw = std::clamp(std::atan2(look.X(), look.Z()), -0.5f * H_PI, 0.5f * H_PI);
                    const float wantPitch = std::clamp(std::asin(std::clamp(look.Y(), -1.0f, 1.0f)), -45.0f * H_PI / 180,
                                                       20.0f * H_PI / 180);
                    const float step = 120.0f * H_PI / 180 * dt;
                    _pnvsYaw += std::clamp(wantYaw - _pnvsYaw, -step, step);
                    _pnvsPitch += std::clamp(wantPitch - _pnvsPitch, -step, step);
                }
                else
                {
                    _pnvsLast = -1;
                }
                // (the A-10's Maverick screen, pipScreenMissilesOnly: on only with its
                // Mavericks selected and some left; the owner 11-26)
                bool missileScreen = true;
                if (const ParamEntry* only = vehicle->GetType()->_par->FindEntry("pipScreenMissilesOnly");
                    only && static_cast<int>(*only))
                {
                    const int w = vehicle->SelectedWeapon();
                    const WeaponModeType* mode = w >= 0 && w < vehicle->NMagazineSlots() ? vehicle->GetWeaponMode(w) : nullptr;
                    const Magazine* mag = w >= 0 && w < vehicle->NMagazineSlots() ? vehicle->GetMagazineSlot(w)._magazine.GetRef()
                                                                                   : nullptr;
                    missileScreen = mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotMissile &&
                                    mode->_ammo->maxControlRange >= 10 && mag && mag->_ammo > 0;
                }
                // (the PNVS's picture first, kept apart for the box on his helmet's
                // sight, Transport::DrawIhadss; the screen then the gunner's TADS:
                // the owner 11-26 and 11-27, not his whole view thermal)
                if (pnvs && vehicle->ScreensPowered())
                {
                    DrawPipScreen(camInsideVehicle, vehicle, true);
                    GEngine->KeepPip();
                }
                if (mfd)
                {
                    if (now - _pipLastDrawn >= 1.0f / rate - 0.002f || now < _pipLastDrawn)
                    {
                        _pipLastDrawn = now;
                        DrawMfdScreen(vehicle);
                    }
                }
                else if (!vehicle->ScreensPowered() || !vehicle->PipSightWorks() || !missileScreen)
                {
                    GEngine->BlankPip(); // (dark till its power is on; its sight shot away)
                }
                else if (pnvs || now - _pipLastDrawn >= 1.0f / rate - 0.002f || now < _pipLastDrawn)
                {
                    _pipLastDrawn = now;
                    DrawPipScreen(camInsideVehicle, vehicle, false);
                }
            }
            GEngine->SetPipScreen(show ? _pipScreenTexture.GetRef() : nullptr);
            // a cockpit's map box (config mapScreen: the Mi-24's moving map)
            UpdateMapScreen(vehicle, _camType == CamInternal && !_showMap && IsDisplayEnabled() &&
                                         _scene.GetLandscape() && !_cameraEffect && !_scopePip && (!_nvPip || mfd));
        }
    }

    bool doSim = IsSimulationEnabled();

#if BACKGROUND_AI
    if (doSim)
    {
        _secThread->StartSecondary(DoBackgroundSimulate, &context);
    }
#endif

    if (enableDraw)
    {
        _scene.BeginObjects();
        DrawViewerSceneAddons();
    }

    if (camInsideVehicle)
    {
        _scene.SelectActiveLights(camInsideVehicle);
    }
    else
    {
        _scene.SelectActiveLights(nullptr);
    }
    perf.Mark(Dev::FrameProfiler::PhaseDrawInit);

    if (_scene.GetLandscape())
    {
        // remove all vehicles that should be removed
        MoveOutAndDelete(_vehicles, 0);
        MoveOutAndDelete(_animals, 0);
        MoveOutAndDelete(_fastVehicles, 0);
        MoveOutAndDelete(_buildings, 0);

        if (enableDraw)
        {
            if (!_showMap && IsDisplayEnabled())
            {
                {
                    // (this frame's hot barrels for the heat haze, before the
                    // world is drawn: the scope's picture of it has them too)
                    Poseidon::HeatHaze::BeginFrame(Glob.time.toFloat());
                    AddHotBarrels();
                    CollectObjectsForDrawing(camInsideVehicle);
                }

                perf.Mark(Dev::FrameProfiler::PhaseDrawObjPrep);
                _scene.GetLandscape()->Draw(_scene);
                DrawWeaponLasers();
                perf.Mark(Dev::FrameProfiler::PhaseDrawLandscape);

                GEngine->EnableReorderQueues(false);
                GEngine->FlushQueues();

                _scene.ObjectsDrawn();
                GEngine->FlushQueues();
                DrawScreenRain(camInsideVehicle);
                GEngine->ApplySceneGrade();

                // Frame validation ??? ExtractSceneInputs ??? BuildFrame ???
                // ValidateFrame + runtime checks, after the world's
                // pixels have landed.  See the matching call below.
                if (GEngine)
                    render::frame::ObserveRenderedFrame(*GEngine, _scene);
                perf.Mark(Dev::FrameProfiler::PhaseDrawObjects);
                GEngine->EnableNightEye(0);
                // FLIR: the scene as the thermal sight shows it, under its overlay
                if (GEngine->GetThermal())
                {
                    GEngine->ApplyThermal();
                }

                if (_cameraEffect)
                {
                    _cameraEffect->Draw();
                }
            }
            if (!IsDisplayEnabled())
            {
                ProgressDraw();
            }
        } // if (enableDraw)
        else
        {
            _scene.CleanUp();
        }
    }
    else
    {
        if (enableDraw)
        {
            _scene.EndObjects(); // prepare objects for drawing
            _scene.DrawObjectsAndShadowsPass1();
            _scene.DrawObjectsAndShadowsPass2();
            _scene.ObjectsDrawn();

            // Frame validation ??? ExtractSceneInputs ??? BuildFrame ???
            // ValidateFrame + runtime checks.  The wrapper lives in
            // WorldFrameObserver.cpp so this translation unit doesn't
            // need EngineGL33.hpp (which collides with appGlobalsShim's
            // GApp->m_keepFocus macro).  Per-frame stats are surfaced
            // via --render-frame-log (AppConfig flag), default off.
            if (GEngine)
                render::frame::ObserveRenderedFrame(*GEngine, _scene);
        }
        else
        {
            _scene.CleanUp();
        }
    }

    perf.Mark(Dev::FrameProfiler::PhaseDrawPost);

    if (enableDraw)
    {
        if (_map && (_showMap || _forceMap))
        {
            _map->DrawHUD(camAI, 1);
        }

        if (_ui && IsUIEnabled() && !_cameraEffect)
        {
            if (camAI)
            {
                // (through the gunner's optics too: a destroyed sight blacks them out)
                if (_camType == CamInternal || _camType == CamGunner)
                {
                    // a TV sight, black and white (opticsMono: the V-80's Shkval, as
                    // its cockpit screen shows it), not through a thermal one
                    if (_camType == CamGunner && GEngine->GetThermal() == 0)
                    {
                        const ParamEntry* tv = camAI->GetType()->_par->FindEntry("opticsMono");
                        if (tv && static_cast<int>(*tv) != 0)
                        {
                            const float aspect = static_cast<float>(GEngine->Width()) / std::max(1, GEngine->Height());
                            GEngine->ApplySightLens(0.5f * aspect, 0.5f, 2.0f, 0.0f, 0.0f, -1.0f, 1.0f);
                        }
                    }
                    camAI->DrawCameraCockpit();
                    // (a tank's reticle, over the thermal picture too; not over the map)
                    if (!_map || !(_showMap || _forceMap))
                    {
                        camAI->DrawFireControl();
                        DrawAimStick();
                    }
                }

                // the goggles' view, when they are in use (not while aiming through
                // iron sights or a scope, nor through a night sight)
                if (person && person->IsNVWanted() && GEngine->GetNightVision() && !_nvSightOnly)
                {
                    person->DrawNVOptics();
                }
                // (the goggles going on or off: the view dark meanwhile)
                UpdateNvSwitch();
                if (const float dark = NvSwitchDarkness(); dark > 0)
                {
                    Draw2DPars pars;
                    pars.mip = GEngine->TextBank()->UseMipmap(GPreloadedTextures.New(TextureWhite), 0, 0);
                    pars.spec = NoZBuf | IsAlpha | IsAlphaFog | ClampU | ClampV;
                    pars.SetColor(PackedColor(Color(0, 0, 0, dark)));
                    Rect2DAbs all;
                    all.x = 0, all.y = 0, all.w = static_cast<float>(GEngine->Width()), all.h = static_cast<float>(GEngine->Height());
                    GEngine->Draw2D(pars, all);
                }

                _ui->DrawHUD(*_scene.GetCamera(), camAI, _camType);
            }
            else if (camVehicle)
            {
                camVehicle->DrawCameraCockpit();
            }
        }

        NetworkGameState state = GetNetworkManager().GetGameState();
        // MP score table: auto-shown at debriefing, and held-to-show during play while the
        // NetworkStats action (I) is down ??? the original behaviour. Drawn here inside the
        // HUD/UI 2D pass; drawing it after the cursor overlay (which ends the UI passes)
        // renders nothing.
        if (state == NGSDebriefing || (state == NGSPlay && input.GetAction(UANetworkStats, false)))
        {
            GStats.DrawMPTable(1.0f);
        }
#if _ENABLE_CHEATS
        void DrawNetworkStatistics();
        DrawNetworkStatistics();
#endif

        if (_options)
        {
            _options->DrawHUD(nullptr, 1);
        }
        if (_userDlg)
        {
            _userDlg->DrawHUD(nullptr, 1);
        }
        if (_channel)
        {
            _channel->DrawHUD(nullptr, 1);
        }
        if (_chat)
        {
            _chat->DrawHUD(nullptr, 1);
        }
        if (_voiceChat)
        {
            _voiceChat->DrawHUD(nullptr, 1);
        }
        GChatList.OnDraw();
        if (_warningMessage)
        {
            _warningMessage->OnDraw(nullptr, 1);
        }

        // Polymorphic cursor overlay ??? drawn last so the cursor
        // sits on top of all UI passes.  ViewerCursorOverlay paints
        // a ring; GameCursorOverlay walks the dialog stack and
        // calls the topmost ControlsContainer's DrawCursor.
        if (_cursorOverlay)
            _cursorOverlay->Draw(_engine);

        if (_mode == GModeNetware)
        {
            DrawConnectionQuality(GetNetworkManager().GetConnectionQuality());
        }

        if (IsSimulationEnabled())
        {
            if (_cutEffect)
            {
                _cutEffect->Draw();
            }
            if (_titleEffect)
            {
                _titleEffect->Draw();
            }
        }
    } // if (enableDraw)

    if (enableDraw)
    {
        GEngine->FinishDraw();
    }

    perf.Mark(Dev::FrameProfiler::PhaseHud);

    if (doSim)
    {
#if BACKGROUND_AI
        _secThread->FinishSecondary();
#else
        PerformAI(deltaT, noAccDeltaT);
#endif
        SimulateAllVehicles(deltaT, noAccDeltaT, camVehicle);
    }

    perf.Mark(Dev::FrameProfiler::PhaseAiVehicles);

    if (IsSimulationEnabled())
    {
        if (camInsideVehicle)
        {
            PerformSound(camInsideVehicle, deltaT);
        }
        else
        {
            PerformSound(nullptr, deltaT);
        }
    }

    GSoundScene->AdvanceAll(deltaT, !IsSimulationEnabled() || quiet); // sort and activate sounds
    if (GSoundsys)
    {
        GSoundsys->Commit(); // commit deferred settings
    }

    perf.Mark(Dev::FrameProfiler::PhaseSound);

    if (enableDraw)
    {
        GEngine->NextFrame();
    }

    perf.Mark(Dev::FrameProfiler::PhaseSwap);
    perf.EndFrame(Poseidon::gPerfDrawCalls);
    Dev::Stutter::EndFrame(perf.Frame(0));
    Poseidon::gPerfDrawCalls = 0;

#if _ENABLE_CHEATS
    static bool disableVis = false;
    if (input.GetCheat2ToDo(SDL_SCANCODE_Y))
    {
        disableVis = !disableVis;
        Foundation::GlobalShowMessage(500, "VisTests %s", disableVis ? "Off" : "On");
    }

#ifndef _DEBUG
#define REGULAR_FOOTPRINT 1
#endif

#if REGULAR_FOOTPRINT
    static DWORD lastSample = 0;
    if (GlobalTickCount() > lastSample + 60000)
    {
        void MemoryFootprint();
        MemoryFootprint();
        lastSample = GlobalTickCount();
    }
    if (input.GetCheat1ToDo(SDL_SCANCODE_O))
    {
        void MemoryFootprint();
        MemoryFootprint();
        lastSample = UINT_MAX;
    }
#else
    if (input.GetCheat1ToDo(SDL_SCANCODE_O))
    {
        void MemoryFootprint();
        MemoryFootprint();
    }
#endif

#endif

    if (doSim
#if _ENABLE_CHEATS
        && !disableVis
#endif
    )
    {
        Dev::Stutter::Scope timed(Dev::Stutter::Work::Sensors);
        GetSensorList()->SmartUpdateAll();
    }
}

void World::HandleVoiceChatShortcuts()
{
    if (GetNetworkManager().GetGameState() < NGSCreate ||
        !Poseidon::ShouldHandleMultiplayerChatShortcut(_chat != nullptr))
    {
        return;
    }

    auto& input = InputSubsystem::Instance();
    if (input.GetActionToDo(UAChat, true, false))
    {
        CreateChat();
    }

    if (!_voiceChat && input.GetAction(UAVoiceOverNetPushToTalk, false) > 0)
    {
        CreateVoiceChat(true);
    }

    if (!_voiceChat && input.GetActionToDo(UAVoiceOverNet, true, false))
    {
        CreateVoiceChat();
    }
}

// The armoured gunner's rate stick (_aimStickX/Y): a small ring where the
// mouse has put it, a line to it from the sight's centre; none while centred.
void World::DrawAimStick()
{
    if (!_aimStickOn || _camType != CamGunner)
    {
        return;
    }
    const float w = static_cast<float>(GEngine->Width()), h = static_cast<float>(GEngine->Height());
    const float reach = h * 0.25f;
    const float cx = w * 0.5f, cy = h * 0.5f;
    const float x = cx + _aimStickX * reach, y = cy - _aimStickY * reach;
    const PackedColor color(Color(1.0f, 1.0f, 1.0f, 0.55f));
    if (std::hypot(x - cx, y - cy) > 3)
    {
        GEngine->DrawLine(Line2DPixel(cx, cy, x, y), color, color);
    }
    const int around = 16;
    const float r = std::max(4.0f, h * 0.006f);
    for (int i = 0; i < around; i++)
    {
        const float a0 = 6.2831853f * i / around, a1 = 6.2831853f * (i + 1) / around;
        GEngine->DrawLine(Line2DPixel(x + std::cos(a0) * r, y + std::sin(a0) * r, x + std::cos(a1) * r, y + std::sin(a1) * r),
                          color, color);
    }
}
