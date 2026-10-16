#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>

#include <cctype>
#include <cmath>

namespace Poseidon::WeaponHandling
{
namespace
{
constexpr float Pi = 3.14159265f;
constexpr float DegToRad = Pi / 180.0f;

// Tuning table, one row per HandlingClass.
struct ClassTuning
{
    float floatZoneDeg;
    float followAccel;  // rad/s^2
    float sway;         // weight factor kneeling and prone
    float standingSway; // weight factor standing, where weight shows most
};

constexpr ClassTuning Tuning[] = {
    /* Light    */ {1.0f, 0.0f, 0.7f, 0.8f},
    /* Rifle    */ {3.0f, 8.0f, 1.0f, 1.3f},
    /* RifleGL  */ {5.0f, 3.5f, 1.2f, 1.7f},
    /* Heavy    */ {8.0f, 1.5f, 1.5f, 2.4f},
    /* Launcher */ {10.0f, 0.7f, 1.8f, 3.0f},
};

constexpr float KneelingSway = 0.6f;
constexpr float ProneSway = 0.35f;

// Breathing cycle at rest for a weight factor of 1, and how much a fully
// tired soldier adds on top.
constexpr float BreathSwayDeg = 0.2f;
constexpr float TiredBreathSway = 3.0f;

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
} // namespace

HandlingClass Classify(const WeaponTraits& traits)
{
    if (traits.launcher)
    {
        return HandlingClass::Launcher;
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
    else if (EqualsNoCase(text, "launcher"))
    {
        out = HandlingClass::Launcher;
    }
    else
    {
        return false;
    }
    return true;
}

bool HasBipod(const WeaponTraits& traits, HandlingClass handling)
{
    if (traits.launcher || traits.handGun || handling == HandlingClass::Launcher)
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

float FollowAcceleration(HandlingClass handling)
{
    return Get(handling).followAccel;
}

float FollowStep(float wanted, float current, float& speed, float gain, float maxAccel, float maxSpeed, float deltaT)
{
    float deltaPos = wanted - current;
    float distance = std::fabs(deltaPos);
    float desired = deltaPos * gain;
    // Never go faster than we can still stop from before reaching the aim
    // (allowing for braking only taking effect from the next step).
    float brake = maxAccel * deltaT;
    float stopSpeed = std::sqrt(2 * maxAccel * distance + 0.25f * brake * brake) - 0.5f * brake;
    if (stopSpeed < 0)
    {
        stopSpeed = 0;
    }
    if (std::fabs(desired) > stopSpeed)
    {
        desired = deltaPos < 0 ? -stopSpeed : stopSpeed;
    }
    if (std::fabs(desired) * deltaT > distance)
    {
        desired = deltaPos / deltaT;
    }
    float change = desired - speed;
    float maxChange = brake;
    if (change > maxChange)
    {
        change = maxChange;
    }
    else if (change < -maxChange)
    {
        change = -maxChange;
    }
    speed += change;
    if (speed > maxSpeed)
    {
        speed = maxSpeed;
    }
    else if (speed < -maxSpeed)
    {
        speed = -maxSpeed;
    }
    return speed * deltaT;
}

float SwayFactor(HandlingClass handling, Stance stance, bool bipod, bool braced)
{
    const ClassTuning& tuning = Get(handling);
    if (stance == Stance::Prone || braced)
    {
        return bipod ? 0.0f : tuning.sway * ProneSway;
    }
    if (stance == Stance::Kneeling)
    {
        return tuning.sway * KneelingSway;
    }
    return tuning.standingSway;
}

float BreathSwayAmplitude(HandlingClass handling, Stance stance, bool bipod, bool braced, float tired)
{
    if (tired < 0)
    {
        tired = 0;
    }
    else if (tired > 1)
    {
        tired = 1;
    }
    return BreathSwayDeg * DegToRad * SwayFactor(handling, stance, bipod, braced) * (1 + TiredBreathSway * tired);
}

float BreathPeriod(float waveSeconds, float playbackRate)
{
    if (waveSeconds <= 0)
    {
        waveSeconds = DefaultBreathSeconds;
    }
    if (playbackRate <= 0.01f)
    {
        playbackRate = 0.01f;
    }
    return waveSeconds / playbackRate;
}

float AdvanceBreathPhase(float phase, float deltaT, float period)
{
    if (period <= 0)
    {
        return phase;
    }
    phase += deltaT / period;
    return phase - std::floor(phase);
}

void BreathOffset(float phase, float amplitude, float& up, float& side)
{
    float angle = 2 * Pi * phase;
    up = amplitude * std::sin(angle);
    side = 0.4f * amplitude * std::sin(2 * angle);
}
} // namespace Poseidon::WeaponHandling
