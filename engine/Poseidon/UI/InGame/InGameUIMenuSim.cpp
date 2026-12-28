#include <Poseidon/AI/QuickCommand.hpp>
#include <Poseidon/Core/Application.hpp>
#include <Poseidon/Core/Config/UserConfig.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/UI/InGame/InGameUIImpl.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/Helicopter.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Detection/Detector.hpp>
#include <Poseidon/World/Entities/Vehicles/House.hpp>
#include <Poseidon/IO/Streams/QBStream.hpp>
#include <Poseidon/Network/Network.hpp>
#include <Random/randomGen.hpp>
#include <Poseidon/World/Scene/Camera/CameraHold.hpp>
#include <Poseidon/Dev/Diag/DiagModes.hpp>
#include <Poseidon/World/Entities/Infantry/MoveActions.hpp>
#include <Poseidon/World/Entities/Infantry/ManActs.hpp>
#include <Poseidon/IO/ParamFile/ParamFile.hpp>
#include <Poseidon/IO/Filesystem/Utf8Paths.hpp>
#include <Poseidon/Network/NetworkCustomAssets.hpp>
#include <Poseidon/Core/resincl.hpp>
#include <ctype.h>
#include <stdint.h>
#include <string.h>
#include <cmath>
#include <utility>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Containers/Array.hpp>
#include <Poseidon/Foundation/Containers/BoolArray.hpp>
#include <Poseidon/Foundation/Containers/StaticArray.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Math/MathOpt.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/Time/Time.hpp>
#include <Poseidon/Foundation/Types/LLinks.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>
#include <Poseidon/Foundation/platform.hpp>
#ifdef _WIN32
#include <io.h>
#endif
#include <SDL3/SDL_scancode.h>
#include <Poseidon/Foundation/Algorithms/Qsort.hpp>
#include <Poseidon/Game/Chat.hpp>

using namespace Poseidon;
namespace Poseidon
{

} // namespace Poseidon
#include <Poseidon/UI/Locale/StringtableExt.hpp>
#include <Poseidon/Foundation/Strings/Mbcs.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/Audio/SoundScene.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>

namespace Poseidon
{
RString GetUserDirectory();
}

// Global-scope symbols (defined outside namespace Poseidon); declared here so the
// in-namespace calls below resolve to the true global definitions via fall-through lookup.
void AddDropAllActions(AIUnit* unit, UIActions& actions);
void ActivateSensor(ArcadeSensorActivation activ);
Poseidon::RadioChannel* FindChannel(AIUnit* unit, int channel);
extern int MaxCustomSoundSize;

namespace Poseidon
{

// Forward declarations from inGameUI.cpp
enum IDS : int;
RString LocalizeString(IDS ids);
RString LocalizeString(int ids);
RString LocalizeString(const char* str);
RString Localize(RString str);
AIUnit* GetSelectedUnit(int i);
void SetSelectedUnit(int i, AIUnit* unit);
void ClearSelectedUnits();
bool IsEmptySelectedUnits();
PackedBoolArray ListSelectedUnits();
int ValidateWeapon(EntityAI* vehicle, int weapon);
bool CheckJoin(AIGroup* grp);
OLink<AIUnit>* GetGSelectedUnits();
Team GetTeam(int i);
#define COMMAND_TIMEOUT 480.0 // 8 min

static bool IsManual(EntityAI* veh, AIUnit* unit)
{
    if (!unit->IsPlayer())
    {
        return false;
    }

    if (!GWorld->PlayerManual())
    {
        return false;
    }
    if (GWorld->GetPlayerSuspended())
    {
        return false;
    }
    return true;
}

void InGameUI::RevealTarget(Target* tgt, float spot)
{
    AIUnit* unit = GWorld->FocusOn();
    if (!unit)
    {
        return;
    }
    EntityAI* vehicle = unit->GetVehicle();
    if (!vehicle)
    {
        return;
    }
    AIGroup* grp = unit->GetGroup();
    if (!grp)
    {
        return;
    }

    if (!tgt->isKnown || tgt->delay > Glob.time + 1 || tgt->FadingSpotability() < spot)
    {
        // report only targets that are not known

        tgt->isKnown = true;
        if (tgt->delay > Glob.time + 1)
        {
            tgt->delay = Glob.time + 1;
        }
        tgt->delaySensor = Glob.time - 5;
        tgt->idSensor = unit->GetPerson();
        tgt->lastSeen = Glob.time;
        // use current properties
        EntityAI* exact = tgt->idExact;
        tgt->position = exact->AimingPosition();
        tgt->speed = exact->Speed();
        tgt->posError = VZero;
        if (tgt->FadingSpotability() < spot)
        {
            tgt->spotability = spot;
            tgt->spotabilityTime = Glob.time;
        }
    }
    // if it is dead body of my group unit, report it
    EntityAI* obj = tgt->idExact;
    if (obj)
    {
        AIUnit* tgtUnit = obj->CommanderUnit();
        if (tgtUnit && tgtUnit->GetLifeState() != AIUnit::LSAlive && tgtUnit->GetGroup() == grp)
        {
            grp->SendUnitDown(unit, tgtUnit);
        }
        else if (obj->IsDammageDestroyed())
        {
            // check taregt side
            if (grp->GetCenter()->IsEnemy(obj->Vehicle::GetTargetSide()))
            {
                // if it is dead enemy, you may report it
                // but only when I killed him
                if ((tgt->idKiller == vehicle || tgt->idKiller == unit->GetPerson()) && tgt->timeReported <= TIME_MIN)
                {
                    if (grp->NUnits() > 1)
                    {
                        // send radio message
                        grp->SendObjectDestroyed(unit, tgt->type);
                    }
                    // mark as reported
                    tgt->timeReported = Glob.time;
                    tgt->posReported = tgt->position;
                }
            }
        }
    }
}

Target* InGameUI::CheckCursorTarget(Vector3& itPos, Vector3Par cursorDir, const Camera& camera, CameraType cam,
                                    bool knownOnly)
{
    AIUnit* unit = GWorld->FocusOn();
    AISubgroup* subgroup = unit->GetSubgroup();
    AIGroup* group = subgroup->GetGroup();
    EntityAI* vehicle = unit->GetVehicle();

    float maxVisDist = floatMax(vehicle->GetType()->GetIRScanRange(), TACTICAL_VISIBILITY);

    CollisionBuffer retVal;
    GLandscape->ObjectCollision(retVal, vehicle, nullptr, camera.Position(), camera.Position() + cursorDir * maxVisDist,
                                0, ObjIntersectView);
    // select first intersected object
    int minI = -1;
    float minT = 1e10;
    for (int i = 0; i < retVal.Size(); i++)
    {
        const CollisionInfo& info = retVal[i];
        if (!info.object)
        {
            continue;
        }
        if (info.under < minT)
        {
            minT = info.under;
            minI = i;
        }
    }
    Target* iTarget = nullptr;

    itPos = camera.Position();

#if 1
    if (minI >= 0)
    {
        // check intersection with land
        const CollisionInfo& info = retVal[minI];
        EntityAI* ai = dyn_cast<EntityAI, Object>(info.object);
        if (ai)
        {
            Vector3 iPos = info.object->WorldTransform().FastTransform(info.pos);
            Vector3 iDir = iPos - camera.Position();
            Vector3 iDirN = iDir.Normalized();
            float iDirSize = iDir * iDirN;
            Vector3 lPos;
            float isect = GLandscape->IntersectWithGroundOrSea(&lPos, camera.Position(), iDirN, 0, iDirSize * 1.1);
            // we know what is

            if (isect > iDirSize)
            {
                // no ground obstacle
                // check if we know the target
                if (knownOnly)
                {
                    iTarget = group->FindTarget(ai);
                }
                else
                {
                    iTarget = group->FindTargetAll(ai);
                }
                if (iTarget)
                {
                    itPos = iPos;
                }
                // GScene->DrawCollisionStar(iPos,1,PackedColor(Color(0,1,0)));
            }
            else
            {
                // ground occluding
                // GScene->DrawCollisionStar(lPos,0.5,PackedColor(Color(1,0,0)));
            }
        }
    }

    // if we are aiming at something directly, return it
    if (iTarget)
    {
        return iTarget;
    }
#endif

    // if not, we should use cursor range look-up

    float distNearest = 1e10;
    const TargetList& visibleList = *VisibleList();
    int i, n = visibleList.Size();
    for (i = 0; i < n; i++)
    {
        Target* tar = visibleList[i];

        TargetType* veh = tar->idExact;
        if (!veh)
        {
            continue; // invisible
        }

        if (tar->vanished
#if _ENABLE_CHEATS
            && !_showAll
#endif
        )
            continue; // invisible

        if (vehicle == veh)
        {
            if (_mode != UIStrategy)
            {
                continue;
            }
            if (GWorld->GetCameraType() < CamExternal)
            {
                continue;
            }
        }

        // static (mostly large) objects do not use range look-up
        if (veh->GetType()->IsKindOf(GWorld->Preloaded(VTypeStatic)))
        {
            continue;
        }

        if (knownOnly)
        {
            if (!tar->IsKnownBy(unit)
#if _ENABLE_CHEATS
                && !_showAll
#endif
            )
                continue;
        }
        else
        {
            // visible only
            // check distance to target
            float irRange = vehicle->GetType()->GetIRScanRange();
            if (!veh || !veh->GetType()->GetIRTarget())
            {
                irRange = 0;
            }
            float maxDistance = floatMax(irRange, TACTICAL_VISIBILITY);

            float dist2 = veh->Position().Distance2(vehicle->Position());
            if (dist2 > Square(maxDistance))
            {
                continue;
            }
            // check LOS to target
            float vis = GLandscape->Visible(vehicle, veh);
            if (vis < 0.25)
            {
                continue;
            }
        }

        Vector3Val pos = (
#if _ENABLE_CHEATS
            (_showAll || !knownOnly)
#else
            !knownOnly
#endif
                ? tar->idExact->AimingPosition()
                : tar->AimingPosition());
        Vector3Val dir = pos - camera.Position();

        float bounding = veh->GetShape()->GeometrySphere() * 0.5;

        // check nearest point on line camPos,cursorDir to target aiming position
        Vector3 cDir = cursorDir.Normalized();
        float nearestT = cDir * dir;
        saturateMax(nearestT, 0);
        Vector3 nearP = camera.Position() + cDir * nearestT;

        float distToObj = nearP.Distance(pos);
        // check if object is within cursor range
        float maxDist = bounding + 0.03 * camera.Left() * nearestT;
        if (distToObj < maxDist)
        {
            // GScene->DrawCollisionStar(nearP);
            if (distToObj < distNearest)
            {
                distNearest = distToObj;
                iTarget = tar;
                itPos = nearP;
            }
        }
    }
    return iTarget;
}

void InGameUI::SimulateHUDNonAI(const Camera& camera, Entity* vehicle, CameraType cam, float deltaT)
{
    auto& input = InputSubsystem::Instance();
    if (input.IsMouseCursorActive())
    {
        _worldCursorTime = Glob.uiTime;
    }

    _modeAuto = UIFire;
    _mode = UIFire;

    CameraHolder* camHolder = dyn_cast<CameraHolder, Object>(vehicle);
    if (camHolder && camHolder->GetManual())
    {
        // driver's vehicle is always local
        Vector3 weaponDir = GetCursorDirection();
        camHolder->AimDriver(weaponDir);
    }
}

void InGameUI::SimulateHUD(const Camera& camera, EntityAI* vehicle, CameraType cam, float deltaT)
{
    auto& input = InputSubsystem::Instance();
    if (input.GetActionToDo(UAHelp))
    {
        ShowLastHint();
    }

    AIUnit* unit = GWorld->FocusOn();
    if (!unit)
    {
        return;
    }
    AISubgroup* subgroup = unit->GetSubgroup();
    if (!subgroup)
    {
        return;
    }
    AIGroup* group = subgroup->GetGroup();
    if (!group)
    {
        return;
    }
    vehicle = unit->GetVehicle();
    PoseidonAssert(vehicle);
    if (!vehicle)
    {
        return;
    }

    ProcessMenu(camera, vehicle);

    if (GWorld->HasMap())
    {
        return;
    }

    if (!GWorld->Chat() && !GWorld->GetPlayerSuspended())
    {
        ProcessActions(unit);
    }

    // focus may changed !!!
    unit = GWorld->FocusOn();
    if (!unit)
    {
        return;
    }
    subgroup = unit->GetSubgroup();
    if (!subgroup)
    {
        return;
    }
    group = subgroup->GetGroup();
    if (!group)
    {
        return;
    }
    vehicle = unit->GetVehicle();
    PoseidonAssert(vehicle);
    if (!vehicle)
    {
        return;
    }

    bool isCommander = unit == vehicle->CommanderUnit();
    bool isPilot = unit == vehicle->PilotUnit();
    bool isGunner = unit == vehicle->GunnerUnit() && vehicle->IsGunner(cam);
    bool isObserver = unit == vehicle->ObserverUnit() && vehicle->IsGunner(cam);

    bool isGunnerFire = unit == vehicle->GunnerUnit();

    Transport* transport = unit->GetVehicleIn();
    bool vehicleCommander = (transport && transport->Commander() == unit->GetPerson());

    // bool commandsToGunner = transport->GunnerUnit()!=unit;
    // bool commandsToPilot = transport->PilotUnit()!=unit;

    if (input.IsMouseCursorActive())
    {
        _worldCursorTime = Glob.uiTime;
    }

    int nUnits = group->NUnits();
#if _ENABLE_CHEATS
    if (CHECK_DIAG(DECombat))
        SwitchToStrategy(vehicle);
    else
#endif
        if (vehicleCommander && transport->CommanderGunSlot() >= 0 &&
            (!transport->IsCommanderHidden() || transport->CommanderGunFromInside()))
    {
        // (out at his own machine gun, the T-72's NSVT: the fire button fires it,
        // no orders given with it; turned in, he commands again)
        SwitchToFire(vehicle);
    }
    else if (vehicleCommander && transport->IsManualFire() && transport->CommanderOverride() == 3)
    {
        // (the M1A1's commander firing the gun himself: no orders given, the
        // gunner's sight his through V, the gun his with the right button)
        SwitchToFire(vehicle);
    }
    else if (vehicleCommander)
    {
        SwitchToStrategy(vehicle);
    }
    else if (!unit->IsGroupLeader() || nUnits <= 1)
    {
        SwitchToFire(vehicle);
    }
    else if (!vehicle->IsCommander(cam))
    {
        SwitchToFire(vehicle);
    }
    else if (!vehicle->IsGunner(cam))
    {
        SwitchToStrategy(vehicle);
    }
    else if (IsEmptySelectedUnits())
    {
        SwitchToFire(vehicle);
    }
    else
    {
        SwitchToStrategy(vehicle);
    }

#if _ENABLE_CHEATS
    if (input.GetCheat1ToDo(SDL_SCANCODE_A))
    {
        _showAll = !_showAll;
        GlobalShowMessage(500, "ShowAll %s", _showAll ? "On" : "Off");
    }

    // show / hide status displays
    if (input.GetCheat1ToDo(SDL_SCANCODE_SEMICOLON))
    {
        bool show = !_showUnitInfo;
        ShowAll(show);
        GChatList.Enable(show);
    }

    if (input.GetCheat1ToDo(SDL_SCANCODE_APOSTROPHE))
    {
        ShowCursors(!_showCursors);
    }
#endif

    if (IsManual(vehicle, unit) && (isCommander || isGunnerFire) && !(transport && transport->AtCommanderGun(unit)))
    {
        // only commander can toggle weapons
        int weapon = vehicle->SelectedWeapon();
        bool weaponChanged = false;
        if (input.GetActionToDo(UAToggleWeapons))
        {
            // (grenades in hand: their next kind first, then the next weapon; 12-24)
            if (!vehicle->NextThrownKind(weapon))
            {
                weapon = vehicle->NextWeapon(weapon);
                weaponChanged = true;
                vehicle->FirstThrownKind(ValidateWeapon(vehicle, weapon));
            }
        }
        else if (weapon >= 0 && weapon < vehicle->NMagazineSlots())
        {
            const MagazineSlot& slot = vehicle->GetMagazineSlot(weapon);
            if (!slot._muzzle->_showEmpty && vehicle->EmptySlot(slot))
            {
                weapon = vehicle->NextWeapon(weapon);
                weaponChanged = true;
            }
        }

        if (weaponChanged)
        {
            weapon = ValidateWeapon(vehicle, weapon);
            SelectWeapon(unit, weapon);
        }
    }

    // list of visible objects
    const TargetList& visibleList = *VisibleList();
    int i, n = visibleList.Size();

    // find visible target with cursor on
    _target = nullptr;
    _housePos = -1;
    Vector3 housePosition = VZero;

    Vector3 cursorDir = GetCursorDirection();

    vehicle->LimitCursor(cam, cursorDir);

    if (input.GetActionToDo(UARevealTarget) && !GWorld->HasMap())
    { // no reset - some processing needs to be done yet
        Vector3 itPos;
        Target* manualTarget = CheckCursorTarget(itPos, cursorDir, camera, cam, false);

        if (manualTarget)
        {
            RevealTarget(manualTarget, 0.3);

            _target = manualTarget;

            // if some units are selected, xmit Target

            if (!IsEmptySelectedUnits())
            {
                if (group->GetCenter()->IsEnemy(manualTarget->side))
                {
                    group->SendTarget(manualTarget, false, false, ListSelectedUnits());
                    ClearSelectedUnits();
                }
            }
        }
    }

    if (!_target)
    {
        // check which object is showed by cursor
        Vector3 itPos;
        Target* iTarget = CheckCursorTarget(itPos, cursorDir, camera, cam, true);
        if (iTarget)
        {
            _target = iTarget;
            // check if we should look-up in-house positions

            _housePos = -1;

            // find nearest in-house position to the point we are aiming at
            EntityAI* veh = iTarget->idExact;
            const IPaths* house = veh->GetIPaths();
            float minDist2 = 1e10;
            if (house && house->NPos() > 0)
            {
                for (int j = 0; j < house->NPos(); j++)
                {
                    Vector3Val pos = house->GetPosition(house->GetPos(j));
                    float dist2 = pos.Distance2(itPos);
                    if (minDist2 > dist2)
                    {
                        minDist2 = dist2;
                        _housePos = j;
                        housePosition = pos;
                    }
                }
            }
        }
    }

    // check list of selected units
    bool notEmpty = false;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        AIUnit* u = GetSelectedUnit(i);
        if (u)
        {
            notEmpty = true;
            break;
        }
    }

    _modeAuto = _mode;
    if (_mode == UIStrategy && input.IsKeyDown(SDL_SCANCODE_LALT))
    {
        _modeAuto = UIStrategyWatch;
        if (_target)
        {
            if (_housePos >= 0)
            {
                _groundPoint = housePosition;
#if _ENABLE_CHEATS
                else if (_showAll && _target->idExact) _groundPoint = _target->idExact->AimingPosition();
#endif
            }
            else
            {
                _groundPoint = _target->AimingPosition();
            }
        }
        else
        {
            _groundPoint = GLOB_LAND->IntersectWithGroundOrSea(camera.Position(), cursorDir);
        }
    }
    else if (_target)
    {
        if (_housePos >= 0)
        {
            _groundPoint = housePosition;
#if _ENABLE_CHEATS
            else if (_showAll && _target->idExact) _groundPoint = _target->idExact->AimingPosition();
#endif
        }
        else
        {
            _groundPoint = _target->AimingPosition();
        }
        if (_mode == UIStrategy)
        {
            EntityAI* targetAI = _target.IdExact();
            if (targetAI)
            {
                if (!notEmpty)
                {
                    AIUnit* u = targetAI->CommanderUnit();
                    if (unit->IsGroupLeader() && u && u->GetGroup() == unit->GetGroup())
                    { // inside my group / subgroup
                        _modeAuto = UIStrategySelect;
                    }
                    if (vehicleCommander)
                    {
                        if (!group->GetCenter()->IsFriendly(_target->side))
                        {
                            // Enemy target - attack
                            _modeAuto = UIStrategyFire;
                        }
                        else
                        {
                            // no target - move
                            _modeAuto = UIStrategyMove;
                        }
                    }
                }
                else
                {
                    const VehicleType* target = GWorld->Preloaded(VTypeTarget);
                    if (_target->type->IsKindOf(target))
                    {
                        _modeAuto = UIStrategyAttack;
                    }
                    else if (group->GetCenter()->IsFriendly(_target->side))
                    { // Friendly target
                        Transport* targetTransport = dyn_cast<Transport>(targetAI);
                        if (targetTransport &&
                            (targetTransport->QCanIGetIn() || targetTransport->QCanIGetInCommander() ||
                             targetTransport->QCanIGetInGunner() || targetTransport->QCanIGetInCargo()))
                        { // empty vehicle
                            _modeAuto = UIStrategyGetIn;
                        }
                        else
                        {
                            AIUnit* u = targetAI->CommanderUnit();
                            if (unit->IsGroupLeader() && u && u->GetGroup() == unit->GetGroup())
                            { // inside my group / subgroup
                                _modeAuto = UIStrategySelect;
                            }
                            else
                            {
                                // outside my group
                                if (notEmpty)
                                {
                                    _modeAuto = UIStrategyMove;
                                }
                            }
                        }
                    }
                    else
                    { // enemy / neutral / unknown target
                        _modeAuto = UIStrategyAttack;
                    }
                }
            }
        }
        else if (_mode == UIFire)
        {
            _modeAuto = UIFirePosLock;
        }
    }
    else if (_lockTarget)
    {
        if (_mode == UIStrategy && !notEmpty)
        {
            _modeAuto = UIStrategyFire;
        }
    }
    else
    {
        _groundPoint = GLOB_LAND->IntersectWithGroundOrSea(camera.Position(), cursorDir);
    }
    _groundPointValid = camera.Position().Distance2(_groundPoint) < Square(2000);
    if (_groundPoint.Y() < -5)
    {
        _groundPointValid = false;
    }
    if (_groundPointValid)
    {
        _groundPointDistance = _groundPoint.Distance(vehicle->Position());
        if (_modeAuto == UIStrategy && (notEmpty || vehicleCommander))
        {
            _modeAuto = UIStrategyMove;
        }
    }

#if _ENABLE_CHEATS
    if (input.GetCheat1ToDo(SDL_SCANCODE_W))
    {
        if (_target.IdExact())
        {
            GWorld->SwitchCameraTo(_target.IdExact(), GWorld->GetCameraType());
            GWorld->UI()->ResetHUD();
        }
    }
#endif

    // A second gunner (the MH-60K's right door gunner), the pilot in command: his own gun
    if (!isCommander && transport && transport->Type()->CommanderIsGunner() && transport->AtCommanderGun(unit) &&
        IsManual(vehicle, unit) && !GWorld->HasMap())
    {
        const char* testAt = std::getenv("GP_TEST_COMFIRE"); // (tests: held from then)
        if (input.GetAction(UAFire) > 0 || input.GetFire() || input.GetMouseL() ||
            (testAt && Glob.time.toFloat() > std::atof(testAt)))
        {
            transport->FireWeapon(transport->CommanderGunSlot(), _lockTarget.IdExact());
        }
    }

    // Commander

    if (isCommander && IsManual(vehicle, unit))
    {
        if (!isPilot)
        {
            PoseidonAssert(transport);
            bool left = false, right = false;
            bool leftUp = false, rightUp = false;
            bool back = false;
            bool slow = false, forw = false, fast = false;
            if (input.GetActionToDo(UATurnLeft))
            {
                left = true;
            }
            if (_leftPressed && !input.GetAction(UATurnLeft))
            {
                _leftPressed = false;
                leftUp = true;
            }
            if (input.GetActionToDo(UATurnRight))
            {
                right = true;
            }
            if (_rightPressed && !input.GetAction(UATurnRight))
            {
                _rightPressed = false;
                rightUp = true;
            }
            if (input.GetActionToDo(UAMoveSlowForward))
            {
                slow = true;
            }
            if (input.GetActionToDo(UAMoveFastForward))
            {
                fast = true;
            }
            if (input.GetActionToDo(UAMoveForward))
            {
                if (input.GetAction(UATurbo))
                {
                    fast = true;
                }
                else
                {
                    forw = true;
                }
            }
            if (input.GetActionToDo(UAMoveBack))
            {
                back = true;
            }

            if (left)
            {
                if (transport->IsLocal())
                {
                    transport->SendSimpleCommand(SCLeft);
                }
                else
                {
                    RadioMessageVSimpleCommand msg(transport, SCLeft);
                    GetNetworkManager().SendRadioMessage(&msg);
                }
                _leftPressed = true;
            }
            if (right)
            {
                if (transport->IsLocal())
                {
                    transport->SendSimpleCommand(SCRight);
                }
                else
                {
                    RadioMessageVSimpleCommand msg(transport, SCRight);
                    GetNetworkManager().SendRadioMessage(&msg);
                }
                _rightPressed = true;
            }
            if (leftUp || rightUp)
            {
                // Vector3Val dir = transport->Direction();

                // predict orientation in estT
                const float estT = 0.35f;
                const Matrix3& orientation = transport->Orientation();
                Matrix3Val derOrientation = transport->AngVelocity().Tilda() * orientation;
                Matrix3Val estOrientation = orientation + derOrientation * estT;

                Vector3Val estDirection = estOrientation.Direction().Normalized();
                float azimut = atan2(estDirection.X(), estDirection.Z());

                if (transport->IsLocal())
                {
                    transport->SendStopTurning(azimut);
                }
                else
                {
                    RadioMessageVStopTurning msg(transport, azimut);
                    GetNetworkManager().SendRadioMessage(&msg);
                }
            }
            if (back)
            {
                if (transport->IsLocal())
                {
                    transport->SendSimpleCommand(SCKeyDown);
                }
                else
                {
                    RadioMessageVSimpleCommand msg(transport, SCKeyDown);
                    GetNetworkManager().SendRadioMessage(&msg);
                }
            }
            if (slow)
            {
                if (transport->IsLocal())
                {
                    transport->SendSimpleCommand(SCKeySlow);
                }
                else
                {
                    RadioMessageVSimpleCommand msg(transport, SCKeySlow);
                    GetNetworkManager().SendRadioMessage(&msg);
                }
            }
            if (forw)
            {
                if (transport->IsLocal())
                {
                    transport->SendSimpleCommand(SCKeyUp);
                }
                else
                {
                    RadioMessageVSimpleCommand msg(transport, SCKeyUp);
                    GetNetworkManager().SendRadioMessage(&msg);
                }
            }
            if (fast)
            {
                if (transport->IsLocal())
                {
                    transport->SendSimpleCommand(SCKeyFast);
                }
                else
                {
                    RadioMessageVSimpleCommand msg(transport, SCKeyFast);
                    GetNetworkManager().SendRadioMessage(&msg);
                }
            }
        }

        if (std::getenv("GPDBG_COMFIRE") && transport)
        {
            LOG_INFO(AI, "GPDBG comfire mouseL {} fire {} action {} manual {} strategy {} isGunner {} commander {} hidden {}",
                     input.GetMouseL(), input.GetFire(), input.GetAction(UAFire), transport->IsManualFire(),
                     ModeIsStrategy(_mode), isGunner, unit == transport->CommanderUnit(), transport->IsCommanderHidden());
        }
        if (std::getenv("GP_TEST_COMFIRE") && transport)
        {
            static float lastLog = -10;
            if (Glob.time.toFloat() - lastLog > 2)
            {
                lastLog = Glob.time.toFloat();
                LOG_INFO(AI, "GP test: map {} strategy {} commander {} gunner {} slot {} hidden {} cam {}", GWorld->HasMap(), ModeIsStrategy(_mode), unit == transport->CommanderUnit(),
                         isGunner, transport->CommanderGunSlot(), transport->IsCommanderHidden(),
                         static_cast<int>(GWorld->GetCameraType()));
            }
        }
        // the special action key (F, on foot the walk key): a pilot drops
        // flares; a tank's commander goes to his own gun or back to commanding
        if (transport && !GWorld->HasMap() && input.GetActionToDo(UASlow))
        {
            Helicopter* heli = dyn_cast<Helicopter>(transport);
            if (heli && unit == transport->PilotUnit())
            {
                heli->DropFlares();
            }
            else if (unit == transport->CommanderUnit() && transport->CommanderGunSlot() >= 0 &&
                     transport->CommanderGunTurnedIn()) // (the T-80's: the T-72's fired only turned out)
            {
                transport->ToggleCommanderGunStation();
            }
        }
        // (at it, the weapons key: its rate, the M85's high or low)
        if (!isGunner && transport && transport->AtCommanderGun(unit) && !GWorld->HasMap() &&
            input.GetActionToDo(UAToggleWeapons))
        {
            transport->ToggleCommanderGunRate();
        }
        // the commander turned in at his sight (commanderOverride): the right
        // button held brings the gun round to where he aims (the T-72's and
        // T-80's its traverse alone, the gunner laying it in elevation; the
        // M1A2's laid fully from the CITV; the M1A1's from the gunner's sight, his
        // own), the fire button with it firing it where the tank lets him (the
        // M1's); his gunner gone to load, the gun his without the right button
        bool comOverride = false, comFiresGun = false;
        if (!isGunner && transport && unit == transport->CommanderUnit() && transport->CommanderOverride() > 0 &&
            transport->IsCommanderHidden() && !(transport->CommanderGunFromInside() && transport->CommanderOverride() >= 2) &&
            (GWorld->GetCameraType() == CamGunner ||
             (GWorld->GetCameraType() == CamInternal && transport->CommanderOverride() == 1) || std::getenv("GP_TEST_COMLAY")) &&
            !GWorld->HasMap() && GScene && GScene->GetCamera())
        {
            const int mode = transport->CommanderOverride();
            const char* testLay = std::getenv("GP_TEST_COMLAY");   // (tests: held from then)
            const char* testFire = std::getenv("GP_TEST_COMLAYFIRE"); // (and fired from then)
            const float now = Glob.time.toFloat();
            const bool held = input.GetMouseR() || transport->CommanderHasTurret() || (testLay && now > std::atof(testLay));
            const bool fire = mode >= 2 && (input.GetMouseL() || input.GetAction(UAFire) > 0 || input.GetFire() ||
                                            (testFire && now > std::atof(testFire)));
            // (through the gunner's sight, his own picture the gun's: his aim
            // starts on the gun's line as he takes it)
            // (from his own view inside, not his sight: where his cursor points)
            const bool inSight = GWorld->GetCameraType() == CamGunner;
            // (through the gunner's sight, its picture the gun's own: his cursor
            // from the gun's line as he takes it, the gun following it)
            const bool gunnersSight = mode == 3 || transport->CommanderInGunnerSight();
            static bool heldBefore = false;
            if (gunnersSight && inSight && held && !heldBefore)
            {
                SetWorldCursor(GScene->GetCamera()->Direction());
            }
            heldBefore = held;
            Vector3 aim = gunnersSight || !inSight ? GetWorldCursor() : GScene->GetCamera()->Direction();
            // (tests: GP_TEST_COMLAYDIR=<x>,<z>, where he aims, level)
            if (const char* testDir = std::getenv("GP_TEST_COMLAYDIR"))
            {
                float x = 0, z = 1;
                std::sscanf(testDir, "%f,%f", &x, &z);
                aim = Vector3(x, 0, z).Normalized();
            }
            transport->CommanderLay(held, aim, _target, fire);
            comOverride = true;
            comFiresGun = held && mode >= 2;
            // (the override held (or the gun his, the gunner gone to load), his
            // clicks the gun's, not orders: the command mode's click to the driver
            // (move there) taken here before it sees it)
            if (held)
            {
                input.GetMouseLToDo();
            }
        }
        // the commander out at his own machine gun (the T-72's NSVT), or at it
        // from inside (F): the fire button fires it, where he looks
        if (!isGunner && transport && !comFiresGun && unit == transport->CommanderUnit() && transport->CommanderGunSlot() >= 0 &&
            (!transport->IsCommanderHidden() || transport->CommanderGunFromInside()))
        {
            const char* testAt = std::getenv("GP_TEST_COMFIRE"); // (tests: held from then)
            const bool testFire = testAt && Glob.time.toFloat() > std::atof(testAt);
            if ((input.GetAction(UAFire) > 0 || input.GetFire() || input.GetMouseL() || testFire) && !GWorld->HasMap() &&
                !ModeIsStrategy(_mode))
            {
                const bool fired = transport->FireWeapon(transport->CommanderGunSlot(), _lockTarget.IdExact());
                if (testFire)
                {
                    LOG_INFO(AI, "GP test: the commander's gun fired: {}", fired);
                }
            }
        }
        else if (!isGunner && transport)
        {
            // (the commander at his sight's override: above)
            if (comOverride)
            {
            }
            else if (transport->IsManualFire())
            {
                int weapon = vehicle->SelectedWeapon();
                weapon = ValidateWeapon(vehicle, weapon);
                if (weapon >= 0)
                {
                    const WeaponModeType* mode = vehicle->GetWeaponMode(weapon);
                    bool fire = false;
                    const Magazine* mag = vehicle->GetMagazineSlot(weapon)._magazine;

                    if (mode && mode->_autoFire && mag->_ammo > 0)
                    {
                        if (input.GetAction(UAFire) > 0 || input.GetFire())
                        {
                            fire = true;
                        }
                        if (
                            // in not driver, click can be command to driver
                            // rule is to fire only when target is locked
                            (_lockTarget || isPilot) && !GWorld->HasMap() &&
                            (!ModeIsStrategy(_mode) || _modeAuto == UIStrategyFire) && input.GetMouseLToDo())
                        {
                            fire = true;
                        }
                    }
                    else
                    {
                        fire = input.GetActionToDo(UAFire) || input.GetFireToDo();
                        if (
                            // in not driver, click can be command to driver
                            // rule is to fire only when target is locked
                            (_lockTarget || isPilot) && !GWorld->HasMap() && input.GetMouseL())
                        {
                            fire = true;
                        }
                    }
                    if (fire)
                    {
                        vehicle->FireWeapon(weapon, _lockTarget.IdExact());
                        if (transport)
                        {
                            const WeaponModeType* mode = transport->GetWeaponMode(weapon);
                            if (!mode || !mode->_autoFire)
                            {
                                transport->SetFirePrepare(true);
                            }
                        }
                    }
                }
            }
            else
            {
                bool fire = false;
                if (input.GetActionToDo(UAFire) || input.GetFireToDo())
                {
                    fire = true;
                }
                if (
                    // in not driver, click can be command to driver
                    // rule is to fire only when target is locked
                    (_lockTarget || isPilot) && !GWorld->HasMap() &&
                    (!ModeIsStrategy(_mode) || _modeAuto == UIStrategyFire) && input.GetMouseLToDo())
                {
                    fire = true;
                }
                if (fire)
                {
                    if (transport->IsLocal())
                    {
                        transport->SendSimpleCommand(SCKeyFire);
                    }
                    else
                    {
                        RadioMessageVSimpleCommand msg(transport, SCKeyFire);
                        GetNetworkManager().SendRadioMessage(&msg);
                    }
                }
            }

            if (input.GetActionToDo(UALockTarget) && !GWorld->HasMap())
            {
                if (_target.IdExact() && _target.IdExact() != vehicle && !_target->vanished)
                {
                    if (transport->IsLocal())
                    {
                        transport->SendTarget(_target);
                    }
                    else
                    {
                        RadioMessageVTarget msg(transport, _target);
                        GetNetworkManager().SendRadioMessage(&msg);
                    }
                    _lockTarget = _target;
                    _timeSendTarget = UITIME_MAX;
                    _lockAimValidUntil = Glob.uiTime - 60;
                }
                else
                {
                    if (transport->IsLocal())
                    {
                        transport->SendTarget(nullptr);
                    }
                    else
                    {
                        RadioMessageVTarget msg(transport, nullptr);
                        GetNetworkManager().SendRadioMessage(&msg);
                    }
                    _lockTarget = nullptr;
                    _timeSendTarget = UITIME_MAX;
                    _lockAimValidUntil = Glob.uiTime - 60;
                }
            }

            if (_lockTarget && Glob.uiTime >= _timeSendTarget)
            {
                if (transport->IsLocal())
                {
                    transport->SendTarget(_lockTarget);
                }
                else
                {
                    RadioMessageVTarget msg(transport, _lockTarget);
                    GetNetworkManager().SendRadioMessage(&msg);
                }
                _timeSendTarget = UITIME_MAX;
            }
        }
    }

    // Gunner

    if (isGunnerFire && IsManual(vehicle, unit))
    {
        if (vehicle->CanFire())
        {
            int weapon = vehicle->SelectedWeapon();
            weapon = ValidateWeapon(vehicle, weapon);
            if (weapon >= 0)
            {
                const WeaponModeType* mode = vehicle->GetWeaponMode(weapon);
                bool fire = false;
                const Magazine* mag = vehicle->GetMagazineSlot(weapon)._magazine;

                if (mode && mode->_autoFire && mag->_ammo > 0)
                {
                    fire = input.GetAction(UAFire) > 0 || input.GetFire();
                }
                else
                {
                    fire = input.GetActionToDo(UAFire) || input.GetFireToDo();
                }
                if (fire)
                {
                    vehicle->FireWeapon(weapon, _lockTarget.IdExact());
                    if (transport)
                    {
                        const WeaponModeType* mode = transport->GetWeaponMode(weapon);
                        if (!mode || !mode->_autoFire)
                        {
                            transport->SetFirePrepare(true);
                        }
                    }
                }
            }
        }
    }

    if (IsManual(vehicle, unit))
    {
        if (input.GetActionToDo(UALockTargets) || QuickCommand::TargetTapped())
        {
            // switch target - use target list (tactical display)
            if (input.IsKeyDown(SDL_SCANCODE_LSHIFT) || input.GetKey(SDL_SCANCODE_RSHIFT))
            {
                PrevTarget(vehicle);
            }
            else
            {
                NextTarget(vehicle);
            }
        }
    }
    else
    {
        Target* tgt = vehicle->GetFireTarget();
        if (!tgt)
        {
            tgt = unit->GetTargetAssigned();
        }
        if (tgt)
        {
            for (int i = 0; i < visibleList.Size(); i++)
            {
                Target* tar = visibleList[i];
                if (tar == tgt)
                {
                    _lockTarget = tar;
                    _timeSendTarget = UITIME_MAX;
                    break;
                }
            }
        }
        else
        {
            _lockTarget = nullptr;
        }
    }
    // react to mouse buttons
    if (ModeIsStrategy(_mode))
    {
        if (input.GetMouseLToDo())
        {
            _mouseDown = true;
            _mouseDownTime = Glob.uiTime + 0.2;
            _startSelection = GetCursorDirection();
            _fireEnabled = false;
        }
        else
        {
            if (_mouseDown)
            {
                Vector3 dir = GetCursorDirection();
                if (dir.Distance2(_startSelection) > Square(0.01) && Glob.uiTime >= _mouseDownTime)
                {
                    _mouseDown = false;
                    _dragging = true;
                }
                else if (!input.GetMouseL())
                {
                    _mouseDown = false;
                    IssueCommand(vehicle);
                    _menuType = MTNone;
                }
            }
            if (_dragging)
            {
                _endSelection = GetCursorDirection();
                if (!input.GetMouseL())
                {
                    AUTO_STATIC_ARRAY(OLink<AIUnit>, units, 64);
                    AUTO_STATIC_ARRAY(LinkTarget, enemies, 64);

                    Matrix4Val camInvTransform = camera.GetInvTransform();
                    Vector3 posStart = camInvTransform.Rotate(_startSelection);
                    Vector3 posEnd = camInvTransform.Rotate(_endSelection);
                    if (posStart.Z() > 0 && posEnd.Z() > 0)
                    {
                        float invZ = 1.0 / posStart.Z();
                        float xs = 0.5 * (1.0 + posStart.X() * invZ * camera.InvLeft());
                        float ys = 0.5 * (1.0 - posStart.Y() * invZ * camera.InvTop());
                        invZ = 1.0 / posEnd.Z();
                        float xe = 0.5 * (1.0 + posEnd.X() * invZ * camera.InvLeft());
                        float ye = 0.5 * (1.0 - posEnd.Y() * invZ * camera.InvTop());
                        if (xs > xe)
                        {
                            swap(xs, xe);
                        }
                        if (ys > ye)
                        {
                            swap(ys, ye);
                        }
                        int n = visibleList.Size();
                        for (int i = 0; i < n; i++)
                        {
                            Target& tar = *visibleList[i];
                            if (!tar.IsKnownBy(unit) || tar.vanished)
                            {
                                continue;
                            }
                            EntityAI* veh = tar.idExact;
                            if (!veh)
                            {
                                continue;
                            }
                            // check position
                            Vector3 dir = tar.AimingPosition() - camera.Position();
                            Vector3 pos = camInvTransform.Rotate(dir);
                            if (pos.Z() <= 0)
                            {
                                continue;
                            }
                            invZ = 1.0 / pos.Z();
                            float x = 0.5 * (1.0 + pos.X() * invZ * camera.InvLeft());
                            float y = 0.5 * (1.0 - pos.Y() * invZ * camera.InvTop());
                            if (x < xs)
                            {
                                continue;
                            }
                            if (x > xe)
                            {
                                continue;
                            }
                            if (y < ys)
                            {
                                continue;
                            }
                            if (y > ye)
                            {
                                continue;
                            }
                            AIUnit* u = veh->CommanderUnit();
                            if (u && u->GetGroup() == group)
                            {
                                if (u != unit)
                                {
                                    units.Add(u);
                                }
                            }
                            else if (group->GetCenter()->IsEnemy(tar.side))
                            {
                                enemies.Add(&tar);
                            }
                        }
                    }

                    if (input.IsKeyDown(SDL_SCANCODE_LSHIFT) || input.GetKey(SDL_SCANCODE_RSHIFT))
                    {
                        for (int i = 0; i < units.Size(); i++)
                        {
                            AIUnit* u = units[i];
                            int id = u->ID();
                            if (GetSelectedUnit(id - 1))
                            {
                                SetSelectedUnit(id - 1, nullptr);
                            }
                            else
                            {
                                SetSelectedUnit(id - 1, u);
                                _lastSelTime[id - 1] = Glob.uiTime;
                            }
                        }
                    }
                    else if (IsEmptySelectedUnits() || enemies.Size() == 0)
                    {
                        ClearSelectedUnits();
                        for (int i = 0; i < units.Size(); i++)
                        {
                            AIUnit* u = units[i];
                            int id = u->ID();
                            SetSelectedUnit(id - 1, u);
                            _lastSelTime[id - 1] = Glob.uiTime;
                        }
                    }
                    else
                    {
#if 1
                        Command cmd;
                        cmd._message = Command::AttackAndFire;
                        cmd._targetE = enemies[0];
                        cmd._destination = vehicle->Position();

                        for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
                        {
                            AIUnit* u = GetSelectedUnit(i);
                            if (u)
                            {
                                u->AssignTarget(enemies[0]);
                            }
                        }

                        if (CheckJoin(group))
                        {
                            cmd._context = Command::CtxUIWithJoin;
                            cmd._joinToSubgroup = group->MainSubgroup();
                        }
                        else
                        {
                            cmd._context = Command::CtxUI;
                        }

                        group->SendCommand(cmd, ListSelectedUnits());
#else
                        group->SendTarget(enemies[0], false, false, ListSelectedUnits());
                        group->SendTarget(enemies[0], false, true, ListSelectedUnits());
#endif
                        ClearSelectedUnits();
                    }
                    _dragging = false;
                }
            }
        }
    }
    else
    {
        bool fire = false;
        if (input.GetMouseLToDo())
        {
            _fireEnabled = true;
            fire = true;
        }
        // (tests: the fire button pressed once, at GP_TEST_GUNNERFIRE seconds)
        if (const char* at = std::getenv("GP_TEST_GUNNERFIRE"))
        {
            static bool fired = false;
            if (!fired && Glob.time.toFloat() > std::atof(at))
            {
                _fireEnabled = true;
                fire = fired = true;
            }
        }
        if (IsManual(vehicle, unit) && _fireEnabled && vehicle->CanFire() && isGunnerFire)
        {
            int weapon = vehicle->SelectedWeapon();
            weapon = ValidateWeapon(vehicle, weapon);
            if (weapon >= 0)
            {
                const WeaponModeType* mode = vehicle->GetWeaponMode(weapon);
                const Magazine* mag = vehicle->GetMagazineSlot(weapon)._magazine;
                if (mode && mode->_autoFire && mag->_ammo > 0)
                {
                    fire = input.GetMouseL() && !GWorld->HasMap();
                }
                // (held low: the trigger brings it up first)
                if (Man* man = dyn_cast<Man>(vehicle); fire && man && man->WeaponLowered())
                {
                    man->RaiseWeapon();
                    fire = false;
                }
                if (fire)
                {
                    // a seeker's lock: the missile at what it locked on
                    vehicle->FireWeapon(weapon, _seekerLocked ? _seekerLocked.GetLink() : _lockTarget.IdExact());
                    if (transport)
                    {
                        const WeaponModeType* mode = transport->GetWeaponMode(weapon);
                        if (!mode || !mode->_autoFire)
                        {
                            transport->SetFirePrepare(true);
                        }
                    }
                }
            }
        }
    }

    if (IsManual(vehicle, unit) && isGunnerFire && input.GetActionToDo(UALockTarget))
    {
        int weapon = vehicle->SelectedWeapon();
        weapon = ValidateWeapon(vehicle, weapon);
        if (weapon >= 0 && weapon < vehicle->NMagazineSlots())
        {
            if (_target.IdExact() && _target.IdExact() != vehicle && !_target->vanished)
            {
                const MagazineSlot& slot = vehicle->GetMagazineSlot(weapon);

                bool canLock = slot._muzzle->_canBeLocked == 2 ||
                               slot._muzzle->_canBeLocked == 1 && USER_CONFIG.IsEnabled(DTAutoGuideAT);

                if (canLock && vehicle->CanLock(_target.IdExact()))
                {
                    _lockTarget = _target;
                    _timeSendTarget = UITIME_MAX;
                }
            }
            else
            {
                _lockTarget = nullptr;
                _timeSendTarget = UITIME_MAX;
            }
        }
    }

    // a seeker launcher shouldered: it locks by itself
    if (IsManual(vehicle, unit) && isGunnerFire)
    {
        SeekerLock(vehicle, unit, visibleList, deltaT);
    }
    else
    {
        _seekerOn = nullptr;
        SeekerTone(0);
    }

    // follow selected target
    if (_lockTarget)
    {
        bool lockFound = false; //,targetFound=false;
        Target* oldTarget = _lockTarget;
        int weapon = vehicle->SelectedWeapon();
        weapon = ValidateWeapon(vehicle, weapon);
        if (weapon >= 0 && weapon < vehicle->NMagazineSlots())
        {
            const MagazineSlot& slot = vehicle->GetMagazineSlot(weapon);
            const Magazine* magazine = slot._magazine;
            const AmmoType* ammo = nullptr;
            if (magazine)
            {
                const MagazineType* type = magazine->_type;
                if (type && slot._mode >= 0 && type->_modes.Size() > 0)
                {
                    ammo = type->ModeFor(slot._mode, slot._muzzle)->_ammo;
                }
            }

            bool canLock = slot._muzzle->_canBeLocked == 2 ||
                           slot._muzzle->_canBeLocked == 1 && USER_CONFIG.IsEnabled(DTAutoGuideAT);

            if (ammo && (canLock || !IsManual(vehicle, unit)))
            {
                for (i = 0; i < n; i++)
                {
                    Target* tar = visibleList[i];
                    PoseidonAssert(tar->type);
                    if (!tar->type)
                    {
                        continue;
                    }
                    if (!tar->idExact)
                    {
                        continue;
                    }
                    if (!tar->idExact->LockPossible(ammo))
                    {
                        continue;
                    }
                    if (tar->idExact == _lockTarget.IdExact() && tar->IsKnownBy(unit))
                    {
                        _lockTarget = tar;
                        lockFound = true;
                        //_wantLock = true;
                    }
                }
            }
        }
        if (!lockFound || _lockTarget.IdExact() == vehicle)
        {
            if (oldTarget && oldTarget->idExact != vehicle)
            {
                if (!ModeIsStrategy(_mode))
                {
                    Vector3 norm = (oldTarget->AimingPosition() - vehicle->Position());
                    SetCursorDirection(norm.Normalized());
                }
            }
            _lockTarget = nullptr;
        }
    }

    // (a helicopter gunner's sight that holds and ranges on its own: the Mi-24's)
    if (transport)
    {
        transport->UpdateGunnerSight(isGunner && GWorld->GetCameraType() == CamGunner && !GWorld->HasMap());
    }

    // in aiming mode adjust weapons accordingly to aiming
    if (IsManual(vehicle, unit))
    {
        const float threshold2 = Square(0.0002);

        if (isGunner)
        {
            int weapon = vehicle->SelectedWeapon();
            weapon = ValidateWeapon(vehicle, weapon);

            // a static weapon in its sights (the gunner's view): W and S, A and D
            // (or the turn keys) nudge the aim finely, a degree a second
            if (cam == CamGunner && vehicle->GetType()->GetMaxSpeed() < 2)
            {
                const float up = input.GetAction(UAMoveForward) - input.GetAction(UAMoveBack);
                const float right = input.GetAction(UAMoveRight) - input.GetAction(UAMoveLeft) +
                                    input.GetAction(UATurnRight) - input.GetAction(UATurnLeft);
                if (std::fabs(up) > 0.01f || std::fabs(right) > 0.01f)
                {
                    const float step = 0.01745f * deltaT; // (1 degree a second)
                    const Vector3 dir = GetCursorDirection();
                    Vector3 side = VUp.CrossProduct(dir);
                    if (side.SquareSize() > 1e-6f)
                    {
                        side.Normalize();
                        Vector3 nudged = dir + side * (right * step) + VUp * (up * step);
                        nudged.Normalize();
                        SetCursorDirection(nudged);
                    }
                }
            }

            if (std::getenv("GPDBG_AIM") && GScene && GScene->GetCamera())
            {
                auto pitch = [&](Vector3Par d) { const Vector3 m = vehicle->DirectionWorldToModel(d); return std::atan2(m.Y(), std::hypot(m.X(), m.Z())) * 57.3f; };
                Vector3 from, line;
                const bool guided = vehicle->MissileSight(from, line);
                LOG_INFO(AI, "GPDBG aim cursor {:.1f} camera {:.1f} weapon {:.1f} line {:.1f} cam {}", pitch(GetCursorDirection()),
                         pitch(GScene->GetCamera()->Direction()), pitch(vehicle->GetWeaponDirection(weapon)),
                         guided ? pitch(line) : -999.0f, static_cast<int>(GWorld->GetCameraType()));
            }
            // (debug: the gunner's aim in the world, twice a second: GPDBG_AIMW)
            if (std::getenv("GPDBG_AIMW") && GScene && GScene->GetCamera())
            {
                static float loggedW = -10;
                if (Glob.time.toFloat() - loggedW > 0.5f)
                {
                    loggedW = Glob.time.toFloat();
                    auto yp = [](Vector3Par d) {
                        return std::pair(std::atan2(d.X(), d.Z()) * 57.3f, std::atan2(d.Y(), std::hypot(d.X(), d.Z())) * 57.3f);
                    };
                    const auto c = yp(GetCursorDirection()), e = yp(GScene->GetCamera()->Direction()),
                               w = yp(vehicle->GetWeaponDirection(weapon)), ww = yp(vehicle->GetWeaponDirectionWanted(weapon)),
                               n = yp(vehicle->Direction());
                    LOG_INFO(AI, "GPDBG aimw t {:.1f} weapon {} cursor {:.2f} {:.2f} camera {:.2f} {:.2f} gun {:.2f} {:.2f} wanted {:.2f} {:.2f} nose {:.2f} {:.2f} worldmode {} track {}",
                             Glob.time.toFloat(), weapon, c.first, c.second, e.first, e.second, w.first, w.second,
                             ww.first, ww.second, n.first, n.second, GetCursorMode(), transport && transport->SightTracking());
                }
            }
            // (tests: the gunner's aim set, degrees right and up of the vehicle's
            // nose: GP_TEST_GUNNERAIM=yaw,pitch)
            if (const char* aim = std::getenv("GP_TEST_GUNNERAIM"); aim && (std::getenv("GP_TEST_KEEPAIM") || !std::getenv("GP_TEST_GUNNERFIRE") || Glob.time.toFloat() <= std::atof(std::getenv("GP_TEST_GUNNERFIRE")) + 0.5f))
            {
                float yaw = 0, pitch = 0;
                if (std::sscanf(aim, "%f,%f", &yaw, &pitch) == 2)
                {
                    const float y = yaw * 0.0174533f, pt = pitch * 0.0174533f;
                    SetCursorDirection(vehicle->DirectionModelToWorld(
                        Vector3(std::sin(y) * std::cos(pt), std::sin(pt), std::cos(y) * std::cos(pt))));
                }
            }
            // (tests: the gunner's weapon chosen: GP_TEST_WEAPON=<slot>)
            if (const char* slot = std::getenv("GP_TEST_WEAPON"); slot && vehicle->SelectedWeapon() != std::atoi(slot) &&
                                                                  std::atoi(slot) < vehicle->NMagazineSlots())
            {
                vehicle->SelectWeapon(std::atoi(slot));
            }
            // (tests: the gunner tracking the nearest other vehicle, his aim on its
            // middle every frame: GP_TEST_TRACK=1)
            if (std::getenv("GP_TEST_TRACK") && GScene && GScene->GetCamera())
            {
                const Vector3 eye = GScene->GetCamera()->Position();
                const Entity* nearest = nullptr;
                float best = 3000.0f * 3000.0f;
                for (int i = 0; i < GWorld->NVehicles(); i++)
                {
                    const Entity* other = GWorld->GetVehicle(i);
                    const float d2 = other && other != vehicle ? other->Position().Distance2(eye) : FLT_MAX;
                    if (d2 > 100.0f && d2 < best && other->GetMass() > 1000)
                    {
                        best = d2, nearest = other;
                    }
                }
                if (nearest)
                {
                    const EntityAI* aimed = dyn_cast<const EntityAI>(nearest);
                    SetCursorDirection(((aimed ? aimed->AimingPosition() : nearest->Position() + VUp * 1.2f) - eye).Normalized());
                    if (std::getenv("GPDBG_SHELLPATH"))
                    {
                        LOG_INFO(AI, "GPDBG target {:.3f} at {:.2f} {:.2f} {:.2f}", Glob.time.toFloat(),
                                 nearest->Position().X(), nearest->Position().Y(), nearest->Position().Z());
                    }
                }
                static float logged = -10;
                if (Glob.time.toFloat() - logged > 1)
                {
                    logged = Glob.time.toFloat();
                    auto yaw = [&](Vector3Par d) { const Vector3 m = vehicle->DirectionWorldToModel(d); return std::atan2(m.X(), m.Z()) * 57.3f; };
                    LOG_INFO(AI, "GPDBG track {} vehicles, nearest {} at {:.0f} m, yaw cursor {:.2f} weapon {:.2f} target {:.2f}",
                             GWorld->NVehicles(), nearest ? static_cast<const char*>(nearest->GetDebugName()) : "none",
                             std::sqrt(best), yaw(GetCursorDirection()), yaw(vehicle->GetWeaponDirection(weapon)),
                             nearest ? yaw(nearest->Position() - eye) : 0.0f);
                }
            }
            // (his sight held on the ground: kept on its point as the vehicle moves)
            if (transport && transport->SightTracking() && GScene && GScene->GetCamera())
            {
                Vector3 held = GetCursorDirection();
                // (a pilot's own seeker locked, the A-10's Maverick: his aircraft
                // left to him, not turned after it; the seeker held on the
                // target within its gimbals, beyond them it loses it and is
                // back on the boresight)
                const bool seekerOnly = unit == vehicle->PilotUnit() && transport->SeekerGimbal() > 0;
                const Vector3 before = held;
                if (transport->TrackSight(GScene->GetCamera()->Position(), held))
                {
                    if (!seekerOnly)
                    {
                        SetCursorDirection(held);
                    }
                    else if (held.DotProduct(transport->Direction()) < std::cos(transport->SeekerGimbal()))
                    {
                        transport->ReleaseSight("Lock lost");
                    }
                }
                (void)before;
            }
            Vector3 weaponDir = GetCursorDirection();
            // (held on a point: a gun laid above it by its rounds' drop there, as
            // the Ka-50's and the AH-64's fire control lay them)
            if (transport && transport->SightTracking() && weapon >= 0 && weapon < vehicle->NMagazineSlots())
            {
                const MagazineSlot& slot = vehicle->GetMagazineSlot(weapon);
                const WeaponModeType* mode = vehicle->GetWeaponMode(weapon);
                if (mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotBullet && slot._magazine &&
                    slot._magazine->_type && slot._magazine->_type->_invInitSpeed > 0)
                {
                    const float dist = GScene->GetCamera()->Position().Distance(transport->SightPoint());
                    const float t = dist * slot._magazine->_type->_invInitSpeed;
                    // (a target tracked, not a point on the ground: laid where it
                    // will be when the rounds get there, its own speed times their
                    // time of flight; the Shilka's radar lock, an attack
                    // helicopter's gun on a moving vehicle or man; the owner 11-26)
                    Vector3 lead = VZero;
                    if (const EntityAI* tracked = transport->SightTargetEntity())
                    {
                        lead = tracked->Speed() * (t * 1.1f) - vehicle->Speed() * t;
                    }
                    weaponDir = (weaponDir * dist + lead + VUp * (0.5f * G_CONST * t * t)).Normalized();
                }
            }
            if (weaponDir.Distance2(vehicle->GetWeaponDirectionWanted(weapon)) > threshold2)
            {
                if (vehicle->IsLocal())
                {
                    vehicle->AimWeaponManDir(weapon, weaponDir);
                }
                else
                {
                    vehicle->AskForAimWeapon(weapon, weaponDir);
                    vehicle->AimWeaponManDir(weapon, weaponDir); // simulate directly
                                                                 // vehicle->WeaponTouched();
                }
            }
        } // if (isGunner)
        if (isObserver)
        {
            // (tests: the commander's view turned, degrees right and up from the
            // nose: GP_TEST_OBSAIM=yaw,pitch)
            if (const char* aim = std::getenv("GP_TEST_OBSAIM"))
            {
                float yaw = 0, pitch = 0;
                if (std::sscanf(aim, "%f,%f", &yaw, &pitch) == 2)
                {
                    const float y = yaw * 0.0174533f, pt = pitch * 0.0174533f;
                    SetCursorDirection(vehicle->DirectionModelToWorld(
                        Vector3(std::sin(y) * std::cos(pt), std::sin(pt), std::cos(y) * std::cos(pt))));
                }
            }
            Vector3 weaponDir = GetCursorDirection();
            // apply weapon adjustment to cursor direction
            // this depends on weapon type and current fov
            // if we look through optics, get current fov
            // soldier aims always
            if (weaponDir.Distance2(vehicle->GetEyeDirectionWanted()) > threshold2)
            {
                if (vehicle->IsLocal())
                {
                    vehicle->AimObserver(weaponDir);
                }
                else
                {
                    GetNetworkManager().AskForAimObserver(vehicle, weaponDir);
                    vehicle->AimObserver(weaponDir); // simulate directly
                }
            }
        } // if (isObserver)
        if (isPilot)
        {
            // driver's vehicle is always local
            Vector3 weaponDir = GetCursorDirection();
            // apply weapon adjustment to cursor direction
            // this depends on weapon type and current fov
            // if we look through optics, get current fov
            // soldier aims always
            vehicle->AimDriver(weaponDir);
        }
    }
    //_wantLock=( _lockTarget.idExact );

    if (input.GetActionToDo(UANightVision))
    {
        Person* person = unit->GetPerson();
        // (the AH-64's pilot: his PNVS's picture, in its box over his view)
        if (GWorld->IhadssPilot() && GWorld->GetCameraType() != CamGunner)
        {
            GWorld->TogglePnvs();
        }
        // (through a thermal sight: off, white hot, black hot)
        else if (GWorld->ThermalAvailable())
        {
            GWorld->CycleThermal();
        }
        // (a night channel: on, off)
        else if (GWorld->NightSightAvailable())
        {
            GWorld->ToggleNightSight();
        }
        else if (person->IsNVEnabled())
        {
            // (behind a fade to black and back: World::StartNvSwitch; the goggles' own
            // whine or click)
            PlayGRSound2D(person->IsNVWanted() ? "nvgOff" : "nvgOn");
            GWorld->StartNvSwitch(person, !person->IsNVWanted());
        }
    }
}

// The seeker's tone: a growl while it sees an aircraft, a steady tone once it
// has locked (CfgGRBullets seekerSearch, seekerLock).
void InGameUI::SeekerTone(int kind)
{
    if (kind == _seekerToneKind)
    {
        return;
    }
    _seekerToneKind = kind;
    _seekerTone.Free();
    const ParamEntry* config = Pars.FindEntry("CfgGRBullets");
    const ParamEntry* entry = config && kind ? config->FindEntry(kind == 1 ? "seekerSearch" : "seekerLock") : nullptr;
    if (entry && GSoundScene)
    {
        _seekerTone = GSoundScene->OpenAndPlay2D(GetSoundName(RString(*entry)), EffectTuning::SeekerToneVolume, 1);
    }
}

// A Stinger or a Strela shouldered: the aircraft held nearest the sight's
// centre (where the player looks through it), within EffectTuning::SeekerCircle
// and the missile's range, for SeekerLockTime is locked: the missile is fired
// at it. The lock holds while the aircraft stays within SeekerHold. (Any
// aircraft in the world: a seeker sees heat, not the group's target list.)
void InGameUI::SeekerLock(EntityAI* vehicle, AIUnit* unit, const TargetList& visible, float deltaT)
{
    using namespace EffectTuning;
    const int weapon = ValidateWeapon(vehicle, vehicle->SelectedWeapon());
    const WeaponModeType* mode = weapon >= 0 ? vehicle->GetWeaponMode(weapon) : nullptr;
    const AmmoType* ammo = mode ? mode->_ammo : nullptr;
    const Magazine* magazine = weapon >= 0 ? vehicle->GetMagazineSlot(weapon)._magazine : nullptr;
    const Camera* camera = GScene ? GScene->GetCamera() : nullptr;
    // (shouldered, or a vehicle's: the M6's Stingers, its gunner in his sight)
    const bool seekerSight = dyn_cast<Man>(vehicle) || GWorld->GetCameraType() == CamGunner;
    if (!ammo || !ammo->airLock || !magazine || magazine->_ammo <= 0 || !seekerSight || !camera)
    {
        _seekerOn = nullptr;
        _seekerLocked = nullptr;
        SeekerTone(0);
        vehicle->SetSeekerState(nullptr, 0);
        return;
    }
    const EntityType* air = GWorld->Preloaded(VTypeAir);
    const Vector3 from = camera->Position();
    const Vector3 dir = camera->Direction();
    const float range = std::max(ammo->maxControlRange, 500.0f);
    const float lockedCos = std::cos(SeekerHold * H_PI / 180), circleCos = std::cos(SeekerCircle * H_PI / 180);
    EntityAI* best = nullptr;
    float bestCos = circleCos, nearestCos = -1, nearestD = 0;
    bool lockHeld = false;
    int aircraft = 0;
    for (int i = 0; i < GWorld->NVehicles(); i++)
    {
        EntityAI* who = dyn_cast<EntityAI>(GWorld->GetVehicle(i));
        if (!who || who == vehicle || who->IsDammageDestroyed() || !air || !who->GetType()->IsKindOf(air))
        {
            continue;
        }
        const Vector3 at = who->AimingPosition();
        if (at.Y() < GLandscape->SurfaceYAboveWater(at.X(), at.Z()) + 3)
        {
            continue; // on the ground: not against the sky
        }
        const Vector3 to = at - from;
        const float d = to.Size();
        if (d < 1 || d > range)
        {
            continue;
        }
        aircraft++;
        const float c = dir.DotProduct(to / d);
        if (c > nearestCos)
        {
            nearestCos = c;
            nearestD = d;
        }
        if (_seekerLocked == who && c > lockedCos)
        {
            lockHeld = true;
        }
        if (c > bestCos)
        {
            bestCos = c;
            best = who;
        }
    }
    if (_seekerLocked && !lockHeld)
    {
        _seekerLocked = nullptr; // gone from the seeker
    }
    if (!best)
    {
        _seekerOn = nullptr;
        _seekerTime = 0;
    }
    else if (_seekerOn != best)
    {
        _seekerOn = best;
        _seekerTime = 0;
    }
    else
    {
        _seekerTime += deltaT;
        if (_seekerTime >= SeekerLockTime && _seekerLocked != best)
        {
            _seekerLocked = best;
            LOG_INFO(AI, "Seeker: locked on {} at {:.0f} m", (const char*)best->GetDebugName(),
                     best->AimingPosition().Distance(from));
        }
    }
    if (Glob.time.toFloat() >= _seekerLog)
    {
        _seekerLog = Glob.time.toFloat() + 3;
        LOG_INFO(AI, "Seeker: {} aircraft within {:.0f} m, nearest the sight {:.1f} deg off at {:.0f} m{}", aircraft,
                 range, nearestCos > -1 ? std::acos(std::min(1.0f, nearestCos)) * 180 / H_PI : 0.0f, nearestD,
                 _seekerLocked ? ", locked" : _seekerOn ? ", tracking" : "");
    }
    SeekerTone(_seekerLocked ? 2 : _seekerOn ? 1 : 0);
    vehicle->SetSeekerState(_seekerLocked ? _seekerLocked.GetLink() : _seekerOn.GetLink(), _seekerLocked ? 2 : _seekerOn ? 1 : 0);
}

void InGameUI::SwitchToStrategy(EntityAI* vehicle)
{
    if (!ModeIsStrategy(_mode))
    {
        _modeAuto = _mode = UIStrategy;
        _worldCursorTime = Glob.uiTime;

        _dragging = false;
        _mouseDown = false;
    }
}

void InGameUI::SwitchToFire(EntityAI* vehicle)
{
    if (ModeIsStrategy(_mode))
    {
        _modeAuto = _mode = UIFire;
        // set cursor to current weapon direction
        int weapon = vehicle->SelectedWeapon();
        weapon = ValidateWeapon(vehicle, weapon);

        if (vehicle)
        {
            AIUnit* unit = GWorld->FocusOn();
            bool isObserver = unit && unit == vehicle->ObserverUnit();
            bool isGunner = unit && unit == vehicle->GunnerUnit();

            if (isObserver)
            {
                SetCursorDirection(vehicle->GetEyeDirection());
            }
            else if (isGunner && weapon >= 0)
            {
                SetCursorDirection(vehicle->GetWeaponDirection(weapon));
            }
            else
            {
                SetCursorDirection(vehicle->Direction());
            }
            _worldCursorTime = Glob.uiTime;
        }

        _dragging = false;
        _mouseDown = false;
    }
}

void InGameUI::SelectWeapon(AIUnit* unit, int weapon)
{
    EntityAI* vehicle = unit->GetVehicle();
    vehicle->SelectWeaponCommander(unit, weapon);
}

int CmpStringI(const RString* str1, const RString* str2)
{
    return stricmp(*str1, *str2);
}

// RscMainMenu can be missing the movement command sub-menu when a mission's
// description.ext overrides/breaks the in-game command menu config — FindMenu then
// returns null. PoseidonAssert does not halt a release build, so guard the deref and
// skip the movement-command wiring instead of crashing on a null menu. Extracted as a
// static helper so the null path is unit-testable without a full InGameUI.
void InGameUI::WireMovementCommandMenu(Menu* menuMain)
{
    Menu* menuDist = menuMain->FindMenu(CMD_MOVE_FIRST, true);
    PoseidonAssert(menuDist);
    Menu* menuDir = menuDist ? menuDist->_parent : nullptr;
    PoseidonAssert(menuDir);
    if (!menuDir)
    {
        LOG_WARN(UI, "InGameUI::InitMenu: RscMainMenu has no movement command menu — skipping move-menu wiring");
        return;
    }
    int offset = CMD_MOVE_FIRST;
    for (int i = 0; i < N_MOVE_DIR; i++)
    {
        Menu* menuDistInner = menuDir->_items[i]->_submenu;
        for (int j = 0; j < N_MOVE_DIST; j++)
        {
            MenuItem* item = menuDistInner->_items[j];
            item->_cmd = offset++;
            menuDistInner->NotifySubmenuCommandAdded(item->_cmd);
        }
    }
}

void InGameUI::InitMenu()
{
    _menuMain = new Menu();
    _menuMain->Load(&(Res >> "RscMainMenu"));
    _menuType = MTNone;
    _menuCurrent = _menuMain;

    WireMovementCommandMenu(_menuMain);

    AUTO_STATIC_ARRAY(RString, sounds, 32);
    const RString soundDir = Poseidon::GetUserDirectory() + RString("Sound/");
    for (const Poseidon::DirectoryEntryUtf8& entry : Poseidon::ListDirectoryEntriesUtf8(soundDir))
    {
        if (!entry.isDirectory)
        {
            if (entry.size <= static_cast<unsigned>(MaxCustomSoundSize))
            {
                sounds.Add(entry.name.c_str());
            }
        }
    }
    int n = sounds.Size();
    if (n > 0)
    {
        QSort(sounds.Data(), n, CmpStringI);
        saturateMin(n, 10);
        MenuItem* item = _menuMain->Find(CMD_RADIO_CUSTOM, true);
        if (!item || !item->_submenu)
        {
            LOG_WARN(UI, "InGameUI::InitMenu: RscMainMenu has no custom radio submenu — skipping custom sounds");
            return;
        }
        Menu* menuRadio = item->_submenu;
        _customRadio.Realloc(n);
        _customRadio.Resize(n);
        for (int i = 0; i < n; i++)
        {
            _customRadio[i] = sounds[i];
            const RString menuText = Poseidon::BuildNetworkCustomRadioMenuText(sounds[i]);
            int key = SDL_SCANCODE_1 + i;
            int cmd = CMD_RADIO_CUSTOM_1 + i;
            char ch[2];
            ch[0] = i == 9 ? '0' : '1' + i;
            ch[1] = 0;
            menuRadio->_items.Insert(i, new MenuItem(menuText, key, ch, (Menu*)nullptr, cmd));
            menuRadio->NotifySubmenuCommandAdded(cmd);
        }
    }
    else
    {
        _menuMain->EnableCommand(CMD_RADIO_CUSTOM, false);
    }
}

void InGameUI::ToggleSelection(AIGroup* grp, int id)
{
    // check if there is unit id in grp
    AIUnit* u = grp->UnitWithID(id);

    if (!u || u == grp->Leader())
    {
        // make menu visible
        _menuType = MTMain;
        ShowMenu();
    }

    if (GetSelectedUnit(id - 1))
    {
        SetSelectedUnit(id - 1, nullptr);
    }
    else
    {
        SetSelectedUnit(id - 1, u);
    }
}

void InGameUI::SetSemaphore(AIUnit* unit, AI::Semaphore status)
{
    if (!unit)
    {
        return;
    }
    AIGroup* group = unit->GetGroup();
    if (!group)
    {
        return;
    }
    if (unit->IsGroupLeader())
    {
        group->SendSemaphore(status, ListSelectedUnits());
    }
}

void InGameUI::SetBehaviour(CombatMode mode)
{
    OLink<AIUnit>* GSelectedUnits = GetGSelectedUnits();
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        AIUnit* u = GSelectedUnits[i];
        if (u)
        {
            u->SetCombatModeMajor(mode);
        }
    }
}

void InGameUI::SetUnitPosition(AIUnit* unit, UnitPosition status)
{
    if (!unit)
    {
        return;
    }
    AIGroup* group = unit->GetGroup();
    if (!group)
    {
        return;
    }
    if (unit->IsGroupLeader())
    {
        group->SendState(new RadioMessageUnitPos(group, ListSelectedUnits(), status));
    }
    ClearSelectedUnits();
}

void InGameUI::SetFormationPos(AIUnit* unit, AI::FormationPos status)
{
    if (!unit)
    {
        return;
    }
    AIGroup* group = unit->GetGroup();
    if (!group)
    {
        return;
    }
    if (unit->IsGroupLeader())
    {
        group->SendState(new RadioMessageFormationPos(group, ListSelectedUnits(), status));
    }
    ClearSelectedUnits();
}

void InGameUI::ShowHint(RString hint)
{
    _hint->SetHint(hint);
    _hintTime = Glob.uiTime;
    if (hint.GetLength() > 0 && _hintSound.name.GetLength() > 0)
    {
        IWave* wave = GSoundScene->OpenAndPlayOnce2D(_hintSound.name, _hintSound.vol, _hintSound.freq, false);
        if (wave)
        {
            wave->SetKind(WaveMusic); // UI sounds considered music???
            GSoundScene->AddSound(wave);
        }
    }
}

} // namespace Poseidon
