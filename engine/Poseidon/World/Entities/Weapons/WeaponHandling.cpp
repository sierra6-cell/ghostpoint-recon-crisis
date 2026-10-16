#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>

#include <cctype>

namespace Poseidon::WeaponHandling
{
namespace
{
constexpr float DegToRad = 3.14159265f / 180.0f;

// Tuning table, one row per HandlingClass.
struct ClassTuning
{
    float floatZoneDeg;
    float follow;
    float sway;
};

constexpr ClassTuning Tuning[] = {
    /* Light   */ {0.0f, 1.0f, 0.7f},
    /* Rifle   */ {3.0f, 1.0f, 1.0f},
    /* RifleGL */ {5.0f, 0.75f, 1.2f},
    /* Heavy   */ {8.0f, 0.5f, 1.5f},
};

bool EqualsNoCase(const char* a, const char* b)
{
    for (; *a && *b; a++, b++)
    {
        if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
        {
            return false;
        }
    }
    return *a == *b;
}

const ClassTuning& Get(HandlingClass handling)
{
    return Tuning[static_cast<int>(handling)];
}

constexpr float StandingSway = 1.0f;
constexpr float KneelingSway = 0.7f;
constexpr float ProneSway = 0.45f;
constexpr float BipodSway = 0.35f;
} // namespace

HandlingClass Classify(const WeaponTraits& traits)
{
    if (traits.launcher)
    {
        return HandlingClass::Heavy;
    }
    if (traits.handGun)
    {
        return HandlingClass::Light;
    }
    if (traits.magazineAmmo >= MachineGunMinAmmo)
    {
        return HandlingClass::Heavy;
    }
    if (traits.muzzles > 1)
    {
        return HandlingClass::RifleGL;
    }
    return HandlingClass::Rifle;
}

bool ParseHandling(const char* text, HandlingClass& out)
{
    if (!text)
    {
        return false;
    }
    if (EqualsNoCase(text, "light"))
    {
        out = HandlingClass::Light;
    }
    else if (EqualsNoCase(text, "rifle"))
    {
        out = HandlingClass::Rifle;
    }
    else if (EqualsNoCase(text, "rifleGL"))
    {
        out = HandlingClass::RifleGL;
    }
    else if (EqualsNoCase(text, "heavy"))
    {
        out = HandlingClass::Heavy;
    }
    else
    {
        return false;
    }
    return true;
}

bool HasBipod(const WeaponTraits& traits, HandlingClass handling)
{
    if (traits.launcher || traits.handGun)
    {
        return false;
    }
    if (handling == HandlingClass::Heavy)
    {
        return true;
    }
    return traits.minOpticsZoom <= SniperZoomMax;
}

float FloatZone(HandlingClass handling)
{
    return Get(handling).floatZoneDeg * DegToRad;
}

bool InstantFollow(HandlingClass handling)
{
    return handling == HandlingClass::Light;
}

float FollowFactor(HandlingClass handling)
{
    return Get(handling).follow;
}

float SwayFactor(HandlingClass handling, Stance stance, bool bipod)
{
    float factor = Get(handling).sway;
    switch (stance)
    {
        case Stance::Standing:
            factor *= StandingSway;
            break;
        case Stance::Kneeling:
            factor *= KneelingSway;
            break;
        case Stance::Prone:
            factor *= bipod ? ProneSway * BipodSway : ProneSway;
            break;
    }
    return factor;
}
} // namespace Poseidon::WeaponHandling
