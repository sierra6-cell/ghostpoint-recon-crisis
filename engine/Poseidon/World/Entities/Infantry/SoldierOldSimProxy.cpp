#include <Poseidon/World/Entities/Infantry/Ragdoll.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOldCommon.hpp>
#include <Poseidon/AI/CrewServed.hpp>
#include <Poseidon/World/Entities/Weapons/ReticleLight.hpp>
#include <Poseidon/World/Entities/Weapons/ScopeEyepiece.hpp>
#include <Poseidon/Core/Application.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <Poseidon/UI/Settings/AspectRatio.hpp>
#include <Poseidon/Foundation/Algorithms/Qsort.hpp>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Common/GamePaths.hpp>
#include <Poseidon/Foundation/Containers/Array.hpp>
#include <Poseidon/Foundation/Containers/BankArray.hpp>
#include <Poseidon/Foundation/Containers/StaticArray.hpp>
#include <Poseidon/Foundation/Enums/EnumNames.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Memory/FastAlloc.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/Time/Time.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>
#include <Poseidon/Foundation/Types/RemoveLinks.hpp>
#include <Poseidon/Foundation/platform.hpp>
#include <Random/randomGen.hpp>

namespace Poseidon
{
using namespace Foundation;
using Foundation::EnumName;

bool Man::BipodOpen(const WeaponType* weapon) const
{
    if (!weapon || !weapon->_bipod || _currentWeapon < 0 || _currentWeapon >= NMagazineSlots() ||
        GetMagazineSlot(_currentWeapon)._weapon != weapon)
    {
        return false;
    }
    return GetHandlingStance() == WeaponHandling::Stance::Prone || _nearCover;
}

WeaponType::PartState Man::PartStateOf(const WeaponType* weapon) const
{
    WeaponType::PartState state;
    state.bipodOpen = BipodOpen(weapon);
    // (a rifle grenade on the muzzle: there while its launcher is loaded)
    if (weapon && weapon->_model && (weapon->HasLauncher() || weapon->_hasRifleGrenade))
    {
        state.launchSight = _launchSight * _launchSight * (3 - 2 * _launchSight);
        bool launcherLoaded = false;
        for (int i = 0; i < NMagazineSlots(); i++)
        {
            const MagazineSlot& slot = GetMagazineSlot(i);
            if (slot._weapon == weapon && weapon->_muzzles.Size() > 1 && slot._muzzle == weapon->_muzzles[1] &&
                slot._magazine)
            {
                launcherLoaded = true;
                state.launchRound = slot._magazine->_ammo > 0;
                state.launchCase = !state.launchRound;
            }
        }
        // (a rifle grenade: on the muzzle only while it is the muzzle chosen, as no
        // round can be fired through it; there as soon as it is chosen, while he has one)
        if (weapon->_hasRifleGrenade && weapon->_muzzles.Size() > 1)
        {
            const bool chosen = _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() &&
                                GetMagazineSlot(_currentWeapon)._weapon == weapon &&
                                GetMagazineSlot(_currentWeapon)._muzzle == weapon->_muzzles[1];
            if (!chosen)
            {
                state.launchRound = false;
            }
            else if (!launcherLoaded)
            {
                for (int i = 0; i < NMagazines() && !state.launchRound; i++)
                {
                    const Magazine* magazine = GetMagazine(i);
                    state.launchRound = magazine && magazine->_ammo > 0 && weapon->_muzzles[1]->CanUse(magazine->_type);
                }
            }
        }
        if (LauncherHandled() == weapon)
        {
            // (the spent one falls out: a thing of its own, SimulateLaunch)
            const LauncherReload::Times& when = LauncherReload::Of[std::clamp(_gestureStance, 0, 2)];
            state.launchSlid = LauncherReload::Slid(when, _gestureTime);
            const bool out = LauncherReload::CaseOut(when, _gestureTime);
            state.launchRound = state.launchRound && !out;
            state.launchCase = state.launchCase && !out;
            if (_gestureTime >= when.out)
            {
                state.launchRound = true;
                const Matrix4 in =
                    weapon->LauncherOpened(_gestureTime < when.in ? LauncherReload::Travel : state.launchSlid);
                const Matrix4 on = WeaponOnGun(weapon);
                state.launchRoundMoved = _gestureTime < when.in ? on.InverseGeneral() * _launchHeld * on * in : in;
            }
        }
    }
    if (weapon && PumpWeapon() == weapon)
    {
        state.pumpBack = PumpAction::Back(_pumpTime);
    }
    for (int i = 0; weapon && i < NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = GetMagazineSlot(i);
        if (slot._weapon != weapon || (weapon->_muzzles.Size() > 0 && slot._muzzle != weapon->_muzzles[0]))
        {
            continue;
        }
        state.ammo = slot._magazine ? static_cast<int>(slot._magazine->_ammo) : 0;
        // (the reload is this muzzle's: with its launcher loaded, the rifle's
        // own magazine stays in; the owner 12-12)
        const bool ownMuzzle = _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() &&
                               GetMagazineSlot(_currentWeapon)._weapon == weapon &&
                               GetMagazineSlot(_currentWeapon)._muzzle == slot._muzzle;
        // (putting the new belt in: from the reload's start to the magazine's being ready)
        state.reloading = (slot._magazine && slot._magazine->_reloadMagazine > 0) ||
                          (ownMuzzle && IsActionInProgress(MFReload));
        // a double magazine turned over stays in sight, in his hand; the pair
        // the other way round from its moving over on
        const bool flipping = ownMuzzle && _gestureAction == GestureMagFlip;
        state.reloading = state.reloading && !flipping;
        state.magazineFlipped = _doubleMagFlipped && !(flipping && _gestureTime < MagFlip::SwapAt(weapon->DoubleMagazineMove().turns));
        // (an MP5's handle stays forward but in an empty reload, below; the owner 12-13)
        state.cockingBack = weapon->_hasCocking ? 0 : -1;
        // (pulled back to clear a stoppage: in its rear place once past half way)
        if (weapon->_hasCocking && ClearingStoppage() && ClearKind(weapon) == StoppageClear::Tube)
        {
            // (folded out only once the hand has it and starts to pull: 12-25, it opened as the
            // hand set off)
            state.cockingBack = ClearPulled(weapon) > ClearTravel(weapon) * 0.5f;
            state.cockingOpen = ClearPulled(weapon) > 0.002f;
        }
        // (how far his reload animation is, with the weapon in his hands)
        if (_gestureContext && _gestureContext->function == MFReload && ownMuzzle)
        {
            state.reloadPhase = std::clamp(_gestureTime, 0.0f, 1.0f);
            // (the magazine in his hand but while it is at the pouch; the new
            // one of a double magazine the first way round)
            if (MagazineHandled() == weapon)
            {
                const MagReload::Times& at = MagReload::Of[std::clamp(_gestureStance, 0, 2)];
                state.magazineByHand = true;
                state.magazineAway = _gestureTime >= at.away && _gestureTime < at.out;
                state.magazineFlipped = state.magazineFlipped && _gestureTime < at.away;
            }
            if (PistolReloaded() == weapon)
            {
                const PistolAction::Pouch& pouch = PistolAction::AtPouch[std::clamp(_gestureStance, 0, 2)];
                state.magazineByHand = true;
                state.magazineAway = _gestureTime >= pouch.from && _gestureTime < pouch.to;
            }
            // (an empty MP5's handle: up in its notch until it is slapped)
            if (CockingWeapon() == weapon)
            {
                using namespace MagazineGripping;
                state.cockingBack = _cockTime >= CockingHandle::Swap && _boltCatchTime < BoltCatch::Slap;
                // (folded out as the pull starts, the hand on it by then: 12-25)
                state.cockingOpen = _cockTime >= CockingHandle::Pull && _cockTime < CockingHandle::Swap;
            }
        }
        // (the links of a belt that stays in one piece, until the empty one has slid out)
        if (slot._magazine && weapon->HasFeedCover() && weapon->_beltPlace.fromRight)
        {
            state.links = std::clamp(slot._magazine->Fired(), 0, weapon->_beltPlace.links);
            if (state.ammo <= 0)
            {
                state.linksFallen = BeltRight::Fallen(
                    weapon->_beltPlace, weapon == _lastBulletWeapon ? Glob.uiTime - _lastBulletTime : -1.0f);
            }
            state.portOpen = BeltRight::PortOpen(state.links, state.linksFallen, 0);
        }
        if (ownMuzzle && BeltWeapon() == weapon)
        {
            BeltParts(state, weapon);
        }
        // another weapon's magazine in it (the weapon's own is its muzzle's first)
        state.foreignMagazine = slot._magazine && slot._muzzle->_magazines.Size() > 0 &&
                                slot._magazine->_type != slot._muzzle->_magazines[0];
        if (slot._magazine)
        {
            state.magazine = RString(slot._magazine->_type->GetName());
            state.magazine.Lower();
        }
        // its firing mode: the one it is set to, when it is in his hands
        const MagazineSlot& set = _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() &&
                                          GetMagazineSlot(_currentWeapon)._weapon == weapon
                                      ? GetMagazineSlot(_currentWeapon)
                                      : slot;
        if (set._magazine && set._mode >= 0 && set._magazine->_type->_modes.Size() > 0)
        {
            RString mode = set._magazine->_type->ModeFor(set._mode, set._muzzle)->GetName();
            mode.Lower();
            state.mode = mode;
        }
        // a loaded weapon's reload, how far through: alone, his reload's
        // animation the first part of it (as long as it is against the hold
        // after it, CrewServed::AloneHold), the hold the rest; with his
        // assistant loading it, the reload's time alone
        if (weapon->LoadSequence())
        {
            const GestureInfo* gesture = ActiveGesture();
            const bool inHands = _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() &&
                                 GetMagazineSlot(_currentWeapon)._weapon == weapon;
            if (inHands && gesture && gesture->speed > 0 && _gestureContext && _gestureContext->function == MFReload)
            {
                const float animation = 1 / gesture->Speed(_gestureStance);
                const float hold = std::max(CrewServed::AloneHold(this, weapon) * GetInvAbility(), 0.01f);
                _loadFrom = animation / (animation + hold);
                _loadMagazine = nullptr;
                state.loadProgress = std::clamp(_gestureTime, 0.0f, 1.0f) * _loadFrom;
            }
            else if (slot._magazine && slot._magazine->_reloadMagazine > 0)
            {
                const float left = slot._magazine->_reloadMagazine;
                if (slot._magazine.GetRef() != _loadMagazine || left > _loadTotal)
                {
                    _loadMagazine = slot._magazine.GetRef();
                    _loadTotal = left;
                }
                state.loadProgress = _loadFrom + (1 - _loadFrom) * (1 - left / std::max(_loadTotal, 0.01f));
            }
            else
            {
                _loadMagazine = nullptr;
                _loadFrom = 0;
            }
        }
        break;
    }
    return state;
}

bool Man::CastProxyShadow(int level, int index) const
{
    return true;
}

LODShapeWithShadow* Man::GogglesShape(const ProxyObject& proxy) const
{
    if (LODShapeWithShadow* own = Type()->_nvgShape)
    {
        return own;
    }
    return proxy.obj ? proxy.obj->GetShape() : nullptr;
}

bool Man::ShowGoggles(LODShapeWithShadow* shape) const
{
    const ManType* type = Type();
    if (shape && shape != type->_gogglesShape)
    {
        type->_gogglesShape = shape;
        type->_gogglesRaised.Init(shape, "pvs-7raised", nullptr);
        type->_gogglesDeployed.Init(shape, "pvs-7deployed", nullptr);
        type->_gogglesTwoWay = type->_gogglesRaised.GetSelection(0) >= 0 && type->_gogglesDeployed.GetSelection(0) >= 0;
    }
    const bool on = IsNVWanted() && IsNVEnabled();
    if (!shape || !type->_gogglesTwoWay)
    {
        return on; // (goggles seen only while worn over the eyes)
    }
    // raised on the helmet while carried, over the eyes while on
    for (int level = 0; level < shape->NLevels(); level++)
    {
        if (on)
        {
            type->_gogglesRaised.Hide(shape, level);
            type->_gogglesDeployed.Unhide(shape, level);
        }
        else
        {
            type->_gogglesRaised.Unhide(shape, level);
            type->_gogglesDeployed.Hide(shape, level);
        }
    }
    return _hasNVG;
}

Object* Man::GetProxy(LODShapeWithShadow*& shape, int level, Matrix4& transform, Matrix4& invTransform,
                      const FrameBase& parentPos, int i) const
{
    // draw visible guns / weapons
    Shape* sShape = _shape->LevelOpaque(level);
    const ManType* type = Type();

    const WeightInfo& weights = type->GetWeights();
    const AnimationRTWeights& wgt = weights[level];

    if (Type()->_nvGogglesProxyIndex[level] == i)
    {
        // night vision: the goggles, if they show
        if (!ShowGoggles(GogglesShape(sShape->Proxy(i))))
        {
            return nullptr;
        }
    }
    const ProxyObject& proxy = sShape->Proxy(i);
    const NamedSelection& sel = sShape->NamedSel(proxy.selection);
    int point = sel[0];
    PoseidonAssert(sel.Size() > 0);
    const AnimationRTWeight& wg = wgt[point];
    int matIndex = wg[0].GetSel();

    const WeaponType* weapon = nullptr;
    LODShapeWithShadow* pshape = nullptr;
    if (matIndex == type->_rpgMatIndex)
    {
        if (!_showSecondaryWeapon)
        {
            return nullptr;
        }

        int index = FindWeaponType(MaskSlotSecondary, MaskSlotPrimary);
        if (index >= 0)
        {
            weapon = GetWeaponSystem(index);
            pshape = weapon->_model;
            if (_currentWeapon >= 0)
            {
                const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
                if (slot._weapon == weapon && slot._magazine && slot._magazine->_ammo > 0)
                {
                    LODShapeWithShadow* special = slot._magazine->_type->_model;
                    if (special)
                    {
                        pshape = special;
                    }
                }
            }
            if (LODShapeWithShadow* carried = LauncherModel(weapon))
            {
                pshape = carried;
            }
            weapon = nullptr; // store only primary weapon
        }
    }
    else if (matIndex == type->_gunMatIndex)
    {
        if (!_showPrimaryWeapon)
        {
            return nullptr;
        }

        int index = FindWeaponType(MaskSlotPrimary);
        if (index >= 0)
        {
            weapon = GetWeaponSystem(index);
            pshape = weapon->_model;
            if (_currentWeapon >= 0)
            {
                const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
                if (slot._weapon == weapon && slot._magazine && slot._magazine->_ammo > 0)
                {
                    LODShapeWithShadow* special = slot._magazine->_type->_model;
                    if (special)
                    {
                        pshape = special;
                    }
                }
            }
        }
    }
    else if (matIndex == type->_handMatIndex)
    {
        if (ShowItemInHand())
        {
            const WeaponType* weapon = Poseidon::FindBinocularWeapon(_weapons);
            if (weapon)
            {
                pshape = weapon->_model;
            }
        }
    }
    else if (matIndex == type->_rightHandMatIndex)
    {
        if (ShowItemInRightHand())
        {
            const WeaponType* weapon = Poseidon::FindBinocularWeapon(_weapons);
            if (weapon)
            {
                pshape = weapon->_model;
            }
        }
        if (ShowHandGun())
        {
            const WeaponType* weapon = nullptr;
            for (int i = 0; i < NWeaponSystems(); i++)
            {
                if (GetWeaponSystem(i)->_weaponType & MaskSlotHandGun)
                {
                    weapon = GetWeaponSystem(i);
                    break;
                }
            }
            if (weapon)
            {
                pshape = weapon->_model;
            }
        }
    }

    if (!pshape)
    {
        return nullptr;
    }

    Matrix4 animTransform = AnimateProxyMatrix(level, proxy);

    animTransform.Orthogonalize();
    transform = transform * animTransform;

    // if shape is reversed, reverse orientation
    if (pshape->Remarks() & REM_REVERSED)
    {
        Matrix4 swapM(MScale, -1, +1, -1);
        transform = transform * swapM;
    }
    transform = transform * HandForward(pshape);
    invTransform = transform.InverseScaled();

    // the attachments this weapon is fitted with (the model is its family's)
    if (weapon && pshape == weapon->_model)
    {
        weapon->ShowParts(PartStateOf(weapon));
    }
    shape = pshape;
    return proxy.obj;
}

int Man::GetProxyComplexity(int level, const FrameBase& pos, float dist2) const
{
    int nFaces = base::GetProxyComplexity(level, pos, dist2);
    // Note: calculate weapons complexity
    return nFaces;
}

void Man::DrawProxies(int level, ClipFlags clipFlags, const Matrix4& transform, const Matrix4& invTransform,
                      float dist2, float z2, const LightList& lights)
{
    base::DrawProxies(level, clipFlags, transform, invTransform, dist2, z2, lights);

    Shape* sShape = _shape->LevelOpaque(level);
    const ManType* type = Type();

    const WeightInfo& weights = type->GetWeights();
    const AnimationRTWeights& wgt = weights[level];

    for (int i = 0; i < sShape->NProxies(); i++)
    {
        if (Type()->_nvGogglesProxyIndex[level] == i)
        {
            // night vision: the goggles, if they show (not in his own first-person view)
            if (!_showHead || !ShowGoggles(GogglesShape(sShape->Proxy(i))))
            {
                continue;
            }
        }
        const ProxyObject& proxy = sShape->Proxy(i);
        const NamedSelection& sel = sShape->NamedSel(proxy.selection);
        int point = sel[0];
        PoseidonAssert(sel.Size() > 0);
        const AnimationRTWeight& wg = wgt[point];
        int matIndex = wg[0].GetSel();

        const WeaponType* weapon = nullptr;
        LODShapeWithShadow* pshape = nullptr;
        const AnimationAnimatedTexture* animFire = nullptr;
        if (matIndex == type->_rpgMatIndex)
        {
            if (!_showSecondaryWeapon)
            {
                continue;
            }

            int index = FindWeaponType(MaskSlotSecondary, MaskSlotPrimary);
            if (index >= 0)
            {
                weapon = GetWeaponSystem(index);
                pshape = weapon->_model;
                animFire = &weapon->_animFire;
                weapon->ShowParts(PartStateOf(weapon));
                if (_currentWeapon >= 0)
                {
                    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
                    if (slot._weapon == weapon && slot._magazine && slot._magazine->_ammo > 0)
                    {
                        LODShapeWithShadow* special = slot._magazine->_type->_model;
                        if (special)
                        {
                            pshape = special;
                            animFire = &slot._magazine->_type->_animFire;
                        }
                    }
                }
                if (LODShapeWithShadow* carried = LauncherModel(weapon))
                {
                    pshape = carried;
                }
                weapon = nullptr; // store only primary weapon
            }
        }
        else if (matIndex == type->_gunMatIndex)
        {
            if (!_showPrimaryWeapon)
            {
                continue;
            }

            int index = FindWeaponType(MaskSlotPrimary);
            if (index >= 0)
            {
                weapon = GetWeaponSystem(index);
                pshape = weapon->_model;
                animFire = &weapon->_animFire;
                if (_currentWeapon >= 0)
                {
                    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
                    if (slot._weapon == weapon && slot._magazine && slot._magazine->_ammo > 0)
                    {
                        LODShapeWithShadow* special = slot._magazine->_type->_model;
                        if (special)
                        {
                            pshape = special;
                            animFire = &slot._magazine->_type->_animFire;
                        }
                    }
                }
            }
        }
        else if (matIndex == type->_handMatIndex)
        {
            if (ShowItemInHand())
            {
                weapon = Poseidon::FindBinocularWeapon(_weapons);
                if (weapon)
                {
                    pshape = weapon->_model;
                }
            }
        }
        else if (matIndex == type->_rightHandMatIndex)
        {
            if (ShowItemInRightHand())
            {
                weapon = Poseidon::FindBinocularWeapon(_weapons);
                if (weapon)
                {
                    pshape = weapon->_model;
                }
            }
            if (ShowHandGun())
            {
                for (int i = 0; i < NWeaponSystems(); i++)
                {
                    if (GetWeaponSystem(i)->_weaponType & MaskSlotHandGun)
                    {
                        weapon = GetWeaponSystem(i);
                        break;
                    }
                }
                if (weapon)
                {
                    pshape = weapon->_model;
                    animFire = &weapon->_animFire;
                    if (_currentWeapon >= 0)
                    {
                        const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
                        if (slot._weapon == weapon && slot._magazine && slot._magazine->_ammo > 0)
                        {
                            LODShapeWithShadow* special = slot._magazine->_type->_model;
                            if (special)
                            {
                                pshape = special;
                                animFire = &slot._magazine->_type->_animFire;
                            }
                        }
                    }
                }
            }
        }
        else if (Type()->_nvGogglesProxyIndex[level] == i)
        {
            pshape = GogglesShape(proxy);
        }

        if (!pshape)
        {
            continue;
        }

        Matrix4 animTransform = AnimateProxyMatrix(level, proxy);

        Matrix4 pTransform = transform * animTransform;
        Matrix4 onBody = animTransform;

        if (pshape->Remarks() & REM_REVERSED)
        {
            Matrix4 swapM(MScale, -1, +1, -1);
            pTransform = pTransform * swapM;
            onBody = onBody * swapM;
        }
        pTransform = pTransform * HandForward(pshape);
        onBody = onBody * HandForward(pshape);
        // (GPDBG_RAGDOLL: every weapon a dead body draws, once a second of game
        // time per proxy: which bone carries it, where and which way it points)
        if (_ragdoll && weapon)
        {
            static const bool logDraw = std::getenv("GPDBG_RAGDOLL") != nullptr;
            if (logDraw)
            {
                const int slot = int((Glob.time - Time(0))) * 64 + i;
                if (std::find(_ragdollDrawLogged.begin(), _ragdollDrawLogged.end(), slot) == _ragdollDrawLogged.end())
                {
                    if (_ragdollDrawLogged.size() > 256)
                    {
                        _ragdollDrawLogged.clear();
                    }
                    _ragdollDrawLogged.push_back(slot);
                    const Vector3 at = pTransform.Position();
                    const Vector3 dir = pTransform.Rotate(VForward).Normalized();
                    const char* bone = matIndex == type->_gunMatIndex   ? "gun"
                                       : matIndex == type->_rpgMatIndex ? "rpg(back)"
                                       : matIndex == type->_handMatIndex ? "hand"
                                       : matIndex == type->_rightHandMatIndex ? "righthand"
                                                                              : "other";
                    LOG_INFO(Physics,
                             "Ragdoll draw: t {:.1f} age {:.2f} settled {} {} proxy {} bone {} ({}) level {} weapon {} at "
                             "[{:.2f},{:.2f},{:.2f}] barrel [{:.2f},{:.2f},{:.2f}] showPri {} showSec {}",
                             (Glob.time - Time(0)), _ragdoll->Age(), _ragdoll->Settled() ? 1 : 0,
                             (const char*)GetType()->GetName(), i, bone, matIndex, level,
                             (const char*)weapon->GetName(), at.X(), at.Y(), at.Z(), dir.X(), dir.Y(), dir.Z(),
                             _showPrimaryWeapon ? 1 : 0, _showSecondaryWeapon ? 1 : 0);
                }
            }
        }
        Matrix4Val invPTransform = pTransform.InverseScaled();

        int pLevel = -1;
        if (!pshape)
        {
            pshape = proxy.obj->GetShape();
        }
        if (level == type->_insideView)
        {
            pLevel = pshape->FindSpecLevel(VIEW_PILOT);
        }
        if (pLevel < 0)
        {
            pLevel = GScene->LevelFromDistance2(pshape, dist2, pTransform.Scale(), pTransform.Direction(),
                                                GScene->GetCamera()->Direction());
        }
        if (pLevel == LOD_INVISIBLE)
        {
            continue;
        }

        PoseWeapon(weapon, pshape, pLevel, animFire);

        Shape* shape = pshape->LevelOpaque(pLevel);
        int shapeSpec = shape->Special();
        const bool isCockpitProxy = (level == type->_insideView || GWorld->GetCameraType() == CamGunner);
        if (isCockpitProxy)
        {
            shapeSpec |= NoDropdown | FogDisabled;
        }
        const render::PassKindHint savedHint = GEngine->GetPassKindHint();
        if (isCockpitProxy)
        {
            GEngine->SetPassKindHint(render::PassKindHint::Cockpit);
        }
        shape->PrepareTextures(z2, shapeSpec);
        // (his own gun before his eyes: exactly where it is, then the body's again)
        const bool own = isCockpitProxy && GWorld->CameraOn() == this && GWorld->GetCameraType() == CamInternal;
        const Vector3 off = own ? ScopeEyepiece::ViewCorrection(transform, onBody.Position(), _viewFrom,
                                                                pTransform.Position(), GScene->GetCamera()->Position())
                                : VZero;
        const float body[3] = {GEngine->_meshCorrection[0], GEngine->_meshCorrection[1], GEngine->_meshCorrection[2]};
        GEngine->SetMeshCorrection(off.X(), off.Y(), off.Z());
        if (own && weapon && weapon == GetCurrentWeaponType())
        {
            const Vector3 at = pTransform.Position() - GScene->GetCamera()->Position() + off;
            TraceMotion(&at, &pTransform);
        }
        shape->Draw(this, lights, ClipAll, shapeSpec, pTransform, invPTransform);
        GEngine->SetMeshCorrection(body[0], body[1], body[2]);
        GEngine->SetPassKindHint(savedHint);
    }

    _mGunFireFrames--;
}

// A weapon's model as it is now: its attachments, its muzzle flash, its barrel,
// magazine, bolt and belt.
void Man::PoseWeapon(const WeaponType* weapon, LODShapeWithShadow* pshape, int pLevel,
                     const AnimationAnimatedTexture* animFire) const
{
    if (weapon && pshape == weapon->_model)
    {
        weapon->ShowParts(PartStateOf(weapon)); // the attachments it is fitted with, the bipod as it is
    }
    if (animFire)
    {
        if (weapon == _mGunFireWeapon && (_mGunFireFrames > 0 || Glob.uiTime < _mGunFireTime + 0.05f))
        {
            animFire->Unhide(pshape, pLevel);
            animFire->SetPhase(pshape, pLevel, _mGunFirePhase);
        }
        else
        {
            animFire->Hide(pshape, pLevel);
        }
    }

    if (weapon && weapon->_revolving.GetSelection(pLevel) >= 0)
    {
        const MagazineSlot* slot = nullptr;
        for (int i = 0; i < NMagazineSlots(); i++)
        {
            const MagazineSlot& s = GetMagazineSlot(i);
            if (s._weapon == weapon)
            {
                slot = &s;
                break;
            }
        }

        if (slot)
        {
            const Magazine* magazine = slot->_magazine;
            if (magazine)
            {
                const MagazineType* type = magazine->_type;
                if (type->_modes.Size() > 0)
                {
                    float reload = magazine->_reload / type->_modes[0]->_reloadTime;
                    saturate(reload, 0, 1);
                    float coef = (magazine->_ammo + reload) / type->_maxAmmo;
                    weapon->_revolving.Rotate(pshape, -2.0f * H_PI * coef, pLevel);
                    // LOG_DEBUG(Physics, "reload {:.2f}, ammo {}, coef {:.2f}", reload, magazine->_ammo, coef);
                }
            }
        }
    }

    // a barrel that recoils, as it is since his last shot from it
    if (weapon && pshape == weapon->_model)
    {
        float sinceShot = weapon == _lastBulletWeapon ? Glob.uiTime - _lastBulletTime : -1.0f;
        // (two rounds closer than the action can be seen to cycle, the AN-94's burst at 1,800 a minute,
        // 12-31: each its own motion, the second's begun as the first's ends)
        constexpr float SeenCycle = 0.06f;
        if (const float gap = _lastBulletTimes[0] - _lastBulletTimes[1];
            sinceShot >= 0 && _lastBulletTimes[1] > UITIME_MIN && gap > 0 && gap < SeenCycle)
        {
            const float sinceFirst = Glob.uiTime - _lastBulletTimes[1];
            sinceShot = sinceFirst < SeenCycle ? sinceFirst : sinceFirst - SeenCycle;
        }
        weapon->KickBarrel(pshape, pLevel, sinceShot);
        // (its magazine in his hand: being changed, or a double one turned over)
        weapon->ShiftMagazine(pshape, pLevel, MagazineInHand(weapon));
        // (its bolt handle in his right one, or going with the bolt as it fires)
        weapon->ShiftBoltHandle(pshape, pLevel,
                                std::max({BoltHandlePulled(weapon), BoltHandleCycled(weapon, sinceShot), BoltHandleHeld(weapon)}));
        if (weapon->_boltAlone || weapon->_hasDustCover || weapon->_hasChargingHandle)
        {
            weapon->PoseRifleAction(pshape, pLevel, BoltAloneBack(weapon, sinceShot),
                                    weapon == _dustCoverWeapon ? _dustCover : 0.0f,
                                    weapon->_hasChargingHandle ? ClearPulled(weapon) : 0.0f);
        }
        if (weapon->_hasSlide || weapon->_hasHammer || weapon->_hasSelector)
        {
            const float held = SlideHeld(weapon);
            const bool uncycled = _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() &&
                                  GetMagazineSlot(_currentWeapon)._weapon == weapon &&
                                  GetMagazineSlot(_currentWeapon)._magazine &&
                                  GetMagazineSlot(_currentWeapon)._magazine->_uncycled;
            float slide = uncycled ? 0.0f : held > 0 && held < 1 ? held : PistolAction::Slide(sinceShot, held > 0);
            float cocked = uncycled ? 0.0f : PistolAction::Hammer(sinceShot);
            // (its stoppage being cleared: the slide where the hands have it, the hammer cocked by it)
            if (ClearingStoppage() && weapon == _clearedWeapon && weapon->_slideTravel > 0)
            {
                const float back = std::clamp(ClearPulled(weapon) / weapon->_slideTravel, 0.0f, 1.0f);
                slide = std::max(slide, back);
                cocked = std::max(cocked, std::min(1.0f, back * 2));
            }
            weapon->PoseAction(pshape, pLevel, weapon->_slideTravel * slide, weapon->_hammerAngle * cocked,
                               SelectorAngle(weapon));
        }
        if (weapon->_hasCocking)
        {
            using namespace MagazineGripping;
            const bool drawn = CockingWeapon() == weapon && _cockTime < CockingHandle::Swap;
            // (or the HK21's, slapped after its belt)
            const bool hk = _beltHk && BeltWeapon() == weapon;
            const float hkBack = hk ? BeltHk::HandleAt(_beltHk, BeltTime()).back *
                                          (weapon->_cockingRear - weapon->_cockingFront).DotProduct(weapon->_boltHandleBack)
                                    : 0.0f;
            weapon->DrawCocking(pshape, pLevel,
                                drawn ? CockingHandle::Drawn({weapon->_cockingFront, weapon->_cockingRear,
                                                              weapon->_boltHandleBack},
                                                             _cockTime)
                                      : hkBack);
        }
        // (or its bolt worked)
        if (weapon->_hasBolt)
        {
            const BoltAction::Place place{weapon->_boltAxis, weapon->_boltKnob, weapon->_boltHandleBack,
                                          weapon->_boltLift};
            const BoltAction::Motion now = BoltNow(weapon);
            weapon->TurnBolt(pshape, pLevel, BoltAction::Bolt(place, now), BoltAction::Slide(place, now));
        }
        // (and a belt pulled into it)
        if (BeltWeapon() != weapon)
        {
            // (not thrown up the same by every shot)
            const WeaponType::PartState belt = PartStateOf(weapon);
            BeltReload::Shots shots;
            for (int i = 0; i < BeltReload::Shots::Count && sinceShot >= 0; i++)
            {
                const float turn = (std::max(belt.ammo, 0) + i) * 0.618f;
                shots.since[i] = Glob.uiTime - _lastBulletTimes[i];
                shots.strength[i] = 0.6f + 0.4f * (turn - std::floor(turn));
            }
            weapon->ShiftBelt(pshape, pLevel, sinceShot, shots, belt.linksFallen);
        }
    }
}

// How far the scope (or the binoculars) is left behind as the view turns.
void Man::FollowScope(const Matrix4& camera)
{
    const float dt = Glob.uiTime - _scopeSeenAt;
    if (dt > 0 && dt < 0.25f)
    {
        const Vector3 turned = camera.Direction() - _scopeSeenDir;
        _scopeTurn[0] = ScopeEyepiece::TurnRate(_scopeTurn[0], turned * camera.DirectionAside(), dt);
        _scopeTurn[1] = ScopeEyepiece::TurnRate(_scopeTurn[1], turned * camera.DirectionUp(), dt);
        _scopeLag[0] = ScopeEyepiece::Lag(_scopeLag[0], _scopeTurn[0], dt);
        _scopeLag[1] = ScopeEyepiece::Lag(_scopeLag[1], _scopeTurn[1], dt);
        Poseidon::AspectSettings aspect;
        GEngine->GetAspectSettings(aspect);
        const float height = 2 * GWorld->GetOpticsFov() * aspect.topFOV;
        _scopeEye[0] = ScopeEyepiece::EyeDrift(_scopeEye[0], _scopeTurn[0], height, dt);
        _scopeEye[1] = ScopeEyepiece::EyeDrift(_scopeEye[1], _scopeTurn[1], height, dt);
    }
    else if (dt != 0)
    {
        _scopeLag[0] = _scopeLag[1] = 0;
        _scopeTurn[0] = _scopeTurn[1] = 0;
        _scopeEye[0] = ScopeEyepiece::EyeFirst[0], _scopeEye[1] = ScopeEyepiece::EyeFirst[1];
    }
    _scopeSeenAt = Glob.uiTime;
    _scopeSeenDir = camera.Direction();
}

// Where the weapon is as he aims through its magnified scope: the scope's
// eyepiece before his eye, moved a little by a shot's kick and left behind by a
// fast turn. False: no eyepiece to show the picture in (or no such scope).
bool Man::AimScopeWeapon(const Matrix4& camera)
{
    _scopeAimed = false;
    if (BinocularSelected())
    {
        return AimBinoculars(camera);
    }
    if (!HasMagnifiedScope() || !GetOpticsModel(this))
    {
        return false;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    if (!weapon || !weapon->_model || weapon->_scopeRadius <= 0)
    {
        return false;
    }
    FollowScope(camera);
    // (and the weapon being worked: the scope pushed off his eye with it)
    float right = _scopeLag[0] + 0.7f * _handling.At().right, up = _scopeLag[1] + 0.7f * _handling.At().up;
    const auto stride = ScopeEyepiece::Stride(StrideBob() / 0.012f, _stridePhase);
    right += stride.first, up += stride.second;
    // (and as his eye drifts off it: the strongest scopes show the smallest turn)
    const auto wander = ScopeEyepiece::Wander(Glob.uiTime.toFloat());
    right += ScopeEyepiece::ScopeShare * _scopeEye[0] + wander.first;
    up += ScopeEyepiece::ScopeShare * _scopeEye[1] + wander.second;
    if (_recoil)
    {
        Matrix4 kick = MIdentity;
        const WeaponHandling::Kick taken = RecoilKick();
        _recoil->ApplyRecoil(_recoilTime, kick, _recoilFactor, taken.seen, taken.back);
        using ScopeEyepiece::KickMost;
        const float pitch = std::atan2(kick.Direction().Y(), kick.Direction().Z());
        up += std::clamp(1.5f * pitch + 2 * kick.Position().Y(), -KickMost, KickMost);
        right += std::clamp(2 * kick.Position().X(), -0.5f * KickMost, 0.5f * KickMost);
    }
    right *= weapon->_scopeMoveBy, up *= weapon->_scopeMoveBy;
    _scopeAt[0] = right;
    _scopeAt[1] = up;
    // (worked out about the eye, its place in the world only added then: so far
    // out that is rounded, _scopeOff what it lost)
    Matrix4 eye = camera;
    eye.SetPosition(VZero);
    _scopeFrame = ScopeEyepiece::Frame(eye, {weapon->_scopeEyepiece, weapon->_scopeRadius}, weapon->_scopeBack, right, up,
                                        weapon->_scopeRing);
    const Vector3 exact = _scopeFrame.Position();
    _scopeFrame.SetPosition(camera.Position() + exact);
    _scopeOff = exact - (_scopeFrame.Position() - camera.Position());
    _scopeHalfHeight = ScopeEyepiece::ViewHalfHeight(weapon->_scopeRadius, weapon->_scopeRing);
    _scopeAimed = true;
    return true;
}

// The binoculars before his eyes as he looks through them (or a laser device's one
// eyepiece), as AimScopeWeapon a scope: their rear before his eye, where their picture is
// (DrawBinoculars), large enough for their eyepieces to show round it.
bool Man::AimBinoculars(const Matrix4& camera)
{
    using namespace ScopeEyepiece;
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    if (!weapon || !weapon->_model || weapon->_binocularAcross <= 0 || !GetOpticsModel(this))
    {
        return false;
    }
    FollowScope(camera);
    const float angle = 2 * H_PI * _breathPhase;
    const float right = _scopeLag[0] + 0.5f * BinocularBreath * std::sin(2 * angle);
    const float up = _scopeLag[1] + BinocularBreath * std::sin(angle);
    _scopeAt[0] = right;
    _scopeAt[1] = up;
    const float metres = BinocularMetres(weapon->_binocularAcross, weapon->_opticsMonocular, GlassOf(""));
    Matrix4 view;
    view.SetIdentity();
    view.SetDirectionAndUp(camera.Direction(), camera.DirectionUp());
    // (worked out about the eye, as a scope's)
    const Vector3 exact = view.Direction() * BinocularDistance + view.DirectionAside() * (right * metres) +
                          view.DirectionUp() * (up * metres) - view.Rotate(weapon->_binocularRear);
    _scopeFrame = view;
    _scopeFrame.SetPosition(camera.Position() + exact);
    _scopeOff = exact - (_scopeFrame.Position() - camera.Position());
    _scopeHalfHeight = metres / (2 * BinocularDistance);
    _scopeAimed = true;
    return true;
}

// The weapon round the scope he aims through, where AimScopeWeapon put it.
void Man::DrawScopeWeapon()
{
    if (!_scopeAimed)
    {
        return;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    LODShapeWithShadow* pshape = weapon->_model;
    int level = pshape->FindSpecLevel(VIEW_PILOT);
    if (level < 0)
    {
        level = 0;
    }
    if (!weapon->IsBinocular())
    {
        PoseWeapon(weapon, pshape, level, &weapon->_animFire);
    }
    Shape* shape = pshape->LevelOpaque(level);
    const int spec = shape->Special() | NoDropdown | FogDisabled;
    const render::PassKindHint savedHint = GEngine->GetPassKindHint();
    GEngine->SetPassKindHint(render::PassKindHint::Cockpit);
    GScene->SetConstantFog(0);
    shape->PrepareTextures(0, spec);
    const Vector3 at = _scopeFrame.Position() - GScene->GetCamera()->Position() + _scopeOff;
    TraceMotion(&at, &_scopeFrame);
    GEngine->SetMeshCorrection(_scopeOff.X(), _scopeOff.Y(), _scopeOff.Z());
    shape->Draw(this, GScene->ActiveLights(), ClipAll, spec, _scopeFrame, _scopeFrame.InverseScaled());
    GEngine->SetMeshCorrection(0, 0, 0);
    GEngine->SetPassKindHint(savedHint);
}

// Wounds where bullets struck: after the body (drawn first, the stains' soft
// edges would keep the body behind them out of the depth buffer and leave
// holes), while it is still animated.
void Man::DrawAfterShape(int level, const Matrix4& transform, const Matrix4& invTransform, float z2,
                         const LightList& lights)
{
    if (_hitDecals.Empty())
    {
        return;
    }
    const bool cockpit = level == Type()->_insideView || GWorld->GetCameraType() == CamGunner;
    const render::PassKindHint savedHint = GEngine->GetPassKindHint();
    if (cockpit)
    {
        GEngine->SetPassKindHint(render::PassKindHint::Cockpit);
    }
    _hitDecals.Draw(*this, level, transform, invTransform, z2, lights, cockpit);
    GEngine->SetPassKindHint(savedHint);
}

// The proxy a weapon is drawn on: a rifle's, or a pistol's (-1: neither, or none).
int Man::WeaponProxyIndex(const WeaponType* weapon) const
{
    if (!weapon)
    {
        return -1;
    }
    if (weapon->_weaponType & MaskSlotPrimary)
    {
        return Type()->_priWeaponIndex;
    }
    return weapon->_weaponType & MaskSlotHandGun ? Type()->_handGunIndex : -1;
}

bool Man::LaserBeam(Vector3& from, Vector3& to) const
{
    if (_isDead || _currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return false;
    }
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    if (!slot._weapon || !slot._weapon->_laser)
    {
        return false;
    }
    if (QIsManual())
    {
        if (!_pilotLight)
        {
            return false;
        }
    }
    else
    {
        const AIUnit* unit = Brain();
        if (!unit || GScene->MainLight()->NightEffect() < EffectTuning::LaserAINight)
        {
            return false;
        }
        const CombatMode mode = unit->GetCombatMode();
        if (mode != CMAware && mode != CMCombat)
        {
            return false;
        }
    }
    Vector3 dir = GetWeaponDirection(_currentWeapon);
    dir.Normalize();
    from = PositionModelToWorld(GetWeaponPoint(_currentWeapon));
    // out of the laser itself (the model's LaserOrigin), not the muzzle (a rifle's, or a
    // pistol's in his hand: the Mk 23's LAM)
    if (const int index = WeaponProxyIndex(slot._weapon); slot._weapon->_hasLaserPos && index >= 0)
    {
        const ProxyObject& proxy = _shape->MemoryLevel()->Proxy(index);
        const Matrix4 weaponFrame = AnimateProxyMatrix(_shape->FindMemoryLevel(), proxy);
        from = PositionModelToWorld(weaponFrame.FastTransform(slot._weapon->_laserPos));
    }
    // the ground, or the nearest object before it (not this soldier)
    const float range = EffectTuning::LaserRange;
    Vector3 ground;
    const float t = GLandscape->IntersectWithGroundOrSea(&ground, from, dir, 0, range);
    to = t <= range ? ground : from + dir * range;
    CollisionBuffer collision;
    GLandscape->ObjectCollision(collision, nullptr, const_cast<Man*>(this), from, to, 0.02f);
    float nearest = from.Distance2(to);
    for (int i = 0; i < collision.Size(); i++)
    {
        const CollisionInfo& info = collision[i];
        if (!info.object)
        {
            continue;
        }
        const Vector3 at = info.object->PositionModelToTop(info.pos);
        if (from.Distance2(at) < nearest)
        {
            nearest = from.Distance2(at);
            to = at;
        }
    }
    return true;
}

namespace
{
// A soldier's light, out as soon as he is dead or in a vehicle (no longer
// simulated there, he would carry it on inside)
class ManGearLight : public LightReflectorOnVehicle
{
public:
    using LightReflectorOnVehicle::LightReflectorOnVehicle;
    void UpdatePosition() override
    {
        LightReflectorOnVehicle::UpdatePosition();
        Object* obj = _vehicle;
        const Man* man = dynamic_cast<const Man*>(obj);
        if (!man || man->IsDammageDestroyed() || (man->Brain() && man->Brain()->GetVehicleIn()))
        {
            Switch(false);
        }
    }
};
} // namespace

Man::GearLight Man::ShownLight(Vector3& pos, Vector3& dir) const
{
    if (_isDead || (Brain() && Brain()->GetVehicleIn()))
    {
        return GearLight::None;
    }
    const WeaponType* weapon = nullptr;
    if (_currentWeapon >= 0 && _currentWeapon < NMagazineSlots())
    {
        weapon = GetMagazineSlot(_currentWeapon)._weapon;
    }
    const bool manual = QIsManual();
    if (weapon && weapon->_flashlight > 0)
    {
        const GearLight kind = weapon->_flashlight == 1   ? GearLight::White
                               : weapon->_flashlight == 2 ? GearLight::Red
                                                          : GearLight::InfraredWeapon;
        if (manual)
        {
            if (!_pilotLight)
            {
                return GearLight::None;
            }
        }
        else
        {
            // (AI, at night, with light discipline (the owner 12-08): none with an
            // enemy known near, or in combat or stealth; a white or red one only
            // relaxed (safe, careless: away from the front); an infrared one
            // aware too)
            const AIUnit* unit = Brain();
            if (!unit || GScene->MainLight()->NightEffect() < EffectTuning::LaserAINight ||
                unit->GetNearestEnemyDist2() < Square(EffectTuning::AILightEnemyNear))
            {
                return GearLight::None;
            }
            const CombatMode mode = unit->GetCombatMode();
            const bool relaxed = mode == CMSafe || mode == CMCareless;
            if (!(relaxed || (kind == GearLight::InfraredWeapon && mode == CMAware)))
            {
                return GearLight::None;
            }
        }
        dir = GetWeaponRelDirection(_currentWeapon);
        dir.Normalize();
        pos = GetWeaponPoint(_currentWeapon);
        // out of the lamp itself (the model's Flashlight_Origin), not the muzzle
        if (const int index = WeaponProxyIndex(weapon); weapon->_hasFlashlightPos && index >= 0)
        {
            const ProxyObject& proxy = _shape->MemoryLevel()->Proxy(index);
            const Matrix4 weaponFrame = AnimateProxyMatrix(_shape->FindMemoryLevel(), proxy);
            pos = weaponFrame.FastTransform(weapon->_flashlightPos);
        }
        return kind;
    }
    // (the lights key is the laser's)
    if (weapon && weapon->_laser)
    {
        return GearLight::None;
    }
    // his goggles' illuminator: where his head looks (freelook too)
    if (manual && _pilotLight && _hasNVG && Type()->_nvgLook.illuminator)
    {
        dir = GunTransform().Rotate(_headTrans.Direction());
        // (the man the camera is on, seen from his eyes: where the view looks,
        // freelook too, not where the cursor aims; the owner 12-09. The light is his,
        // in his own coordinates: the camera's world direction turned into them
        // (2def77f gave it the world direction as it was, so it pointed off by
        // however far he had turned from north). From outside him, where his
        // head looks.)
        if (GWorld && GWorld->CameraOn() == this && GScene && GScene->GetCamera() &&
            (GWorld->GetCameraType() == CamInternal || GWorld->GetCameraType() == CamGunner))
        {
            dir = DirectionWorldToModel(GScene->GetCamera()->Direction());
        }
        dir.Normalize();
        pos = GetHeadCenter() + VUp * 0.08f + dir * 0.12f;
        return GearLight::InfraredGoggles;
    }
    return GearLight::None;
}

void Man::SimulateGearLight()
{
    using namespace EffectTuning;
    Vector3 pos = VZero, dir = VForward;
    const GearLight kind = ShownLight(pos, dir);
    // (an infrared one lights the scene only for a viewer in night vision)
    const bool on = kind != GearLight::None && (!Infrared(kind) || GEngine->GetNightVision());
    if (_gearLight.Size() == 0)
    {
        if (!on)
        {
            return;
        }
        LightReflectorOnVehicle* light =
            new ManGearLight(GLOB_SCENE->Preloaded(CobraLight), Color(1, 1, 1), Color(0, 0, 0), this, pos,
                                        dir, IRAngle, FlashlightGlow);
        GScene->AddLight(light);
        _gearLight.Add(light);
    }
    LightReflectorOnVehicle* light = _gearLight[0];
    if (on)
    {
        Color color(1.0f, 0.97f, 0.9f);
        float brightness = FlashlightWhite;
        switch (kind)
        {
            case GearLight::Red:
                // (a deep red: with any green or blue in it, lit ground came out
                // near white once the eye adjusted; the owner 12-09)
                color = Color(1.0f, 0.02f, 0.0f);
                brightness = FlashlightRed;
                break;
            case GearLight::InfraredWeapon:
                color = Color(0.9f, 0.9f, 0.85f);
                brightness = FlashlightIR;
                break;
            case GearLight::InfraredGoggles:
                color = Color(0.9f, 0.9f, 0.85f) * GogglesIRNear;
                // (LightReflector::SetBrightness: the fall-off from 200 x
                // sqrt(brightness / the colour's), so this puts it at the reach)
                brightness = color.Brightness() * Square(GogglesIRReach / 200.0f);
                break;
            default:
                break;
        }
        light->SetInfrared(Infrared(kind));
        if (kind == GearLight::InfraredGoggles)
        {
            light->SetCone(GogglesConeInner * (H_PI / 180), GogglesConeOuter * (H_PI / 180));
        }
        else
        {
            light->SetCone(0, 0);
        }
        light->SetDiffuse(color);
        light->SetAmbient(color * 0.03f);
        light->SetBrightness(brightness);
        light->SetAttachedPos(pos, dir);
    }
    light->Switch(on);
}

// His goggles' illuminator turned to the view just set for this frame (World::
// Simulate, after the camera; the light was last placed in the simulation, a
// frame behind), with a line now and then comparing the two (the owner 12-09).
void Man::AimGearLightAtView()
{
    if (_gearLight.Size() == 0)
    {
        return;
    }
    Vector3 pos = VZero, dir = VForward;
    if (ShownLight(pos, dir) != GearLight::InfraredGoggles)
    {
        return;
    }
    LightReflectorOnVehicle* light = _gearLight[0];
    light->SetAttachedPos(pos, dir);
    light->UpdatePosition();
    static float logged = -10;
    const float now = Glob.uiTime.toFloat();
    if (now - logged > 2 && GScene && GScene->GetCamera())
    {
        logged = now;
        Vector3 lightDir = light->Transform().Direction();
        Vector3 camDir = GScene->GetCamera()->Direction();
        lightDir.Normalize();
        camDir.Normalize();
        const float angle = std::acos(std::clamp(lightDir * camDir, -1.0f, 1.0f)) * (180.0f / H_PI);
        LOG_INFO(AI, "GPDBG goggles IR: light ({:.2f}, {:.2f}, {:.2f}) camera ({:.2f}, {:.2f}, {:.2f}) {:.1f} deg apart, camera type {}",
                 lightDir.X(), lightDir.Y(), lightDir.Z(), camDir.X(), camDir.Y(), camDir.Z(), angle,
                 static_cast<int>(GWorld->GetCameraType()));
    }
}

// Scope picture-in-picture: the scope's aperture, in fractions of the screen
// height (the stock scope overlays' clear circle, drawn round, reaches about
// half the height), and the fade from the scope to the view around it.
constexpr float ScopeApertureRadius = 0.47f;
constexpr float ScopeApertureFade = 0.04f;

// How far a pistol sits forward of the hand proxy (the Russian pistols' models).
Matrix4 Man::HandForward(const LODShapeWithShadow* shape) const
{
    for (int i = 0; i < NWeaponSystems(); i++)
    {
        const WeaponType* weapon = GetWeaponSystem(i);
        if (weapon && weapon->_model == shape && weapon->_handForward != 0)
        {
            return Matrix4(MTranslation, Vector3(0, 0, weapon->_handForward));
        }
    }
    return MIdentity;
}

// The model of a launcher that has a collapsed form, as his is now (null: it has none).
LODShapeWithShadow* Man::LauncherModel(const WeaponType* launcher) const
{
    if (!launcher || !launcher->_modelCollapsed)
    {
        return nullptr;
    }
    return _launcherExtended ? launcher->_model : launcher->_modelCollapsed;
}

// The carried launcher opens out once it is in his hands, ready, and stays
// open; a new one (none carried in between) starts collapsed.
void Man::UpdateLauncherExtended()
{
    const int index = FindWeaponType(MaskSlotSecondary, MaskSlotPrimary);
    const WeaponType* launcher = index >= 0 ? GetWeaponSystem(index) : nullptr;
    if (!launcher || !launcher->_modelCollapsed)
    {
        _launcherExtended = false;
        return;
    }
    if (!_launcherExtended && _currentWeapon >= 0 && GetMagazineSlot(_currentWeapon)._weapon == launcher &&
        _queueMove.Size() == 0 && _primaryFactor >= 0.99f && GetActUpDegree() == ManPosWeapon && !SwitchingWeapon())
    {
        _launcherExtended = true;
    }
}

void Man::DrawNVOptics()
{
    if (IsNVEnabled())
    {
        Ref<WeaponType> goggles = WeaponTypes.New("NVGoggles");
        const MuzzleType* muzzle = goggles->_muzzles[0];
        LODShapeWithShadow* oShape = muzzle->_opticsModel;
        if (oShape)
        {
            int phase = toIntFloor(5.0f * GRandGen.RandomValue());
            muzzle->_animFire.SetPhase(oShape, 0, phase);
            // The West's third-generation tubes show much less noise.
            const bool gen3 = GetTargetSide() == TWest;
            const PackedColor color = gen3 ? PackedColor(Color(1, 1, 1, 0.35f)) : PackedWhite;
            if (GWorld->IsNightVisionPictureInPicture())
            {
                // The tube's round screen (its edge and grain drawn by the engine, not
                // the stock overlay, whose clear area is oval), with the naked-eye
                // night view around it (World::DrawScopeSurroundings).
                const float aspect = GEngine->Width() / static_cast<float>(GEngine->Height());
                if (World::NightVisionSurroundFromFrame())
                {
                    // the night round the tube from this same frame: its light
                    // without the tube's gain (every frame, no second scene pass)
                    const float gain = std::max(GEngine->GetNightVisionTint().G(), 0.01f);
                    GEngine->CaptureNightBackgroundFromFrame(1.0f / gain);
                }
                // (each set its own: CfgNVGoggles, ManType::NvgLook)
                const ManType::NvgLook& look = Type()->_nvgLook;
                if (look.valid)
                {
                    GEngine->DrawScopeBackground(0.5f * aspect, 0.5f, look.aperture, look.aperture + ScopeApertureFade,
                                                 look.noise, look.warp, look.blur);
                    return;
                }
                GEngine->DrawScopeBackground(0.5f * aspect, 0.5f, ScopeApertureRadius,
                                             ScopeApertureRadius + ScopeApertureFade, gen3 ? 0.12f : 0.45f);
                return;
            }
            // 4:3 vignette ???????? preserve 4:3 + pillarbox while bars are on, else stretch.
            const bool preserve4x3 = AspectRatio::ArePillarboxBarsEnabled();
            Draw2D(oShape, 0, color, /*preserveAspect4x3*/ preserve4x3);
            Object::DrawWidescreenPillarbox();
        }
    }
}

float Man::SightRangeFor(const WeaponType* weapon) const
{
    // a grenade launcher's own sight (its muzzle's, apart from the rifle's)
    if (_currentWeapon >= 0 && _currentWeapon < NMagazineSlots())
    {
        const MagazineSlot& held = GetMagazineSlot(_currentWeapon);
        if (held._weapon == weapon && held._muzzle && held._muzzle->_opticsRanges.Size() > 0)
        {
            const AutoArray<float>& ranges = held._muzzle->_opticsRanges;
            if (_launcherSightRange > 0)
            {
                return _launcherSightRange;
            }
            for (int i = 0; i < ranges.Size(); i++)
            {
                if (ranges[i] >= 100)
                {
                    return ranges[i];
                }
            }
            return ranges[0];
        }
    }
    if (!weapon || weapon->_sightRangeMax <= 0)
    {
        return 0;
    }
    for (int i = 0; i < _sightRangeWeapon.Size(); i++)
    {
        if (_sightRangeWeapon[i] == weapon)
        {
            return _sightRange[i];
        }
    }
    // not set yet: its battle zero (zeroRange, else by its round's speed), to
    // the nearest 100 m
    float zero = 0;
    if (const ParamEntry* entry = weapon->_parClass->FindEntry("zeroRange"))
    {
        zero = *entry;
    }
    for (int i = 0; zero <= 0 && i < NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = GetMagazineSlot(i);
        if (slot._weapon == weapon && slot._magazine && slot._magazine->_type)
        {
            zero = WeaponHandling::ZeroRange(slot._magazine->_type->_initSpeed);
        }
    }
    // a sight with only a few settings: the one nearest
    if (weapon->_sightRanges.Size() > 0)
    {
        float best = weapon->_sightRanges[0];
        for (int i = 1; i < weapon->_sightRanges.Size(); i++)
        {
            if (std::fabs(weapon->_sightRanges[i] - zero) < std::fabs(best - zero))
            {
                best = weapon->_sightRanges[i];
            }
        }
        return best;
    }
    return std::clamp(std::round(zero / 100) * 100, 100.0f, weapon->_sightRangeMax);
}

void Man::StepSightRange(int step)
{
    if (_currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const float now = SightRangeFor(weapon);
    if (now <= 0)
    {
        return;
    }
    if (const MuzzleType* launcher = GetMagazineSlot(_currentWeapon)._muzzle; launcher && launcher->_opticsRanges.Size() > 0)
    {
        const AutoArray<float>& ranges = launcher->_opticsRanges;
        for (int i = 0; i < ranges.Size(); i++)
        {
            if (ranges[i] == now)
            {
                _launcherSightRange = ranges[std::clamp(i + step, 0, ranges.Size() - 1)];
            }
        }
        return;
    }
    float range = std::clamp(now + step * 100.0f, 100.0f, weapon->_sightRangeMax);
    // a sight with only a few settings: the next of them
    const AutoArray<float>& settings = weapon->_sightRanges;
    for (int i = 0; i < settings.Size(); i++)
    {
        if (settings[i] == now)
        {
            range = settings[std::clamp(i + step, 0, settings.Size() - 1)];
        }
    }
    for (int i = 0; i < _sightRangeWeapon.Size(); i++)
    {
        if (_sightRangeWeapon[i] == weapon)
        {
            _sightRange[i] = range;
            return;
        }
    }
    _sightRangeWeapon.Add(weapon);
    _sightRange.Add(range);
}

void Man::DetectControlMode() const
{
    // On foot the "turn" actions strafe (Soldier::KeyboardPilot) and only the
    // "move" left/right ones turn him: strafing is not turning with the keys.
    // (Counted as such, holding a strafe key took the aim from the mouse each
    // frame the mouse did not move, and the view jumped back to the body.)
    static const UserAction moveActions[] = {UAMoveForward, UAMoveBack, UAMoveFastForward, UAMoveSlowForward,
                                             UATurnLeft,    UATurnRight};
    static const UserAction turnActions[] = {UAMoveLeft, UAMoveRight};
    static const UserAction cursorActions[] = {UALookLeftDown, UALookDown, UALookRightDown, UALookLeft,  UALookCenter,
                                               UALookRight,    UALookLeftUp, UALookUp,      UALookRightUp};
    DetectControlModeActions(moveActions, std::size(moveActions), turnActions, std::size(turnActions), cursorActions,
                             std::size(cursorActions), nullptr, 0);
}

void Man::DrawCameraCockpit()
{
    const float timeDelay = 0.3f;
    const float timePlus = 0.3f;
    const float timeMinus = 6; // (the red fades slowly: was 2 s)
    if (_whenScreamed < Glob.time + timeDelay && _whenScreamed >= Glob.time - (timeDelay + timePlus + timeMinus))
    {
        float redTime = Glob.time - _whenScreamed - timeDelay;
        float redFactor;
        if (redTime > timePlus)
        {
            redFactor = 1 - (redTime - timePlus) * (1.0f / timeMinus);
        }
        else
        {
            redFactor = redTime * (1.0f / timePlus);
        }
        if (redFactor > 0)
        {
            float alpha = redFactor * 0.5f;
            PackedColor color = PackedColor(Color(0.5f, 0, 0, alpha));
            const float w = GEngine->Width();
            const float h = GEngine->Height();
            MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
            GEngine->Draw2D(mip, color, Rect2DAbs(0, 0, w, h));
        }
    }
}

int Man::PassNum(int lod)
{
    if (GEngine->CanGrass())
    {
        if (!_shape)
        {
            return 0;
        }
        Shape* shape = _shape->Level(lod);
        if (!shape)
        {
            return 0;
        }
        const int spec = shape->Special() | GetObjSpecial();
        const render::LegacySpec specT = render::SplitLegacy(spec);
        // soldier cockpit is pass 2 (alpha-transparent objects)
        // it may often interact with the scene, especially with grass
        // therefore it should not be drawn in pass 3 as other cockpits
        if (render::Has(specT.routing, render::Routing::NoDropdown))
        {
            if (GWorld->GetCameraType() == CamGunner)
            {
                return 3;
            }
            if (render::Has(specT.backend, render::Backend::IsAlpha))
            {
                return 2; // alpha-transparent objects interacting with grass
            }
            return 1;
        }
    }
    return base::PassNum(lod);
}


namespace
{
// A part of a sight's picture that is drawn on its own (the gr tool's
// <picture><part>, among the mod's pictures also for a stock one), or null.
LODShapeWithShadow* SightPart(const LODShape* picture, const char* part)
{
    if (!picture || !picture->Name())
    {
        return nullptr;
    }
    // (kept for the whole run, never destroyed: freeing the shapes at exit,
    // after the graphics are gone, crashed)
    static auto& known = *new std::map<std::pair<const LODShape*, std::string>, Ref<LODShapeWithShadow>>();
    const auto key = std::make_pair(picture, std::string(part));
    auto found = known.find(key);
    if (found == known.end())
    {
        Ref<LODShapeWithShadow> shape;
        std::string name = static_cast<const char*>(picture->Name());
        name = name.substr(name.find_last_of("\\/") + 1);
        name = "gr\\w\\" + name.substr(0, name.rfind('.')) + part + ".p3d";
        if (QIFStreamB::FileExist(name.c_str()))
        {
            shape = Shapes.New(name.c_str(), true, false);
            if (shape && shape->NLevels() > 0)
            {
                shape->LevelOpaque(0)->MakeCockpit();
                shape->OrSpecial(BestMipmap | NoDropdown);
            }
        }
        found = known.emplace(key, shape).first;
    }
    return found->second;
}
} // namespace

bool Man::HasMagnifiedScope() const
{
    if (_currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return false;
    }
    const MuzzleType* muzzle = GetMagazineSlot(_currentWeapon)._muzzle;
    return muzzle && muzzle->_opticsModel && muzzle->_opticsZoomMin <= WeaponHandling::ScopeZoomMax;
}

namespace
{
// A sight's own glass (opticsLens[]: warp at the rim, softness).
void SightLens(const WeaponType* sight, float& warp, float& blur)
{
    warp = -1, blur = 0;
    const ParamEntry* lens = sight ? sight->_parClass->FindEntry("opticsLens") : nullptr;
    if (lens && lens->IsArray() && lens->GetSize() >= 2)
    {
        warp = (*lens)[0];
        blur = (*lens)[1];
    }
}
} // namespace

bool Man::ScopeCircle(float& right, float& up, float& radius)
{
    // (as Man::Draw has it: only where it is sure to draw the scope's picture)
    if (!HasMagnifiedScope() || BinocularSelected() || !GetOpticsModel(this) || (Brain() && Brain()->GetVehicleIn()))
    {
        return false;
    }
    float warp, blur;
    SightLens(GetCurrentWeaponType(), warp, blur);
    if (_scopeAimed && GEngine->HasScopeRifle())
    {
        right = _scopeAt[0], up = _scopeAt[1];
        // (its edge a little past the glass: EngineGL33::BeginScopeEyepiece)
        radius = ScopeEyepiece::SeenRadius(GetMagazineSlot(_currentWeapon)._weapon->_scopeGlass * 1.012f, warp, blur);
        return true;
    }
    right = up = 0;
    radius = ScopeEyepiece::SeenRadius(ScopeApertureRadius + ScopeApertureFade, warp, blur);
    return true;
}

// (debug: where his weapon is in his view, and the angles it comes from, every
// frame, to motion_trace.csv beside the player's other files; only with a file
// motion_trace.on there. To find what shakes.)
void Man::TraceMotion(const Vector3* gun, const Matrix4* frame) const
{
    static std::FILE* file = []() -> std::FILE*
    {
        const std::filesystem::path folder = GamePaths::Instance().UserContentDir();
        std::error_code error;
        return std::filesystem::exists(folder / "motion_trace.on", error)
                   ? std::fopen((folder / "motion_trace.csv").string().c_str(), "w")
                   : nullptr;
    }();
    static int lines = 0;
    if (!file || lines > 200000)
    {
        return;
    }
    if (lines++ == 0)
    {
        std::fputs("ui,time,weapon,stance,sights,fov,gunx,guny,gunz,dirx,diry,dirz,upx,upy,upz,camyaw,campitch,camtwist,wantx,wanty,"
                   "rotx,roty,wanderx,wandery,breath,body,rest,speed,recoil,x,y,z,scopex,scopey,lagx,lagy,turnx,turny\n",
                   file);
    }
    const Camera& camera = *GScene->GetCamera();
    const auto seen = [&](const Vector3& v)
    { return Vector3(v * camera.DirectionAside(), v * camera.DirectionUp(), v * camera.Direction()); };
    const Vector3 at = gun ? seen(*gun) : VZero, along = frame ? seen(frame->Direction()) : VZero;
    const Vector3 over = frame ? seen(frame->DirectionUp()) : VZero;
    const Vector3 look = camera.Direction();
    const WeaponType* weapon = GetCurrentWeaponType();
    // (the scope's eyepiece off the middle of the screen, in screen heights)
    const bool scope = _scopeAimed && HasMagnifiedScope() && GWorld->GetCameraType() == CamGunner;
    std::fprintf(file,
                 "%.4f,%.4f,%s,%d,%d,%.4f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,"
                 "%.4f,%.6f,%.3f,%.3f,%d,%.4f,%.4f,%.4f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
                 Glob.uiTime.toFloat(), Glob.time.toFloat(), weapon ? static_cast<const char*>(weapon->GetName()) : "",
                 static_cast<int>(GetHandlingStance()), GWorld->GetCameraType() == CamGunner ? (scope ? 2 : 1) : 0, GWorld->GetOpticsFov(), at.X(), at.Y(), at.Z(),
                 along.X(), along.Y(), along.Z(), over.X(), over.Y(), over.Z(), std::atan2(look.X(), look.Z()), std::asin(std::clamp(look.Y(), -1.0f, 1.0f)),
                 _camTwist, _gunXRotWanted, _gunYRotWanted, _gunXRot, _gunYRot, _aimInaccuracyX, _aimInaccuracyY,
                 _breathPhase, std::atan2(Direction().X(), Direction().Z()), _coverRest, Speed().SizeXZ(),
                 _recoil ? 1 : 0, camera.Position().X(), camera.Position().Y(), camera.Position().Z(),
                 scope ? _scopeAt[0] : 0.0f, scope ? _scopeAt[1] : 0.0f, _scopeLag[0], _scopeLag[1], _scopeTurn[0],
                 _scopeTurn[1]);
}

// The binoculars before his eyes: held by hand, they lag a little as he turns and
// rise and fall with his breath, what they show and the reticle with them (the
// reticle's middle is still where they point), their shadow on the side they left.
void Man::DrawBinoculars(LODShapeWithShadow* picture, PackedColor color, bool preserve4x3, bool pip)
{
    using namespace ScopeEyepiece;
    constexpr float Breath = BinocularBreath;
    // the stock picture's two rounds, of its quarter's width and the screen's height
    constexpr float Apart = 0.133f, RadiusX = 0.322f, RadiusY = 0.435f, Reach = 0.51f;
    FollowScope(GScene->GetCamera()->Transform());
    const float angle = 2 * H_PI * _breathPhase;
    const float x = _scopeLag[0] + 0.5f * Breath * std::sin(2 * angle), y = _scopeLag[1] + Breath * std::sin(angle);
    const float w = GEngine->Width(), h = GEngine->Height(), aspect = w / h;
    const float across = preserve4x3 ? 4.0f / 3 : aspect; // (as Draw2D stretches it)
    const float lens = std::max(0.62f, (Apart + RadiusX) * across + 0.02f);
    GEngine->ApplySightLens(0.5f * aspect + x, 0.5f - y, lens, 0.05f, 0.0015f, -1.0f, 0, true);
    const float right = x * h, down = -y * h;
    Draw2D(picture, 0, color, preserve4x3, false, 1, right, down);
    // (black where the picture moved has left the screen's edge)
    Texture* white = GPreloadedTextures.New(TextureWhite);
    Draw2DPars pars;
    pars.mip = GEngine->TextBank()->UseMipmap(white, 0, 0);
    pars.spec = NoZBuf | IsAlpha | IsAlphaFog | ClampU | ClampV;
    pars.SetColor(PackedColor(Color(0, 0, 0, 1)));
    auto black = [&](float x0, float y0, float x1, float y1)
    {
        if (x1 > x0 && y1 > y0)
        {
            Rect2DAbs rect;
            rect.x = x0, rect.y = y0, rect.w = x1 - x0, rect.h = y1 - y0;
            GEngine->Draw2D(pars, rect);
        }
    };
    if (!pip)
    {
        black(0, 0, 0.5f * w + right - Reach * across * h + 2, h);
        black(0.5f * w + right + Reach * across * h - 2, 0, w, h);
        black(0, 0, w, 0.5f * h + down - Reach * h + 2);
        black(0, 0.5f * h + down + Reach * h - 2, w, h);
    }
    GEngine->DrawEyeShadow(0.5f * aspect + x + ShadowOff(x, _scopeEye[0]), 0.5f - y - ShadowOff(y, _scopeEye[1]), Apart * across,
                           RadiusX * across, RadiusY, ShadowFrom, ShadowTo);
    if (pip)
    {
        // (their model round the two rounds, AimBinoculars', the wide view past it: its
        // shadow already drawn)
        const float cx = 0.5f * aspect + x, cy = 0.5f - y;
        const float none[4] = {cx, cy, 10, 11};
        GEngine->DrawScopeEyepiece(cx, cy, BinocularRound, BinocularRound + Edge, none, none, BinocularApart);
    }
    DrawRangeReadout(GetCurrentWeaponType(), 0.5f * aspect + x, 0.5f - y);
}

namespace
{
// a seven-segment digit (or '-'), `w` wide, `h` high, its top left at (x, y) (pixels): a laser
// rangefinder's red LEDs
void DrawLedDigit(float x, float y, float w, float h, char c, PackedColor color)
{
    // segments: a top, b top right, c bottom right, d bottom, e bottom left, f top left, g middle
    static const char* const digits[] = {"abcdef", "bc", "abdeg", "abcdg", "bcfg", "acdfg", "acdefg", "abc", "abcdefg", "abcdfg"};
    const char* on = c == '-' ? "g" : (c >= '0' && c <= '9') ? digits[c - '0'] : "";
    const float m = h * 0.5f;
    for (const char* s = on; *s; s++)
    {
        float x0 = x, y0 = y, x1 = x, y1 = y;
        switch (*s)
        {
            case 'a': x1 = x + w; break;
            case 'b': x0 = x1 = x + w; y1 = y + m; break;
            case 'c': x0 = x1 = x + w; y0 = y + m; y1 = y + h; break;
            case 'd': y0 = y1 = y + h; x1 = x + w; break;
            case 'e': y0 = y + m; y1 = y + h; break;
            case 'f': y1 = y + m; break;
            case 'g': y0 = y1 = y + m; x1 = x + w; break;
        }
        GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), color, color);
        GEngine->DrawLine(Line2DPixel(x0 + 1, y0, x1 + 1, y1), color, color);
    }
}
} // namespace

// Where his view ends: the ground (or the sea), or the nearest thing before it, as the laser's
// beam (LaserBeam), from his eye.
float Man::MeasureRange(float most) const
{
    if (!GLandscape || most <= 0)
    {
        return -1;
    }
    const Camera& camera = *GScene->GetCamera();
    const Vector3 from = camera.Position();
    Vector3 dir = camera.Direction();
    dir.Normalize();
    Vector3 ground;
    const float t = GLandscape->IntersectWithGroundOrSea(&ground, from, dir, 0, most);
    const Vector3 to = t <= most ? ground : from + dir * most;
    float nearest = t <= most ? from.Distance(to) : -1.0f;
    CollisionBuffer collision;
    GLandscape->ObjectCollision(collision, nullptr, const_cast<Man*>(this), from, to, 0.02f);
    for (int i = 0; i < collision.Size(); i++)
    {
        const CollisionInfo& info = collision[i];
        if (!info.object)
        {
            continue;
        }
        const float d = from.Distance(info.object->PositionModelToTop(info.pos));
        if (nearest < 0 || d < nearest)
        {
            nearest = d;
        }
    }
    return nearest;
}

// A laser rangefinder's readout (the SOFLAM's, the MELIOS'): the range to what its middle
// is on, in red below the aim, as its picture has it (laserReadout[], mrad).
void Man::DrawRangeReadout(const WeaponType* weapon, float centreX, float centreY)
{
    if (!weapon || weapon->_laserRangeMax <= 0 || weapon->_laserReadoutHeight <= 0)
    {
        return;
    }
    const float now = Glob.uiTime.toFloat();
    if (now - _rangeSeenAt > 0.2f || now < _rangeSeenAt)
    {
        _rangeSeen = MeasureRange(weapon->_laserRangeMax);
        _rangeSeenAt = now;
    }
    char text[8];
    ScopeEyepiece::RangeText(text, _rangeSeen, weapon->_laserRangeMax);
    Poseidon::AspectSettings aspect;
    GEngine->GetAspectSettings(aspect);
    const float h = GEngine->Height();
    const float perMrad = 0.001f / std::max(2 * GWorld->GetOpticsFov() * aspect.topFOV, 1e-4f); // (screen heights)
    const float dh = weapon->_laserReadoutHeight * perMrad * h, dw = dh * 0.5f, gap = dw * 0.6f;
    const float x = centreX * h - 0.5f * (4 * dw + 3 * gap);
    const float y = (centreY - weapon->_laserReadoutAt * perMrad) * h - 0.5f * dh;
    const PackedColor red(Color(1, 0.13f, 0.07f, 1));
    for (int i = 0; text[i] && i < 4; i++)
    {
        DrawLedDigit(x + i * (dw + gap), y, dw, dh, text[i], red);
    }
}

void Man::Draw(int level, ClipFlags clipFlags, const FrameBase& pos)
{
    if (level == LOD_INVISIBLE)
    {
        return;
    }
#if _ENABLE_CHEATS
    if (GWorld->CameraOn() == this)
    {
        if (CHECK_DIAG(DETransparent))
        {
            return;
        }
    }
#endif
    // (his own weapon's sight only on foot: aboard a vehicle its sight is the
    // vehicle's, never his rifle's drawn over the cockpit)
    if (GWorld->GetCameraType() == CamGunner && GWorld->CameraOn() == this && !(Brain() && Brain()->GetVehicleIn()))
    {
        if (GWorld->IsDrawingScopeSurroundings())
        {
            return; // the wide view around a scope: neither the scope nor the man
        }
        if (!_scopeAimed || !HasMagnifiedScope())
        {
            TraceMotion(nullptr, nullptr); // (else with the scope: DrawScopeWeapon)
        }
        if (_currentWeapon >= 0)
        {
            WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
            MuzzleType* muzzle = GetMagazineSlot(_currentWeapon)._muzzle;
            if (muzzle)
            {
                LODShapeWithShadow* oShape = GetOpticsModel(this);
                if (oShape)
                {
                    bool showFire = false;
                    if (_mGunFireFrames > 0 || Glob.uiTime < _mGunFireTime + 0.05f)
                    {
                        if ((weapon->_weaponType & MaskSlotPrimary) != 0)
                        {
                            showFire = true;
                        }
                    }

                    if (showFire)
                    {
                        muzzle->_animFire.Unhide(oShape, 0);
                        muzzle->_animFire.SetPhase(oShape, 0, _mGunFirePhase);
                    }
                    else
                    {
                        muzzle->_animFire.Hide(oShape, 0);
                    }
                    _mGunFireFrames--;
                    // binoculars are a 4:3 vignette (scopes keep full width) ???????? stretch when bars off.
                    // (a binocular of one eyepiece, opticsMonocular: the laser rangefinders, the
                    // owner's SOFLAM and MELIOS, 12-31: drawn as a scope, the view round it)
                    const WeaponType* held = GetCurrentWeaponType();
                    const bool isBinocular = BinocularSelected() && !(held && held->_opticsMonocular);
                    // Scope picture-in-picture: the scope drawn round, and the
                    // wide view around it instead of the overlay's black (binoculars
                    // too, their model round them: AimBinoculars)
                    const bool pip = GWorld->IsScopePictureInPicture() && (!isBinocular || _scopeAimed);
                    const bool preserve4x3 = (isBinocular && AspectRatio::ArePillarboxBarsEnabled()) || pip;
                    // a night sight's reticle glows in the tube's own colour
                    PackedColor opticsColor = GetOpticsColor(this);
                    const WeaponType* nightSight = GetCurrentWeaponType();
                    const ParamEntry* isNight = nightSight ? nightSight->_parClass->FindEntry("opticsNightVision") : nullptr;
                    const bool glowing = isNight && static_cast<int>(*isNight) && GEngine->GetNightVision();
                    if (glowing)
                    {
                        opticsColor = PackedColor(GEngine->GetNightVisionScreen());
                        // (or a colour of its own, opticsReticleColor[]: the CWS's yellow
                        // chevron over the green image)
                        const ParamEntry* own = nightSight->_parClass->FindEntry("opticsReticleColor");
                        if (own && own->IsArray() && own->GetSize() >= 3)
                        {
                            opticsColor = PackedColor(Color((*own)[0], (*own)[1], (*own)[2], 1));
                        }
                        // (or none: opticsReticleDark, the NSA 80's image seen through the
                        // G36's own etched reticle, black over the green)
                        const ParamEntry* dark = nightSight->_parClass->FindEntry("opticsReticleDark");
                        if (dark && static_cast<int>(*dark))
                        {
                            opticsColor = PackedColor(Color(0.01f, 0.02f, 0.01f, 1));
                        }
                    }
                    // A red dot aimed through the goggles (opticsGoggles: the OKP-7, the
                    // Aimpoint, the reflex): its dot is a light, bright in the tube, not
                    // lit by the night. The sight's picture drawn as the night lights it,
                    // then the dot over it as a light of its own, with a little bloom
                    // (the owner 11-27: the OKP-7's far too dark, the others dim; 11-28 the
                    // whole picture drawn self-lit made the OKP-7's window rim glow).
                    const ParamEntry* gogglesSight = nightSight ? nightSight->_parClass->FindEntry("opticsGoggles") : nullptr;
                    const bool dotInTube = !glowing && gogglesSight && static_cast<int>(*gogglesSight) &&
                                           GEngine->GetNightVision() && GWorld->IsNightVisionPictureInPicture();
                    if (isBinocular)
                    {
                        DrawBinoculars(oShape, opticsColor, preserve4x3, pip);
                        if (!pip)
                        {
                            Object::DrawWidescreenPillarbox();
                        }
                        return;
                    }
                    // (an unmagnified sight zoomed in, RMB held: its picture, painted
                    // for the sight's own field, as much larger)
                    float pictureScale = 1;
                    if (muzzle->_opticsZoomMin > WeaponHandling::ScopeZoomMax && GWorld->GetOpticsFov() > 0.01f)
                    {
                        pictureScale = std::max(muzzle->_opticsZoomMax / GWorld->GetOpticsFov(), 1.0f);
                    }
                    float lensWarp, edgeBlur;
                    SightLens(GetCurrentWeaponType(), lensWarp, edgeBlur);
                    const float aspect = GEngine->Width() / static_cast<float>(GEngine->Height());
                    // (in the eyepiece of the scope's model, which goes about before
                    // the eye; the view in it and its reticle stay on the point of aim)
                    const bool inEyepiece =
                        pip && _scopeAimed &&
                        GEngine->BeginScopeEyepiece(0.5f * aspect + _scopeAt[0], 0.5f - _scopeAt[1],
                                                    weapon->_scopeGlass, lensWarp, edgeBlur);
                    Draw2D(oShape, 0, opticsColor, /*preserveAspect4x3*/ preserve4x3, glowing, pictureScale);
                    // (its lit reticle, in the dark: the gr tool's <picture>_lit, the PSO-1's
                    // lines, the ACOG's chevron, a red dot; a light of its own)
                    const float lamp = !glowing && !dotInTube && GScene->MainLight()
                                           ? ReticleLight::Lit(GScene->MainLight()->NightEffect())
                                           : 0.0f;
                    if (LODShapeWithShadow* lit = lamp > 0 ? SightPart(oShape, "_lit") : nullptr)
                    {
                        Draw2D(lit, 0, PackedColor(Color(1, 1, 1, lamp)), /*preserveAspect4x3*/ preserve4x3, true,
                               pictureScale);
                    }
                    // (its own reticle as it shows through the goggles, the gr tool's
                    // <picture>_nv: the OKP-7's chevron and bars, the Aimpoint's dot;
                    // found by the picture's name, once)
                    LODShapeWithShadow* nightReticle = dotInTube ? SightPart(oShape, "_nv") : nullptr;
                    if (nightReticle)
                    {
                        Draw2D(nightReticle, 0, PackedWhite, /*preserveAspect4x3*/ preserve4x3, true, pictureScale);
                    }
                    else if (dotInTube)
                    {
                        // (the dot at the picture's middle, the point of aim: a bright
                        // core and a fainter, wider bloom, each a rounded cross of two
                        // rectangles; white, the tube seeing its brightness only)
                        Texture* white = GPreloadedTextures.New(TextureWhite);
                        Draw2DPars pars;
                        pars.mip = GEngine->TextBank()->UseMipmap(white, 0, 0);
                        pars.spec = NoZBuf | IsAlpha | IsAlphaFog | ClampU | ClampV;
                        const float cx = 0.5f * GEngine->Width(), cy = 0.5f * GEngine->Height();
                        const float core = std::max(2.0f, 0.0045f * GEngine->Height() * pictureScale);
                        auto blob = [&](float d, float alpha)
                        {
                            pars.SetColor(PackedColor(Color(1, 1, 1, alpha)));
                            Rect2DAbs a, b;
                            a.x = cx - 0.5f * d, a.y = cy - 0.3f * d, a.w = d, a.h = 0.6f * d;
                            b.x = cx - 0.3f * d, b.y = cy - 0.5f * d, b.w = 0.6f * d, b.h = d;
                            GEngine->Draw2D(pars, a);
                            GEngine->Draw2D(pars, b);
                        };
                        blob(core * 3.0f, 0.18f);
                        blob(core * 1.8f, 0.35f);
                        blob(core, 1.0f);
                    }
                    if (pip)
                    {
                        // in the eyepiece of the scope's model, the rifle round it
                        // (World::DrawScopeRifle), or where it has none, in a
                        // circle in the blurred view
                        if (inEyepiece)
                        {
                            // (the scope off his eye: its shadow from the side it
                            // has left, over the reticle too)
                            using namespace ScopeEyepiece;
                            const float glass = weapon->_scopeGlass;
                            const float by = weapon->_scopeShadowBy;
                            const float lit[4] = {0.5f * aspect + _scopeAt[0] + ShadowOff(_scopeAt[0], _scopeEye[0], by),
                                                  0.5f - _scopeAt[1] - ShadowOff(_scopeAt[1], _scopeEye[1], by),
                                                  glass * ShadowFrom, glass * ShadowTo};
                            const float field[4] = {0.5f * aspect, 0.5f, glass * FieldFrom, glass * FieldTo};
                            GEngine->DrawScopeEyepiece(0.5f * aspect + _scopeAt[0], 0.5f - _scopeAt[1], glass,
                                                       glass + Edge, lit, field);
                        }
                        else
                        {
                            GEngine->DrawScopeBackground(0.5f * aspect, 0.5f, ScopeApertureRadius,
                                                         ScopeApertureRadius + ScopeApertureFade, -1, lensWarp,
                                                         edgeBlur);
                        }
                    }
                    DrawRangeReadout(weapon, 0.5f * aspect, 0.5f);
                }
            }
        }
        return;
    }

    // (his own body before his eyes: exactly where it is, as DrawProxies' gun)
    if (GWorld->CameraOn() == this && GWorld->GetCameraType() == CamInternal)
    {
        const Vector3 off = ScopeEyepiece::ViewCorrection(pos.Transform(), VZero, _viewFrom, pos.Position(),
                                                          GScene->GetCamera()->Position());
        GEngine->SetMeshCorrection(off.X(), off.Y(), off.Z());
        base::Draw(level, clipFlags, pos);
        GEngine->SetMeshCorrection(0, 0, 0);
        return;
    }
    base::Draw(level, clipFlags, pos);
}

#if ALPHA_SPLIT

void Man::DrawAlpha(int level, ClipFlags clipFlags)
{
    if (level == LOD_INVISIBLE)
        return;
    float resol = _shape->Resolution(level);
    if (resol >= VIEW_GUNNER * 0.99f && resol <= VIEW_GUNNER * 1.01f)
    {
        Draw2D(level);
        return;
    }
    base::DrawAlpha(level, clipFlags);
}
#endif

bool Man::IsAnimated(int level) const
{
    return true;
}
bool Man::IsAnimatedShadow(int level) const
{
    return !ShadowPoseFrozen(); // settled corpse shadow no longer changes
}

void Man::AttachWave(IWave* wave, float freq)
{
    _head.AttachWave(wave, freq);
}

float Man::GetSpeaking() const
{
    if (_head._randomLip || _head._lipInfo)
    {
        return 1;
    }
    return 0;
}

void Man::SetRandomLip(bool set)
{
    _head.SetRandomLip(set);
}

void Man::ShowHead(int level, bool show)
{
    _showHead = show;
    if (show)
    {
        Type()->_headHide.Unhide(_shape, level);
        Type()->_neckHide.Unhide(_shape, level);
    }
    else
    {
        Type()->_headHide.Hide(_shape, level);
        Type()->_neckHide.Hide(_shape, level);
    }
}

void Man::ShowWeapons(bool showPrimary, bool showSecondary)
{
    _showPrimaryWeapon = showPrimary;
    _showSecondaryWeapon = showSecondary;
}

float Man::LandSlope(bool& forceStand) const
{
    float dx, dz;
    Texture* tex = nullptr;
    Object* obj = nullptr;
    forceStand = false;
    GLandscape->RoadSurfaceY(Position() + VUp * 0.5f, &dx, &dz, &tex, &obj);
    if (obj)
    {
        forceStand = true;
    }
    float slope = dx * Direction().X() + dz * Direction().Z();
    return slope;
}

bool Man::IsAbleToStand() const
{
    const float legs = GetHitCont(Type()->_legsHit);
    if (legs < LegWounds::Broken)
    {
        return true;
    }
    // (a leg hurt: he limps, if his moves have limps; both: he crawls)
    return LegWounds::CanStand(legs, _legs, Type()->GetMoveId("GRLimpCombatWalkF") != MoveIdNone);
}

bool Man::Limps() const
{
    return GetHitCont(Type()->_legsHit) >= LegWounds::LimpFrom;
}

MoveId Man::LimpMove(MoveId move) const
{
    if (move == MoveIdNone)
    {
        return MoveIdNone;
    }
    const std::string limp = LegWounds::LimpOf(Type()->GetMoveName(move));
    return limp.empty() ? MoveId(MoveIdNone) : Type()->GetMoveId(RStringB(limp.c_str()));
}

bool Man::IsAbleToFire() const
{
    return true;
}

LODShapeWithShadow* Man::GetOpticsModel(Person* person)
{
    LODShapeWithShadow* ret = base::GetOpticsModel(person);
    if (!ret)
    {
        return ret;
    }
    if (BinocularSelected() && !EnableBinocular())
    {
        return nullptr;
    }
    if (LauncherSelected() && !EnableMissile())
    {
        return nullptr;
    }
    // (nor with a rifle grenade chosen: aimed by eye over it)
    if (!EnableViewThroughOptics())
    {
        return nullptr;
    }
    return ret;
}

bool Man::GetForceOptics(Person* person) const
{
    bool ret = base::GetForceOptics(person);
    if (!ret)
    {
        return false;
    }
    if (!EnableBinocular())
    {
        return false;
    }
    return true;
}

const float ManHitLimit = 0.7f;
const float ManHitLimitHead = 0.8f;

void Man::WoundsAnimation(int level)
{
    if (!ENGINE_CONFIG.blood)
    {
        return;
    }

    const ManType* type = Type();
    bool bodyWound = GetHitCont(type->_bodyHit) >= ManHitLimit;
    bool headWound = GetHitCont(type->_headHit) >= ManHitLimitHead;
    bool handsWound = GetHitCont(type->_handsHit) >= ManHitLimit;
    bool legsWound = GetHitCont(type->_legsHit) >= ManHitLimit;
    if (bodyWound)
    {
        type->_bodyWound.Apply(_shape, level);
    }
    if (/*_showHead && */ headWound)
    {
        type->_headWound.ApplyModified(_shape, level, type->_head._textureOrig, _head._textureWounded);
    }
    if (handsWound)
    {
        type->_lArmWound.ApplyModified(_shape, level, type->_head._textureOrig, _head._textureWounded);
        type->_rArmWound.ApplyModified(_shape, level, type->_head._textureOrig, _head._textureWounded);
    }
    if (legsWound)
    {
        type->_lLegWound.Apply(_shape, level);
        type->_rLegWound.Apply(_shape, level);
    }
}

void Man::WoundsDeanimation(int level)
{
    if (!ENGINE_CONFIG.blood)
    {
        return;
    }

    const ManType* type = Type();
    bool bodyWound = GetHitCont(type->_bodyHit) >= ManHitLimit;
    bool headWound = GetHitCont(type->_headHit) >= ManHitLimitHead;
    bool handsWound = GetHitCont(type->_handsHit) >= ManHitLimit;
    bool legsWound = GetHitCont(type->_legsHit) >= ManHitLimit;
    if (bodyWound)
    {
        type->_bodyWound.Restore(_shape, level);
    }
    if (/*_showHead && */ headWound)
    {
        type->_headWound.Restore(_shape, level);
    }
    if (handsWound)
    {
        type->_lArmWound.Restore(_shape, level);
        type->_rArmWound.Restore(_shape, level);
    }
    if (legsWound)
    {
        type->_lLegWound.Restore(_shape, level);
        type->_rLegWound.Restore(_shape, level);
    }
}

void Man::BasicAnimation(int level)
{
    const ManType* type = Type();

    Shape* shape = _shape->Level(level);
    if (shape)
    {
        {
            Matrix4 headOrient(MDirection, -VAside, VUp);
            AnimateMatrix(headOrient, Type()->_headOnlyWeight);
            Matrix3 headTrans;
            if (_headTransIdent && _gunTransIdent)
            {
                headTrans = headOrient.Orientation();
            }
            else
            {
                headTrans = headOrient.Orientation() * GunTransform().Orientation() * _headTrans.Orientation();
            }
            _head.Animate(type->_head, _shape, level, _isDead, headTrans, !_showHead);
        }

        WoundsAnimation(level);

        Vector3 min = shape->MinOrig();
        Vector3 max = shape->MaxOrig();
        Vector3 bCenter = shape->BSphereCenterOrig();
        float bRadius = shape->BSphereRadiusOrig();
        // enlarge to encompass the full animated pose range
        Vector3 factor(2, 1.2f, 3);
        float sFactor = 3;
        min = bCenter + factor.Modulate(min - bCenter);
        max = bCenter + factor.Modulate(max - bCenter);
        bRadius *= sFactor;
        shape->SetMinMax(min, max, bCenter, bRadius);
    }
    base::Animate(level);
}

void Man::AnimatedMinMax(int level, Vector3* minMax)
{
    Shape* shape = _shape->Level(level);

    Vector3 min = shape->MinOrig();
    Vector3 max = shape->MaxOrig();
    Vector3 bCenter = shape->BSphereCenterOrig();
    float factor = 2;
    minMax[0] = bCenter + (min - bCenter) * factor;
    minMax[1] = bCenter + (max - bCenter) * factor;
}

void Man::AnimatedBSphere(int level, Vector3& bCenter, float& bRadius, bool isAnimated)
{
    Shape* shape = _shape->Level(level);

    bCenter = shape->BSphereCenterOrig();
    float factor = 2;
    bRadius = shape->BSphereRadiusOrig() * factor;
}

void Man::BasicDeanimation(int level)
{
    const ManType* type = Type();
    Shape* shape = _shape->Level(level);
    if (shape)
    {
        WoundsDeanimation(level);

        {
            Matrix4 headOrient(MDirection, -VAside, VUp);
            AnimateMatrix(headOrient, Type()->_headOnlyWeight);

            Matrix3 headTrans;
            if (_headTransIdent && _gunTransIdent)
            {
                headTrans = headOrient.Orientation();
            }
            else
            {
                headTrans = headOrient.Orientation() * GunTransform().Orientation() * _headTrans.Orientation();
            }
            _head.Deanimate(type->_head, _shape, level, _isDead, headTrans, !_showHead);
        }
    }

    base::Deanimate(level);
}

UnitPosition Man::GetUnitPosition() const
{
    return _unitPos;
}

void Man::SetUnitPosition(UnitPosition status)
{
    _unitPos = status;
}

void Man::ApplyAnimation(int level, RStringB move, float time)
{
    const ManType* type = Type();
    WeightInfo& weights = type->GetWeights();
    MoveId moveId = type->GetMoveId(move);
    AnimationRT* anim = type->GetAnimation(moveId);
    if (anim)
    {
        anim->Apply(weights, GetShape(), level, time);
    }
    BasicAnimation(level);
}

void Man::ApplyDeanimation(int level)
{
    BasicDeanimation(level);
}

float Man::GetAnimSpeed(RStringB move)
{
    const ManType* type = Type();
    MoveId moveId = type->GetMoveId(move);
    const MoveInfo* info = Type()->GetMoveInfo(moveId);
    if (info)
    {
        return info->GetSpeed();
    }
    return 1;
}

Vector3 Man::GetPilotPosition(CameraType camType) const
{
    const ManType* type = Type();
    int level = _shape->FindMemoryLevel();

    int selIndex = type->_pilotPoint;
    const NamedSelection& sel = _shape->Level(level)->NamedSel(selIndex);
    if (sel.Size() <= 0)
    {
        return VZero;
    }
    return AnimatePoint(level, sel[0]);
}

void Man::Animate(int level)
{
    Shape* shape = _shape->Level(level);
    if (!shape)
    {
        return;
    }
    const ManType* type = Type();

    // check for special case: animating one-point level
    if (shape->NPos() == 1)
    {
        // singular case
        shape->SaveOriginalPos();
        shape->SetPos(0) = AnimatePoint(level, 0);
        return;
    }
    MATRIX_4_ARRAY(matrix, 128);
    PrepareMoveMatrices(matrix);

    if (matrix.Size() > 0)
    {
        int memory = _shape->FindMemoryLevel();
        if (RagdollActive())
        {
            // (the ragdoll's pose as it is: no head turn, aim or leg pose on it)
            AnimationRT::ApplyMatrices(type->GetWeights(), _shape, level, matrix);
            BasicAnimation(level);
            return;
        }
        if (type->_headAxisPoint >= 0 && !_headTransIdent)
        {
            BLEND_ANIM(head);
            const BlendAnimSelections& headRes = GetHead(head);

            AnimationRT::CombineTransform(type->GetWeights(), _shape, memory, matrix, _headTrans, headRes.Data(),
                                          headRes.Size());
        }

        if (type->_aimingAxisPoint >= 0 && !_gunTransIdent)
        {
            BLEND_ANIM(aiming);
            const BlendAnimSelections& aimingRes = GetAiming(aiming);

            AnimationRT::CombineTransform(type->GetWeights(), _shape, memory, matrix, _gunTrans, aimingRes.Data(),
                                          aimingRes.Size());
        }

        // legs selection needs to be applied only to graphical lods
        if (_shape->Resolution(level) < 1000 || level == type->_insideView)
        {
            BLEND_ANIM(legs);
            const BlendAnimSelections& legsRes = GetLegs(legs);

            // apply legs selections
            AnimationRT::CombineTransform(type->GetWeights(), _shape, memory, matrix, _legTrans, legsRes.Data(),
                                          legsRes.Size());
        }

        HoldControls(matrix);
        AnimationRT::ApplyMatrices(type->GetWeights(), _shape, level, matrix);
        // (the cuffs first: the sleeve's end drawn in under the glove is turned with the
        // rest of the forearm; turned after, it was drawn in sideways, out through the glove)
        BendCuffs(level, matrix);
        TwistForearms(level, matrix);
        FlutterClothes(level, matrix);
    }

    BasicAnimation(level);
}

void Man::Deanimate(int level)
{
    Shape* shape = _shape->Level(level);
    if (!shape)
    {
        return;
    }
    if (shape->NPos() == 1)
    {
        return;
    }

    BasicDeanimation(level);
}

DEFINE_FAST_ALLOCATOR(ActionMap)

template <>
const EnumName* Foundation::GetEnumNames(ManAction action)
{
    static const EnumName ManActionNames[] = {
#define ACTION(x) EnumName(ManAct##x, #x),
#include <Poseidon/World/Entities/Infantry/ManActions.hpp>
#undef ACTION
        EnumName()};
    return ManActionNames;
}

ActionMap::ActionMap(const ActionMapName& name)
{
    _name = name;
    const ParamEntry& e = *_name.entry;

    _turnSpeed = e >> "turnSpeed";
    _upDegree = e >> "upDegree";
    _limitFast = e >> "limitFast";

#define ACTION(x) _actions[ManAct##x] = _name.motion->GetMoveId(e >> #x);
#include <Poseidon/World/Entities/Infantry/ManActions.hpp>
#undef ACTION
}

MovesType::MovesType(const MovesTypeName& name)
{
    _name = name;

    _moves.Realloc(_name.motionType->MoveIdN());
    _moves.Resize(_name.motionType->MoveIdN());

    const ParamEntry& moves = _name.motionType->GetEntry();
    const ParamEntry& states = moves >> "States";

    const ParamEntry* statesExt = moves.FindEntry("StatesExt");

    // load appropriate skeleton?
    WeightInfoName wname;
    wname.shape = _name.shape;
    wname.skeleton = _name.motionType->GetSkeleton();

    LODShapeWithShadow* shape = _name.shape;
    _weights = WeigthBank.New(wname);
    for (int i = 0; i < _moves.Size(); i++)
    {
        MoveId id = MoveId(i);
        RStringB moveName = _name.motionType->GetMoveName(id);
        if (!states.FindEntry(moveName))
        {
            continue;
        }
        const ParamEntry* entry = &(states >> moveName);
        if (statesExt)
        {
            const ParamEntry* entryExt = statesExt->FindEntry(moveName);
            if (entryExt)
            {
                entry = entryExt;
            }
        }
        MoveInfo& moveI = _moves[i];
        moveI = MoveInfo(_name.motionType, *entry);

        AnimationRT* anim = moveI;
        if (anim)
        {
            _name.motionType->GetSkeleton()->Prepare(shape, GetWeights());
            anim->SetLooped((*entry) >> "looped");
        }
    }

    // Upper-body gestures, keyed by action name:
    //   class Gestures { class ReloadMagazine { file=...; fileCrouch=...; fileProne=...;
    //     speed=-2.5; mask="upperBody"; attach="SpineLow"; blendIn=0.15; blendOut=0.2; }; };
    _gestures.Realloc(GestureCount);
    _gestures.Resize(GestureCount);
    const ParamEntry* gestures = moves.FindEntry("Gestures");
    if (gestures)
    {
        for (int a = 0; a < ManActN; a++)
        {
            const ParamEntry* entry = gestures->FindEntry(Foundation::FindEnumName(ManAction(a)));
            if (!entry)
            {
                continue;
            }
            GestureInfo& g = _gestures[a];
            static const char* files[] = {"file", "fileCrouch", "fileProne"};
            for (int s = 0; s < 3; s++)
            {
                const ParamEntry* file = entry->FindEntry(files[s]);
                if (!file)
                {
                    continue;
                }
                AnimationRTName name;
                name.name = GetAnimationName(RStringB(*file));
                name.skeleton = _name.motionType->GetSkeleton();
                g.anim[s] = AnimationRTBank.New(name);
                if (g.anim[s])
                {
                    g.anim[s]->SetLooped(false);
                }
            }
            if (!g.anim[0])
            {
                continue;
            }
            _name.motionType->GetSkeleton()->Prepare(shape, GetWeights());
            float speed = (*entry) >> "speed";
            g.speed = speed < 0 ? -1 / speed : speed;
            if (entry->FindEntry("blendIn"))
            {
                g.blendIn = (*entry) >> "blendIn";
            }
            if (entry->FindEntry("blendOut"))
            {
                g.blendOut = (*entry) >> "blendOut";
            }
            RStringB maskName = (*entry) >> "mask";
            g.mask = _name.motionType->NewBlendAnimType(moves >> "BlendAnims" >> maskName);
            RStringB attachName = (*entry) >> "attach";
            g.attach = _name.motionType->GetSkeleton()->FindBone(attachName);
            if (!g.IsValid())
            {
                RptF("%s: gesture %s is missing its mask or attach bone", (const char*)moves.GetName(),
                     (const char*)entry->GetName());
            }
        }
        LoadMoveGestures();
    }
}

float GestureInfo::Weight(float left, float elapsed) const
{
    const float in = blendIn > 0 ? elapsed / blendIn : 1;
    // (one that goes on into the next stays at full)
    const float out = blendOut > 0 && next < 0 ? left / blendOut : 1;
    return std::clamp(std::min(in, out), 0.0f, 1.0f);
}

const GestureInfo* MovesType::GetGesture(int action) const
{
    if (action < 0 || action >= _gestures.Size() || !_gestures[action].IsValid())
    {
        return nullptr;
    }
    return &_gestures[action];
}

const GestureInfo* Man::ActiveGesture() const
{
    if (_gestureAction < 0)
    {
        return nullptr;
    }
    return Type()->_moveType->GetGesture(_gestureAction);
}

bool Man::PlayGesture(ManAction action, ActionContextBase* context)
{
    if (action == ManActReloadMagazine && IsHandGunSelected())
    {
        // the pistol's own reload, the pistol in hand (not the rifle's; the owner 12-12)
        return IsHandGunInMove() && StartGesture(GestureHandGunReload, static_cast<int>(GetHandlingStance()), context);
    }
    return StartGesture(action, static_cast<int>(GetHandlingStance()), context);
}

bool Man::StartGesture(int action, int stance, ActionContextBase* context)
{
    // (turning a double magazine over and clearing a stoppage give way to anything else)
    if (!GestureGivesWay() || _isDead)
    {
        return false;
    }
    const GestureInfo* gesture = Type()->_moveType->GetGesture(action);
    if (!gesture)
    {
        return false;
    }
    if (!gesture->anim[stance])
    {
        stance = 0;
    }
    _gestureAction = action;
    _gestureStance = stance;
    _gestureTime = 0;
    _gestureElapsed = 0;
    _gestureContext = context;
    _slideOpen = action == GestureHandGunReload && _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() &&
                 (!GetMagazineSlot(_currentWeapon)._magazine || GetMagazineSlot(_currentWeapon)._magazine->_ammo <= 0);
    _boltCatchTime =
        action == ManActReloadMagazine && context && context->function == MFReload && BoltHeldBack(_currentWeapon) ? 0.0f
                                                                                                                  : -1.0f;
    if (BeltWeapon())
    {
        // (its own drill, the handle first)
        const Magazine* magazine = GetMagazineSlot(_currentWeapon)._magazine;
        _beltOpen = magazine && magazine->_uncycled && magazine->_ammo > 0 ? BeltReload::Clearing
                    : !magazine || magazine->_ammo < BeltReload::Few          ? 1
                                                                              : 0;
        _beltRight = !BeltWeapon()->_beltPlace.fromRight ? BeltRight::None
                     : _beltOpen == BeltReload::Clearing     ? BeltRight::Drill
                                                             : BeltRight::KindOf(magazine ? static_cast<int>(magazine->_ammo) : 0);
        _beltHk = BeltWeapon()->_beltHk ? BeltHk::KindOf(magazine ? static_cast<int>(magazine->_ammo) : 0,
                                                         _beltOpen == BeltReload::Clearing)
                                        : BeltHk::None;
        if (_beltHk)
        {
            _beltRight = BeltRight::None;
        }
        _beltBox = MIdentity;
        _boltCatchTime = -1;
    }
    _cockTime = _boltCatchTime >= 0 && GetMagazineSlot(_currentWeapon)._weapon->_hasCocking ? 0.0f : -1.0f;
    // (a bolt action fed from a magazine, reloaded empty: its bolt worked after)
    {
        const WeaponType* bolt = BoltWeapon();
        const Magazine* magazine = bolt ? GetMagazineSlot(_currentWeapon)._magazine.GetRef() : nullptr;
        _boltAfterReload = bolt && bolt->_boltMagazine && action == ManActReloadMagazine && context &&
                           context->function == MFReload && (!magazine || magazine->_ammo <= 0);
    }
    // (a bolt action's, right after a shot: on from the bolt as it is)
    if (BoltReloading() && _boltTime >= 0 && _boltTime < BoltAction::Join)
    {
        _gestureTime = _boltTime / BoltAction::ReloadTime;
        _boltTime = -1;
    }
    LOG_DEBUG(Physics, "{}: gesture {} (stance {}) over {}", (const char*)GetDebugName(), action, stance,
              (const char*)Type()->GetMoveName(_primaryMove.id));
    return true;
}

void Man::SimulateGesture(float deltaT)
{
    const GestureInfo* gesture = ActiveGesture();
    if (!gesture || _isDead)
    {
        _gestureAction = -1;
        _gestureContext = nullptr;
        _switchPending = MoveIdNone;
        return;
    }
    if (ClearingStoppage())
    {
        SimulateClearing(deltaT);
        return;
    }
    // (a reload with a crew-served weapon's assistant beside him: faster)
    const bool reload = _gestureContext && _gestureContext->function == MFReload;
    if (SimulateCocking(deltaT))
    {
        return;
    }
    const float speed = gesture->Speed(_gestureStance);
    const float faster = reload ? CrewServed::ReloadSpeed(this) : 1.0f;
    if (BeltWeapon())
    {
        SimulateBelt(deltaT * faster);
    }
    else if (BoltReloading())
    {
        // (its own length in every stance; the bolt still being worked after a
        // shot: closed first)
        if (_boltTime >= 0)
        {
            return;
        }
        using namespace BoltAction;
        const float was = _gestureTime * ReloadTime, now = was + deltaT * faster;
        _gestureTime = now / ReloadTime;
        const WeaponType* weapon = BoltWeapon();
        auto passed = [&](float at) { return was < at && now >= at; };
        if (passed(OpenSound))
        {
            PlayBoltSound(weapon->_boltOpenSound);
        }
        for (int i = 0; i < Rounds; i++)
        {
            if (passed(FirstRound + (i + 0.4f) * RoundTime))
            {
                PlayBoltSound(weapon->_boltRoundSound);
            }
        }
        if (passed(CloseSound))
        {
            PlayBoltSound(weapon->_boltCloseSound);
        }
    }
    else
    {
        const float was = _gestureTime;
        const ReloadPace::Pace pace = GesturePace();
        const float step = StrikeBoltCatch(deltaT * faster, speed, pace); // (sets the time to the magazine's being in)
        _gestureTime = ReloadPace::Advance(pace, speed, _gestureTime, step);
        SimulateLaunch(was);
        SimulateMagazineSounds(was, speed);
    }
    _gestureElapsed += deltaT;
    // the binoculars nearly up: into their own moves, under the end of it
    if (_switchPending != MoveIdNone && (1 - _gestureTime) / speed <= gesture->blendOut + 0.1f)
    {
        const MoveId wanted = _switchPending;
        _switchPending = MoveIdNone;
        if (BinocularSelected())
        {
            ChangeWeaponMoves(wanted);
        }
    }
    if (_gestureTime < 1)
    {
        return;
    }
    // one weapon away, the other taken out
    if (const GestureInfo* next = Type()->_moveType->GetGesture(gesture->next); next && next->anim[_gestureStance])
    {
        _gestureTime = std::min((_gestureTime - 1) / speed * next->Speed(_gestureStance), 0.9f);
        _gestureAction = gesture->next;
        return;
    }
    // finished: do what the action does at its end (reload, throw...)
    LOG_DEBUG(Physics, "{}: gesture {} done", (const char*)GetDebugName(), _gestureAction);
    Ref<ActionContextBase> context = _gestureContext;
    _gestureAction = -1;
    _gestureContext = nullptr;
    const bool boltAfter = _boltAfterReload && context && context->function == MFReload;
    _boltAfterReload = false;
    if (context)
    {
        ProcessMoveFunction(context);
    }
    // (the magazine in: a round chambered by the bolt, worked as after a shot, no case out)
    if (boltAfter && BoltWeapon())
    {
        _boltWeapon = _currentWeapon;
        _boltTime = 0;
        _boltCase = false;
        if (Magazine* magazine = GetMagazineSlot(_currentWeapon)._magazine; magazine && magazine->_ammo > 0)
        {
            saturateMax(magazine->_reload, BoltAction::Cycle);
        }
    }
}

void Man::PrepareMoveMatrices(Matrix4Array& matrix) const
{
    // dead and limp: the ragdoll's pose
    if (_ragdoll && !_ragdollBypass)
    {
        _ragdoll->Pose(matrix, InvTransform());
        return;
    }
    const ManType* type = Type();
    if (_primaryFactor > 0.01f)
    {
        AnimationRT* anim = type->GetAnimation(_primaryMove.id);
        if (anim)
        {
            anim->PrepareMatrices(matrix, _primaryTime, _primaryFactor);
        }
    }
    if (_primaryFactor < 0.99f)
    {
        AnimationRT* anim = type->GetAnimation(_secondaryMove.id);
        if (anim)
        {
            anim->PrepareMatrices(matrix, _secondaryTime, 1 - _primaryFactor);
        }
    }

    RaiseProne(matrix);
    RollCrawling(matrix);
    LayerGesture(matrix);
    LowerArms(matrix);
    AimPistol(matrix);
    if (ClearingStoppage() && ClearKind(_clearedWeapon) == StoppageClear::Slide)
    {
        PosePistolClearing(matrix);
    }
}

void Man::LayerGesture(Matrix4Array& matrix) const
{
    const GestureInfo* gesture = ActiveGesture();
    // a bolt worked, after a shot or to load it: the right arm alone, the rifle
    // held as it is in the left hand
    if (matrix.Size() > 0 && (!gesture || BoltReloading()) && BoltWeapon() && IsPrimaryWeaponInMove())
    {
        RightArmBolt(matrix);
        return;
    }
    if (matrix.Size() == 0)
    {
        return;
    }
    if (!gesture)
    {
        LeftArmShortFront(matrix);
        return;
    }
    if (_gestureAction == GestureMagFlip)
    {
        LeftArmShortFront(matrix);
        CantWeapon(matrix);
        LeftArmFlip(matrix);
        RightArmRack(matrix);
        return;
    }
    if (ClearingStoppage())
    {
        // (a pistol's: last, over the arms as AimPistol has them)
        if (ClearKind(_clearedWeapon) == StoppageClear::Slide)
        {
            return;
        }
        LeftArmShortFront(matrix);
        PoseClearing(matrix);
        return;
    }
    if (BeltWeapon())
    {
        LeftArmShortFront(matrix);
        PoseBelt(matrix, *gesture);
        return;
    }
    const float weight = gesture->Weight(GestureLeft(*gesture), _gestureElapsed);
    AnimationRT* anim = gesture->anim[_gestureStance];
    if (weight <= 0.001f || !anim)
    {
        LeftArmShortFront(matrix);
        LeftArmCock(matrix);
        return;
    }
    MATRIX_4_ARRAY(layer, 128);
    anim->PrepareMatrices(layer, std::min(_gestureTime, 0.999f), 1);
    const int attach = gesture->attach;
    if (attach >= matrix.Size() || attach >= layer.Size())
    {
        return;
    }
    // The gesture's upper body, moved onto the legs' hips: bone = legs(attach) *
    // gesture(attach)^-1 * gesture(bone).
    const Matrix4 rebase = matrix[attach] * layer[attach].InverseGeneral();
    const BlendAnimSelections& mask = *gesture->mask;
    for (int i = 0; i < mask.Size(); i++)
    {
        const BlendAnimInfo& info = mask[i];
        const int bone = info.matrixIndex;
        if (bone < 0 || bone >= matrix.Size() || bone >= layer.Size())
        {
            continue;
        }
        const float f = info.factor * weight;
        const Matrix4 layered = rebase * layer[bone];
        matrix[bone] = f >= 0.999f ? layered : matrix[bone] * (1 - f) + layered * f;
    }
    if (_gestureAction == GestureHandGunReload)
    {
        CarryPistolMagazine(anim);
    }
    const float onForegrip = LeftArmShortFront(matrix);
    if (_gestureAction == ManActReloadMagazine)
    {
        RaiseReload(matrix, *gesture, onForegrip);
        CantWeapon(matrix);
        LeftArmReload(matrix);
        HangReloadElbow(matrix);
        LeftArmLaunch(matrix);
        RightArmRack(matrix);
        LeftArmCock(matrix);
    }
}

MovesType::~MovesType() = default;

DynEnum GActionVehNames;

void ManCompact()
{
    MovesTypes.Compact();
}

} // namespace Poseidon
void ManCleanUp()
{
    using namespace Poseidon;
    AnimationRTBank.Clear();
    WeigthBank.Clear();
    MovesTypes.Clear();
}
namespace Poseidon
{

BlendAnimSelections::BlendAnimSelections() = default;

static int CompBlendAnim(const BlendAnimInfo* i1, const BlendAnimInfo* i2)
{
    return i1->matrixIndex - i2->matrixIndex;
}

void BlendAnimSelections::Load(Skeleton* skelet, const ParamEntry& cfg)
{
    Clear();
    Realloc(cfg.GetSize() / 2);
    for (int i = 0; i < cfg.GetSize() - 1; i += 2)
    {
        RStringB name = cfg[i];
        float factor = cfg[i + 1];
        BlendAnimInfo& info = Set(Add());
        int index = skelet->FindBone(name);
        info.matrixIndex = index;
        info.factor = factor;
    }
    // sort by matrix index
    QSort(Data(), Size(), CompBlendAnim);
}

void BlendAnimSelections::AddOther(const BlendAnimSelections& src, float factor)
{
    // both arrays are sorted by matrixIndex; process the lower one each step to stay in sync
    int i = 0, srcI = 0;

    while (i < Size() && srcI < src.Size())
    {
        BlendAnimInfo& info = Set(i);
        const BlendAnimInfo& srcInfo = src.Get(srcI);
        if (info.matrixIndex == srcInfo.matrixIndex)
        {
            info.factor += srcInfo.factor * factor;
            i++;
            srcI++;
        }
        else if (info.matrixIndex > srcInfo.matrixIndex)
        {
            BlendAnimInfo& set = Set(Add());
            set.matrixIndex = srcInfo.matrixIndex;
            set.factor = srcInfo.factor * factor;
            srcI++;
        }
        else
        {
            i++;
        }
    }
    for (; srcI < src.Size(); srcI++)
    {
        const BlendAnimInfo& srcInfo = src.Get(srcI);
        BlendAnimInfo& set = Set(Add());
        set.matrixIndex = srcInfo.matrixIndex;
        set.factor = srcInfo.factor * factor;
    }
}

BlendAnimType::BlendAnimType(const BlendAnimTypeName& name)
{
    _name = name;
    Load(name.motion->GetSkeleton(), *name.cfg);
}

MoveInfo::MoveInfo(MotionType* motion, const ParamEntry& entry)
{
    _motion = motion;

    const ParamEntry& actionMaps = motion->GetEntry() >> "Actions";
    const ParamEntry& blendAnimTypes = motion->GetEntry() >> "BlendAnims";

    motion->InitNoActions(&(actionMaps >> "NoActions"));

    RStringB file = entry >> "file";
    if (file.GetLength() > 0)
    {
        AnimationRTName name;
        name.name = GetAnimationName(file);
        name.skeleton = motion->GetSkeleton();

        bool preload = entry >> "preload";
        _move = AnimationRTBank.New(name);
        if (preload)
        {
            _move->AddPreloadCount();
        }
    }
    RStringB actionsName = entry >> "Actions";
    _actions = motion->NewActionMap(&(actionMaps >> actionsName));
    _disableWeapons = entry >> "disableWeapons";
    _disableWeaponsLong = entry >> "disableWeaponsLong";
    _enableOptics = entry >> "enableOptics";
    _showWeaponAim = entry >> "showWeaponAim";
    _enableMissile = entry >> "enableMissile";
    _enableBinocular = entry >> "enableBinocular";

    _showItemInHand = entry >> "showItemInHand";
    _showItemInRightHand = entry >> "showItemInRightHand";
    _showHandGun = entry >> "showHandGun";

    _onLandBeg = entry >> "onLandBeg";
    _onLandEnd = entry >> "onLandEnd";
    _onLadder = entry >> "onLadder";

    _speed = entry >> "speed";
    if (_speed < 0)
    {
        _speed = -1 / _speed;
    }
    // Ghost Recon's blast deaths (GRDie_*_exp_*: thrown by an explosion)
    // played twice as fast, as quick as a blast throws a man (the owner 12-05)
    if (const char* state = entry.GetName(); strnicmp(state, "GRDie_", 6) == 0 && strstr(state, "_exp_"))
    {
        _speed *= 2;
    }
    _duty = entry >> "duty";
    _soundEnabled = entry >> "soundEnabled";

    _soundOverride = entry >> "soundOverride"; // default - no override
    _soundEdge1 = entry >> "soundEdge1";       // default - no override
    _soundEdge2 = entry >> "soundEdge2";       // default - no override

    _relSpeedMin = entry >> "relSpeedMin";
    _relSpeedMax = entry >> "relSpeedMax";
    RStringB aimingName = entry >> "aiming";
    RStringB legsName = entry >> "legs";
    RStringB headName = entry >> "head";
    _aiming = motion->NewBlendAnimType(blendAnimTypes >> aimingName);
    _legs = motion->NewBlendAnimType(blendAnimTypes >> legsName);
    _head = motion->NewBlendAnimType(blendAnimTypes >> headName);

    _equivalentTo = motion->GetMoveId(entry >> "equivalentTo");
    _variantAfterMin = (entry >> "variantAfter")[0];
    _variantAfterMid = (entry >> "variantAfter")[1];
    _variantAfterMax = (entry >> "variantAfter")[2];
    _interpolSpeed = entry >> "interpolationSpeed";
    _interpolRestart = entry >> "interpolationRestart";

    _limitGunMovement = entry >> "limitGunMovement";

    _terminal = entry >> "terminal"; // all movement stops here

    _aimPrecision = entry >> "aimPrecision";

    _visibleSize = entry >> "visibleSize";

    LoadVariants(_variantsPlayer, nullptr, entry >> "variantsPlayer");
    LoadVariants(_variantsAI, &_variantsPlayer, entry >> "variantsAI");
}

void MoveInfo::LoadVariants(AutoArray<MoveVariant>& vars, AutoArray<MoveVariant>* defaultVars,
                            const ParamEntry& cfg) const
{
    // check first name
    // if the array is {""}, use default variants (if any)
    if (cfg.GetSize() == 1)
    {
        RStringB single = cfg[0];
        if (single.GetLength() == 0)
        {
            if (defaultVars)
            {
                vars = *defaultVars;
                return;
            }
            else
            {
                RptF("No default vars in %s", (const char*)cfg.GetContext());
                return;
            }
        }
    }

    float totalP = 0;
    for (int i = 0; i < cfg.GetSize(); i += 2)
    {
        RStringB name = cfg[i];
        float prop = i + 1 < cfg.GetSize() ? cfg[i + 1] : 1 - totalP;
        MoveVariant& var = vars[vars.Add()];
        var._move = _motion->GetMoveId(name);
        var._probab = prop;
        totalP += prop;
    }
}

MoveId MoveInfo::RandomVariant(const AutoArray<MoveVariant>& vars, float rnd) const
{
    int i = 0;
    for (; i < vars.Size(); i++)
    {
        float prop = vars[i]._probab;
        rnd -= prop;
        if (rnd <= 0)
        {
            break;
        }
    }
    if (i >= vars.Size())
    {
        return MoveIdNone;
    }
    return vars[i]._move;
}

float MoveInfo::GetVariantAfter() const
{
    return GRandGen.Gauss(_variantAfterMin, _variantAfterMid, _variantAfterMax);
}

MoveId MoveInfo::RandomVariantPlayer() const
{
    float rnd = GRandGen.RandomValue();
    return RandomVariant(_variantsPlayer, rnd);
}

MoveId MoveInfo::RandomVariantAI() const
{
    float rnd = GRandGen.RandomValue();
    return RandomVariant(_variantsAI, rnd);
}

ManType::ManType(const ParamEntry* param) : VehicleType(param)
{
    _scopeLevel = 1;
}

void ManType::Load(const ParamEntry& par)
{
    base::Load(par);

    _lightPos = VZero;
    _lightDir = VZero;

    _isMan = par >> "isMan";
    _minGunElev = (float)(par >> "minGunElev") * (H_PI / 180);
    _maxGunElev = (float)(par >> "maxGunElev") * (H_PI / 180);
    _minGunTurn = (float)(par >> "minGunTurn") * (H_PI / 180);
    _maxGunTurn = (float)(par >> "maxGunTurn") * (H_PI / 180);
    _minGunTurnAI = (float)(par >> "minGunTurnAI") * (H_PI / 180);
    _maxGunTurnAI = (float)(par >> "maxGunTurnAI") * (H_PI / 180);
    _cameraOffset = VZero;
    if (const ParamEntry* offset = par.FindEntry("cameraOffset"); offset && offset->GetSize() == 3)
    {
        _cameraOffset = Vector3((*offset)[0], (*offset)[1], (*offset)[2]);
    }

    // trieder fixed to ????30????/????60???? ???????? not config-driven
    _minTriedrElev = -30 * (H_PI / 180);
    _maxTriedrElev = +60 * (H_PI / 180);
    _minTriedrTurn = -30 * (H_PI / 180);
    _maxTriedrTurn = +30 * (H_PI / 180);

    _minHeadTurnAI = (float)(par >> "minHeadTurnAI") * (H_PI / 180);
    _maxHeadTurnAI = (float)(par >> "maxHeadTurnAI") * (H_PI / 180);

    _canHideBodies = par >> "canHideBodies";
    _canDeactivateMines = par >> "canDeactivateMines";

    _head.Load(par);

    _hitSound.Load(par, "hitSounds");

    GetValue(_addSound, par >> "additionalSound");

    _woman = false;
    const ParamEntry* entry = par.FindEntry("woman");
    if (entry)
    {
        _woman = *entry;
    }
}

void ManType::InitShape()
{
    _scopeLevel = 2;

    base::InitShape();
    FixReversedNormals(_shape, "Man");
    ComputeSnowRest(_shape); // (the snow on him stays on the same parts as he moves)

    const ParamEntry& par = *_par;

    for (int l = 0; l < MAX_LOD_LEVELS; l++)
    {
        _nvGogglesProxyIndex[l] = -1;
        if (l >= _shape->NLevels())
        {
            continue;
        }
        Shape* shape = _shape->Level(l);
        if (!shape)
        {
            continue;
        }
        for (int p = 0; p < shape->NProxies(); p++)
        {
            const ProxyObject& po = shape->Proxy(p);
            if (strcmpi(po.name, "nvg_proxy"))
            {
                continue;
            }
            _nvGogglesProxyIndex[l] = p;
            break;
        }
    }

    // the goggles the class wears in place of the proxy's (nvgModel)
    _nvgShape = nullptr;
    _gogglesShape = nullptr;
    if (const ParamEntry* nvg = par.FindEntry("nvgModel"))
    {
        const RStringB name = *nvg;
        if (name.GetLength() > 0)
        {
            _nvgShape = Shapes.New(::GetShapeName(name), false, false);
        }
    }
    // and how they show the night (CfgNVGoggles, by the goggles' model name)
    _nvgLook = NvgLook();
    {
        const ParamEntry* nvg = par.FindEntry("nvgModel");
        const RStringB name = nvg ? RStringB(*nvg) : RStringB();
        const ParamEntry* looks = Pars.FindEntry("CfgNVGoggles");
        // (no set of its own: the West's PVS-7; the Resistance's and anyone
        // else's the older tubes, as before)
        const bool own = name.GetLength() > 0;
        const ParamEntry* look = looks && (own || GetTypicalSide() == TWest)
                                     ? looks->FindEntry(own ? name : RStringB("nvg_proxy"))
                                     : nullptr;
        if (look && look->IsClass())
        {
            auto get = [&](const char* key, float& value)
            {
                if (const ParamEntry* e = look->FindEntry(key))
                {
                    value = static_cast<float>(*e);
                }
            };
            _nvgLook.valid = true;
            get("aperture", _nvgLook.aperture);
            get("noise", _nvgLook.noise);
            get("warp", _nvgLook.warp);
            get("blur", _nvgLook.blur);
            get("gain", _nvgLook.gain);
            float illuminator = 1;
            get("illuminator", illuminator);
            _nvgLook.illuminator = illuminator != 0;
            if (const ParamEntry* s = look->FindEntry("screen"); s && s->GetSize() == 3)
            {
                _nvgLook.screen = Color((*s)[0], (*s)[1], (*s)[2]);
            }
        }
    }

    Shape* mem = _shape->MemoryLevel();
    PoseidonAssert(mem);

    _cameraPoint = mem ? mem->PointIndex("zamerny") : -1;
    _pilotPoint = mem ? mem->FindNamedSel("pilot") : -1;

    _gunPosIndex = mem ? mem->PointIndex("usti hlavne") : -1;
    _gunEndIndex = mem ? mem->PointIndex("konec hlavne") : -1;

    WoundInfo woundInfo;
    woundInfo.LoadAndRegister(_shape, par >> "wounds");
    _headWound.Init(_shape, woundInfo, "head injury", nullptr);
    _bodyWound.Init(_shape, woundInfo, "body injury", nullptr);
    _lArmWound.Init(_shape, woundInfo, "l arm injury", nullptr);
    _rArmWound.Init(_shape, woundInfo, "r arm injury", "p arm injury");
    _lLegWound.Init(_shape, woundInfo, "l leg injury", nullptr);
    _rLegWound.Init(_shape, woundInfo, "r leg injury", "p leg injury");

    _head.InitShape(par, _shape);

    _headHide.Init(_shape, "hlava", nullptr);
    _neckHide.Init(_shape, "krk", nullptr);

    _lightPos = _shape->MemoryPoint("L svetlo");
    _lightDir = _shape->MemoryPoint("konec L svetla") - _lightPos;
    _lightDir.Normalize();

    _insideView = 0;
    _gunnerView = 0;

    _stepLIndex = mem ? mem->PointIndex("stopaL") : -1;
    _stepRIndex = mem ? mem->PointIndex("stopaP") : -1;

    _aimPoint = -1;
    _aimingAxisPoint = -1;
    _headAxisPoint = -1;
    if (mem)
    {
        _aimPoint = mem->PointIndex("zamerny");
        if (_aimPoint < 0)
        {
            LOG_DEBUG(Physics, "No aim point in {}", (const char*)GetName());
        }
        _aimingAxisPoint = mem->PointIndex("osa mireni");
        _headAxisPoint = mem->PointIndex("osa otaceni");
        if (_headAxisPoint < 0)
        {
            _headAxisPoint = _aimingAxisPoint;
        }
    }

    int level;
    level = _shape->FindSpecLevel(VIEW_PILOT);
    if (level >= 0)
    {
        _insideView = level;
        Shape* shape = _shape->LevelOpaque(level);
        shape->MakeCockpit();
    }
    level = _shape->FindSpecLevel(VIEW_GUNNER);
    if (level >= 0)
    {
        _gunnerView = level;
        Shape* shape = _shape->LevelOpaque(level);
        shape->MakeCockpit();
    }

    RStringB moveName = par >> "Moves";
    // The Ghost Recon mod gives stock soldier classes Ghost Recon's moves; classes
    // derived from them elsewhere (addons, mods) that keep a stock model inherit
    // those moves but have the stock skeleton, so they get the stock moves back.
    if (strnicmp(moveName, "CfgMovesGR", 10) == 0 && strnicmp(_shape->GetName(), "gr\\", 3) != 0 &&
        Pars.FindEntry("CfgMovesMC"))
    {
        moveName = "CfgMovesMC";
    }
    const ParamEntry& moves = Pars >> moveName;
    MotionType::Load(moves);

    MovesTypeName name;
    name.shape = _shape;
    name.motionType = this;
    _moveType = MovesTypes.New(name);
    _cuffs.clear();
    if (_isMan && _moveType->GetSkeleton())
    {
        ComputeSnowBody(_shape, _moveType->GetSkeleton(), _moveType->GetWeights()); // (his knees, elbows, hips)
    }

    if (_isMan)
    {
        _gunMatIndex = _moveType->GetSkeleton()->FindBone("zbran");
        _rpgMatIndex = _moveType->GetSkeleton()->FindBone("roura");
        _handMatIndex = _moveType->GetSkeleton()->FindBone("lruka");
        _rightHandMatIndex = _moveType->GetSkeleton()->FindBone("pruka");
        if (_gunMatIndex < 0)
        {
            LOG_ERROR(Physics, "Bone 'zbran' not found in {}", (const char*)_shape->GetName());
        }
        if (_rpgMatIndex < 0)
        {
            LOG_ERROR(Physics, "Bone 'roura' not found in {}", (const char*)_shape->GetName());
        }
        if (_handMatIndex < 0)
        {
            LOG_ERROR(Physics, "Bone 'lruka' not found in {}", (const char*)_shape->GetName());
        }
        if (_rightHandMatIndex < 0)
        {
            LOG_ERROR(Physics, "Bone 'pruka' not found in {}", (const char*)_shape->GetName());
        }
    }
    else
    {
        _gunMatIndex = -1;
        _rpgMatIndex = -1;
        _handMatIndex = -1;
        _rightHandMatIndex = -1;
    }

    // Note: search proxies in memory level instead of MemoryLevel()
    Shape* proxyContainer = _shape->MemoryLevel();
    _priWeaponIndex = -1; // index of corresponding proxy
    _secWeaponIndex = -1;
    _handGunIndex = -1;
    if (proxyContainer)
    {
        for (int i = 0; i < proxyContainer->NProxies(); i++)
        {
            const ProxyObject& proxy = proxyContainer->Proxy(i);
            if (dyn_cast<ProxySecWeapon, Object>(proxy.obj))
            {
                _secWeaponIndex = i;
            }
            else if (dyn_cast<ProxyHandGun, Object>(proxy.obj))
            {
                _handGunIndex = i;
            }
            else if (dyn_cast<ProxyWeapon, Object>(proxy.obj))
            {
                _priWeaponIndex = i;
            }
        }
    }

    int headIndex = GetSkeleton()->FindBone("hlava");
    if (headIndex >= 0)
    {
        _headOnlyWeight.Add(AnimationRTPair(headIndex, 1));
    }
    else
    {
        if (_isMan)
        {
            LOG_ERROR(Physics, "Bone 'hlava' not found in {}", (const char*)_shape->GetName());
        }
    }

    DEF_HIT(_shape, _headHit, "hlava", nullptr, GetArmor() * (float)(par >> "armorHead"));
    DEF_HIT(_shape, _bodyHit, "telo", nullptr, GetArmor() * (float)(par >> "armorBody"));
    DEF_HIT(_shape, _handsHit, "ruce", nullptr, GetArmor() * (float)(par >> "armorHands"));
    DEF_HIT(_shape, _legsHit, "nohy", nullptr, GetArmor() * (float)(par >> "armorLegs"));
}

void ManType::DeinitShape()
{
    _headWound.Unload();
    _bodyWound.Unload();
    _lArmWound.Unload();
    _rArmWound.Unload();
    _lLegWound.Unload();
    _rLegWound.Unload();
    _nvgShape = nullptr;
    _gogglesShape = nullptr;

    MotionType::Unload();
    _moveType = nullptr;
    // Note: compact MovesTypes bank
}

ActionMap* ManType::GetActionMap(MoveId move) const
{
    ActionMap* map = _moveType->GetActionMap(move);
    if (!map)
    {
        map = MotionType::GetNoActions();
    }
    return map;
}

} // namespace Poseidon
