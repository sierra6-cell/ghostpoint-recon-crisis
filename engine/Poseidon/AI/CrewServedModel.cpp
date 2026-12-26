#include <Poseidon/AI/CrewServedModel.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace Poseidon::CrewServed
{
namespace
{
bool SameName(const std::string& a, const char* b)
{
    if (a.size() != std::strlen(b))
    {
        return false;
    }
    for (size_t i = 0; i < a.size(); i++)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
        {
            return false;
        }
    }
    return true;
}

bool SameName(const std::string& a, const std::string& b)
{
    return SameName(a, b.c_str());
}

Vec2 Left(Vec2 facing)
{
    const Vec2 f = Unit(facing);
    return {-f.z, f.x};
}

bool Has(const Carrier& c, const std::string& weapon)
{
    for (const std::string& w : c.weapons)
    {
        if (SameName(w, weapon))
        {
            return true;
        }
    }
    return false;
}
} // namespace

float Distance(Vec2 a, Vec2 b)
{
    return std::hypot(a.x - b.x, a.z - b.z);
}

Vec2 Unit(Vec2 dir)
{
    const float d = std::hypot(dir.x, dir.z);
    return d > 1e-4f ? Vec2{dir.x / d, dir.z / d} : Vec2{0, 1};
}

// --- the loaded weapon --------------------------------------------------------

const std::vector<LoadedWeapon>& LoadedWeapons()
{
    // The Carl Gustav: the loader, pressed against the gunner's right side,
    // opens the venturi, loads and taps the gunner's helmet, about 5.5 s (its
    // 12 s magazineReloadTime / 2.2), the tube kept on the shoulder; alone the
    // gunner takes it off his shoulder to do it: the reload animation (2 s) and
    // 8 s more. The loader holding him halves his sway. Its back-blast: 30 m
    // behind, a 60 degree cone (the danger area).
    static const std::vector<LoadedWeapon> weapons = {
        {"CarlGustavLauncher", 2.2f, 8.0f, 0.5f, 1.3f, 3.0f, 30.0f, 30.0f},
    };
    return weapons;
}

const LoadedWeapon* FindLoaded(const std::string& weapon)
{
    for (const LoadedWeapon& w : LoadedWeapons())
    {
        if (SameName(weapon, w.weapon))
        {
            return &w;
        }
    }
    return nullptr;
}

Vec2 LoaderSpot(Vec2 gunner, Vec2 facing)
{
    const Vec2 f = Unit(facing);
    const Vec2 l = Left(facing);
    // (0.7 m to the right, a hand on his shoulder; a little behind him, clear
    // of the back-blast's cone, which starts 0.3 m back)
    return {gunner.x - l.x * 0.7f - f.x * 0.15f, gunner.z - l.z * 0.7f - f.z * 0.15f};
}

bool InBackBlast(const LoadedWeapon& w, Vec2 gunner, Vec2 facing, Vec2 p)
{
    const Vec2 f = Unit(facing);
    const Vec2 rel{p.x - gunner.x, p.z - gunner.z};
    const float back = -(rel.x * f.x + rel.z * f.z); // metres behind him
    if (back <= 0.3f || back > w.blastLength)
    {
        return false;
    }
    const float side = std::fabs(rel.x * -f.z + rel.z * f.x);
    return side <= back * std::tan(w.blastHalfAngle * 3.14159265f / 180.0f);
}

int PickLoader(Vec2 gunner, const std::vector<LoaderCandidate>& candidates, int current)
{
    auto qualifies = [](const LoaderCandidate& c) { return c.alive && c.onFoot && c.rounds > 0 && !c.hasLauncher; };
    for (const LoaderCandidate& c : candidates)
    {
        if (c.id == current && qualifies(c))
        {
            return current;
        }
    }
    int best = -1;
    bool bestTeam = false;
    float bestDistance = 0;
    for (const LoaderCandidate& c : candidates)
    {
        if (!qualifies(c))
        {
            continue;
        }
        const float d = Distance(gunner, c.pos);
        const bool better = best < 0 || (c.sameTeam && !bestTeam) || (c.sameTeam == bestTeam && d < bestDistance);
        if (better)
        {
            best = c.id;
            bestTeam = c.sameTeam;
            bestDistance = d;
        }
    }
    return best;
}

// --- the deployed weapon ------------------------------------------------------

const std::vector<DeployedWeapon>& DeployedWeapons()
{
    // The M2 on its M3 tripod, in the medium mount (the mod's GR_M2Medium,
    // its gunner sitting behind it): the receiver (38 kg with the barrel
    // off: here the gunner's), the tripod, and the barrel in its bag with
    // the ammunition (100-round boxes): all three to set it up. Setting it up takes a drilled
    // crew about a quarter of a minute once at the spot; a belt change with
    // the assistant feeding it a few seconds.
    static const std::vector<DeployedWeapon> weapons = {
        {"M2",
         "M2",
         "GR_M2Medium",
         {"GR_M2Receiver", "GR_M2Tripod", "GR_M2Ammo"},
         3,
         "GR_M2Ammo",
         4,
         1,
         25.0f,
         15.0f,
         10.0f,
         0.4f,
         4.0f},
        // The TOW on its tripod (the mod's GR_TOW, its gunner kneeling at the
        // sight): the traversing unit with the launch tube (the gunner's), the
        // tripod and the battery box with the sights and the fire control,
        // all three to set it up; the tripod's and the traverse's carriers
        // bring a missile each, the fourth man two more. A drilled crew sets
        // it up in about a minute; reloading with the loader beside the tube
        // goes faster.
        {"TOW",
         "TOW",
         "GR_TOW",
         {"GR_TOWTraverse", "GR_TOWTripod", "GR_TOWSight", "GR_TOWMissiles"},
         3,
         "GR_TOWMissiles",
         2,
         2,
         25.0f,
         60.0f,
         45.0f,
         0.6f,
         4.0f,
         true},
        // The 9K111 Fagot on its tripod (the mod's GR_Fagot, the East's,
        // its gunner kneeling at the sight): the launcher with its sight (the
        // gunner's), the tripod, the guidance unit, all three to set it up; the
        // gunner brings a missile, the fourth man three more. Set up in under a
        // minute (the owner 11-25).
        {"Fagot",
         "9K111 Fagot",
         "GR_Fagot",
         {"GR_FagotSight", "GR_FagotTripod", "GR_FagotGuidance", "GR_FagotMissiles"},
         3,
         "GR_FagotMissiles",
         3,
         1,
         25.0f,
         45.0f,
         30.0f,
         0.6f,
         4.0f,
         true},
        // The mortars (the mod's GR_M252, GR_Podnos, the gunner kneeling at the
        // sight): the tube (the gunner's), the bipod with the sight, the base
        // plate (with the first ammunition bearer's two packs), all three
        // needed; the other bearer two packs more.
        // A drilled crew puts one into action in about three quarters of a
        // minute, out of action in half a minute.
        {"M252",
         "M252 mortar",
         "GR_M252",
         {"GR_M252Tube", "GR_M252Mount", "GR_M252BasePlate", "GR_M252Ammo"},
         3,
         "GR_M252Ammo",
         0,
         0,
         25.0f,
         45.0f,
         30.0f,
         1.0f,
         4.0f,
         false,
         true},
        {"Podnos",
         "2B14 Podnos",
         "GR_Podnos",
         {"GR_PodnosTube", "GR_PodnosMount", "GR_PodnosBasePlate", "GR_PodnosAmmo"},
         3,
         "GR_PodnosAmmo",
         0,
         0,
         25.0f,
         45.0f,
         30.0f,
         1.0f,
         4.0f,
         false,
         true},
    };
    return weapons;
}

const DeployedWeapon* FindDeployed(const std::string& name)
{
    for (const DeployedWeapon& w : DeployedWeapons())
    {
        if (SameName(name, w.name))
        {
            return &w;
        }
    }
    return nullptr;
}

const DeployedWeapon* FindByPart(const std::string& weapon, int* part)
{
    for (const DeployedWeapon& w : DeployedWeapons())
    {
        for (size_t i = 0; i < w.parts.size(); i++)
        {
            if (SameName(weapon, w.parts[i]))
            {
                if (part)
                {
                    *part = static_cast<int>(i);
                }
                return &w;
            }
        }
    }
    return nullptr;
}

const DeployedWeapon* FindByVehicle(const std::string& vehicle)
{
    for (const DeployedWeapon& w : DeployedWeapons())
    {
        if (SameName(vehicle, w.vehicle))
        {
            return &w;
        }
    }
    return nullptr;
}

PartCarriers FindCarriers(const DeployedWeapon& w, Vec2 at, const std::vector<Carrier>& soldiers, int self)
{
    PartCarriers result;
    result.carrier.assign(w.parts.size(), -1);
    std::vector<int> used;
    auto taken = [&](int id) { return std::find(used.begin(), used.end(), id) != used.end(); };
    // his own part first: he is the one setting it up
    for (const Carrier& c : soldiers)
    {
        if (c.id != self || !c.alive || !c.onFoot)
        {
            continue;
        }
        for (size_t p = 0; p < w.parts.size(); p++)
        {
            if (Has(c, w.parts[p]))
            {
                result.carrier[p] = c.id;
                used.push_back(c.id);
                break;
            }
        }
    }
    for (size_t p = 0; p < w.parts.size(); p++)
    {
        if (result.carrier[p] >= 0)
        {
            continue;
        }
        float best = 0;
        for (const Carrier& c : soldiers)
        {
            if (!c.alive || !c.onFoot || taken(c.id) || !Has(c, w.parts[p]))
            {
                continue;
            }
            const float d = Distance(c.pos, at);
            if (d > w.gatherRange)
            {
                continue;
            }
            if (result.carrier[p] < 0 || d < best)
            {
                result.carrier[p] = c.id;
                best = d;
            }
        }
        if (result.carrier[p] >= 0)
        {
            used.push_back(result.carrier[p]);
        }
    }
    return result;
}

bool CanSetUp(const DeployedWeapon& w, const PartCarriers& carriers)
{
    for (int p = 0; p < w.partsNeeded && p < static_cast<int>(carriers.carrier.size()); p++)
    {
        if (carriers.carrier[p] < 0)
        {
            return false;
        }
    }
    return static_cast<int>(carriers.carrier.size()) >= w.partsNeeded;
}

Vec2 TeamSpot(Role role, Vec2 gun, Vec2 facing)
{
    const Vec2 f = Unit(facing);
    const Vec2 l = Left(facing);
    switch (role)
    {
        case Role::Gunner:
            return {gun.x - f.x * 0.9f, gun.z - f.z * 0.9f};
        case Role::Assistant:
            return {gun.x + l.x * 1.0f - f.x * 0.5f, gun.z + l.z * 1.0f - f.z * 0.5f};
        case Role::AmmoBearer:
            return {gun.x + l.x * 2.0f - f.x * 2.5f, gun.z + l.z * 2.0f - f.z * 2.5f};
    }
    return gun;
}

std::vector<int> AssignRoles(const PartCarriers& carriers, int self)
{
    std::vector<int> roles(3, -1);
    roles[static_cast<int>(Role::Gunner)] = self;
    std::vector<int> others;
    for (int id : carriers.carrier)
    {
        if (id >= 0 && id != self && std::find(others.begin(), others.end(), id) == others.end())
        {
            others.push_back(id);
        }
    }
    if (!others.empty())
    {
        roles[static_cast<int>(Role::Assistant)] = others.front();
    }
    if (others.size() > 1)
    {
        roles[static_cast<int>(Role::AmmoBearer)] = others.back();
    }
    return roles;
}

void Advance(SetupClock& clock, float dt, bool allThere)
{
    if (Working(clock) || allThere)
    {
        clock.worked += dt;
        // (once working the walk is over: stragglers don't stop the work)
        if (clock.walked < WalkLimit)
        {
            clock.walked = WalkLimit;
        }
        return;
    }
    clock.walked += dt;
}

bool Working(const SetupClock& clock)
{
    return clock.walked >= WalkLimit || clock.worked > 0;
}

float Progress(const DeployedWeapon& w, const SetupClock& clock)
{
    return w.setupTime > 0 ? std::clamp(clock.worked / w.setupTime, 0.0f, 1.0f) : 1.0f;
}
} // namespace Poseidon::CrewServed
