#include <Poseidon/AI/InventoryRules.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/EntityAI.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>

namespace Poseidon::InventoryRules
{
namespace
{
const ParamEntry* Config()
{
    return Pars.FindEntry("CfgGRInventory");
}

int ConfigInt(const char* name, int fallback)
{
    const ParamEntry* cfg = Config();
    const ParamEntry* entry = cfg ? cfg->FindEntry(name) : nullptr;
    return entry ? entry->GetInt() : fallback;
}

AmmoSimulation SimulationOf(const MagazineType* magazine)
{
    if (magazine && magazine->_modes.Size() > 0 && magazine->_modes[0] && magazine->_modes[0]->_ammo)
    {
        return magazine->_modes[0]->_ammo->_simulation;
    }
    return AmmoNone;
}

// Which of `weapon`'s muzzles loads `magazine` (-1: none).
int MuzzleFor(const WeaponType* weapon, const MagazineType* magazine)
{
    for (int m = 0; weapon && m < weapon->_muzzles.Size(); m++)
    {
        const MuzzleType* muzzle = weapon->_muzzles[m];
        for (int i = 0; muzzle && i < muzzle->_magazines.Size(); i++)
        {
            if (muzzle->_magazines[i] == magazine)
            {
                return m;
            }
        }
    }
    return -1;
}

bool Thrown(const MagazineType* magazine)
{
    // (looked up each time: a reference kept to the end outlived the renderer)
    const Ref<WeaponType> thrown = WeaponTypes.New("Throw");
    return thrown && MuzzleFor(thrown, magazine) >= 0;
}

bool DisposableClass(const ParamEntry* cls)
{
    const ParamEntry* entry = cls ? cls->FindEntry("disposable") : nullptr;
    return entry && entry->GetInt() != 0;
}
} // namespace

bool Active()
{
    return Config() != nullptr;
}

bool IsDisposable(const WeaponType* weapon)
{
    return weapon && DisposableClass(weapon->_parClass);
}

bool IsDisposable(const MagazineType* magazine)
{
    return magazine && DisposableClass(magazine->_parClass);
}

UnderBarrel UnderBarrelOf(const WeaponType* primary)
{
    for (int m = 1; primary && m < primary->_muzzles.Size(); m++)
    {
        const MuzzleType* muzzle = primary->_muzzles[m];
        if (!muzzle || muzzle->_magazines.Size() == 0)
        {
            continue;
        }
        // (the MasterKey fires shot, the grenade launchers shells)
        return SimulationOf(muzzle->_magazines[0]) == AmmoShotBullet ? UnderBarrel::Shotgun
                                                                      : UnderBarrel::GrenadeLauncher;
    }
    return UnderBarrel::None;
}

const WeaponType* PrimaryOf(const EntityAI* ai)
{
    for (int i = 0; ai && i < ai->NWeaponSystems(); i++)
    {
        const WeaponType* weapon = ai->GetWeaponSystem(i);
        if (weapon && (weapon->_weaponType & MaskSlotPrimary) != 0)
        {
            return weapon;
        }
    }
    return nullptr;
}

const WeaponType* LauncherFor(const EntityAI* ai, const MagazineType* magazine)
{
    for (int i = 0; ai && i < ai->NWeaponSystems(); i++)
    {
        const WeaponType* weapon = ai->GetWeaponSystem(i);
        if (weapon && (weapon->_weaponType & MaskSlotSecondary) != 0 && (weapon->_weaponType & MaskSlotPrimary) == 0 &&
            MuzzleFor(weapon, magazine) >= 0)
        {
            return weapon;
        }
    }
    return nullptr;
}

Kind KindOf(const MagazineType* magazine, const WeaponType* primary, const WeaponType* launcher)
{
    if (!magazine || (magazine->_magazineType & MaskSlotItem) == 0)
    {
        return Kind::Other; // pistol magazines, and what takes no slot
    }
    const int muzzle = MuzzleFor(primary, magazine);
    if (muzzle == 0)
    {
        return Kind::Primary;
    }
    if (muzzle > 0)
    {
        return Kind::UnderBarrel;
    }
    const AmmoSimulation simulation = SimulationOf(magazine);
    if (simulation == AmmoShotMissile || simulation == AmmoShotRocket)
    {
        if (launcher && MuzzleFor(launcher, magazine) >= 0)
        {
            return IsDisposable(launcher) ? Kind::Disposable : Kind::Rocket;
        }
        return IsDisposable(magazine) ? Kind::Disposable : Kind::Rocket;
    }
    if (Thrown(magazine))
    {
        return simulation == AmmoShotSmoke ? Kind::Smoke : Kind::Frag;
    }
    if (simulation == AmmoShotBullet)
    {
        return Kind::Primary; // another rifle's
    }
    return Kind::Other;
}

int Limit(Kind kind, const WeaponType* primary, const WeaponType* launcher)
{
    const UnderBarrel under = UnderBarrelOf(primary);
    switch (kind)
    {
        case Kind::Primary:
            return under == UnderBarrel::GrenadeLauncher ? ConfigInt("primaryWithGrenadeLauncher", 6)
                   : under == UnderBarrel::Shotgun        ? ConfigInt("primaryWithShotgun", 8)
                                                          : ConfigInt("primary", 10);
        case Kind::UnderBarrel:
            return under == UnderBarrel::Shotgun ? ConfigInt("shotgun", 4) : ConfigInt("grenadeLauncher", 6);
        case Kind::Frag: return ConfigInt("frag", 2);
        case Kind::Smoke: return ConfigInt("smoke", 2);
        case Kind::Rocket: return ConfigInt("rockets", 2);
        // the one in the tube, and only with the launcher
        case Kind::Disposable: return launcher && IsDisposable(launcher) ? 1 : 0;
        case Kind::Other: break;
    }
    return -1;
}

bool MayCarry(const EntityAI* ai, const MagazineType* magazine)
{
    const WeaponType* primary = PrimaryOf(ai);
    const WeaponType* launcher = LauncherFor(ai, magazine);
    const Kind kind = KindOf(magazine, primary, launcher);
    int limit = Limit(kind, primary, launcher);
    // a crew-served weapon's assistant (no launcher of his own) carries its
    // rounds: as many as his rounds carrier holds
    if (kind == Kind::Rocket && !launcher)
    {
        for (int i = 0; i < ai->NWeaponSystems(); i++)
        {
            const WeaponType* weapon = ai->GetWeaponSystem(i);
            const ParamEntry* cls = weapon ? static_cast<const ParamEntry*>(weapon->_parClass) : nullptr;
            const ParamEntry* forEntry = cls ? cls->FindEntry("carriesRoundsFor") : nullptr;
            if (!forEntry)
            {
                continue;
            }
            const RStringB forName = *forEntry;
            const Ref<WeaponType> served = WeaponTypes.New(forName);
            if (served && MuzzleFor(served, magazine) >= 0)
            {
                const ParamEntry* count = cls->FindEntry("roundsCarried");
                limit = count ? count->GetInt() : 3;
            }
        }
    }
    if (limit < 0)
    {
        return true;
    }
    int count = 0;
    for (int i = 0; i < ai->NMagazines(); i++)
    {
        const Magazine* m = ai->GetMagazine(i);
        if (m && m->_ammo > 0 && KindOf(m->_type, primary, LauncherFor(ai, m->_type)) == kind)
        {
            count++;
        }
    }
    return count < limit;
}
} // namespace Poseidon::InventoryRules
