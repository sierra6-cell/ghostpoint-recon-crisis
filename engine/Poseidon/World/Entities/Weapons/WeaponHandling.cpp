#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>

#include <algorithm>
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
    float accel;    // rad/s^2
    float maxSpeed; // rad/s
    float sway;     // random sway multiplier
    float breath;   // breathing sway multiplier when standing
};

constexpr ClassTuning Tuning[] = {
    /* Light         */ {0.0f, 0.0f, 0.0f, 0.7f, 0.6f},
    /* Rifle         */ {3.0f, 8.0f, 4.5f, 1.0f, 1.0f},
    /* RifleAttached */ {5.0f, 6.0f, 3.8f, 1.25f, 1.4f},
    /* LightLauncher */ {6.0f, 5.0f, 3.3f, 1.4f, 1.7f},
    /* MachineGun    */ {8.0f, 3.5f, 2.6f, 1.8f, 2.4f},
    /* Launcher      */ {10.0f, 2.2f, 2.0f, 2.2f, 3.0f},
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

// Random sway by stance.
constexpr float StandingSway = 1.6f;
constexpr float KneelingSway = 1.0f;
constexpr float ProneSway = 0.5f;

// Breathing sway: amplitude of a rested rifleman standing, in radians, and how
// much stance scales it. Off their feet, weight matters less.
constexpr float BreathAmplitude = 0.008f;
constexpr float KneelingBreath = 0.55f;
constexpr float ProneBreath = 0.3f;
constexpr float KneelingWeightSpread = 0.5f;
constexpr float ProneWeightSpread = 0.3f;
// Fully winded, breathing sway is this many times the rested amplitude.
constexpr float WindedBreath = 4.0f;
// Side-to-side part of the figure-of-eight, relative to the up-and-down part.
constexpr float BreathTurnRatio = 0.45f;

// Recoil on a bipod when prone.
constexpr float BipodRecoil = 0.3f;

// Used when the breathing sound is not playing (e.g. out of earshot).
constexpr float DefaultBreathLength = 3.0f;

// The gun closes in on the aim no faster than it can brake at half its
// acceleration (sqrt(accel * error)), leaving room for frame steps. Within
// SettleRange of the aim it eases in linearly instead, which needs at most
// full acceleration to follow.
constexpr float SettleRange = 0.01f;
constexpr float MaxFollowStep = 1.0f / 60;

// Prone, or resting the weapon on cover, steadies it the same way.
Stance Rested(Stance stance, bool cover)
{
    return cover ? Stance::Prone : stance;
}
} // namespace

HandlingClass Classify(const WeaponTraits& traits)
{
    if (traits.launcher)
    {
        return traits.lightLauncher ? HandlingClass::LightLauncher : HandlingClass::Launcher;
    }
    if (traits.handGun)
    {
        return HandlingClass::Light;
    }
    if (traits.magazineAmmo >= MachineGunMinAmmo)
    {
        return HandlingClass::MachineGun;
    }
    if (traits.muzzles > 1 || traits.minOpticsZoom <= SniperZoomMax)
    {
        return HandlingClass::RifleAttached;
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
    else if (EqualsNoCase(text, "rifleAttached") || EqualsNoCase(text, "rifleGL"))
    {
        out = HandlingClass::RifleAttached;
    }
    else if (EqualsNoCase(text, "lightLauncher"))
    {
        out = HandlingClass::LightLauncher;
    }
    else if (EqualsNoCase(text, "machineGun") || EqualsNoCase(text, "heavy"))
    {
        out = HandlingClass::MachineGun;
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
    if (traits.launcher || traits.handGun || handling == HandlingClass::Launcher ||
        handling == HandlingClass::LightLauncher)
    {
        return false;
    }
    if (handling == HandlingClass::MachineGun)
    {
        return true;
    }
    return traits.minOpticsZoom <= SniperZoomMax;
}

bool IsLightLauncherName(const char* className)
{
    if (!className)
    {
        return false;
    }
    for (const char* prefix : {"LAW", "RPG"})
    {
        const char* a = className;
        const char* b = prefix;
        while (*b && *a && std::toupper(static_cast<unsigned char>(*a)) == *b)
        {
            a++;
            b++;
        }
        if (!*b)
        {
            return true;
        }
    }
    return false;
}

float FloatZone(HandlingClass handling)
{
    return Get(handling).floatZoneDeg * DegToRad;
}

bool InstantFollow(HandlingClass handling)
{
    return handling == HandlingClass::Light;
}

FollowLimits Follow(HandlingClass handling)
{
    return {Get(handling).accel, Get(handling).maxSpeed};
}

void StepFollow(float& pos, float& speed, float target, float targetSpeed, const FollowLimits& limits, float deltaT)
{
    if (limits.accel <= 0 || deltaT <= 0)
    {
        pos = target;
        speed = targetSpeed;
        return;
    }
    int steps = static_cast<int>(std::ceil(deltaT / MaxFollowStep));
    float dt = deltaT / steps;
    float settle = std::sqrt(limits.accel / SettleRange);
    for (int i = 0; i < steps; i++)
    {
        // Where the aim will be at the end of this step.
        float aim = target - targetSpeed * dt * (steps - 1 - i);
        float error = aim - pos;
        float absError = std::fabs(error);
        // Fastest closing speed from which the gun can still brake to a stop on the aim.
        float closing = std::min(std::sqrt(limits.accel * absError), settle * absError);
        float wanted = targetSpeed + std::copysign(closing, error);
        float change = std::clamp(wanted - speed, -limits.accel * dt, limits.accel * dt);
        speed = std::clamp(speed + change, -limits.maxSpeed, limits.maxSpeed);
        pos += speed * dt;
    }
    // Settled: stop creeping.
    if (std::fabs(target - pos) < 1e-4f && std::fabs(speed - targetSpeed) < limits.accel * deltaT)
    {
        pos = target;
        speed = targetSpeed;
    }
}

float SwayFactor(HandlingClass handling, Stance stance, bool bipod, bool cover)
{
    stance = Rested(stance, cover);
    if (bipod && stance == Stance::Prone)
    {
        return 0;
    }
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
            factor *= ProneSway;
            break;
    }
    return factor;
}

SwayOffset BreathingSway(HandlingClass handling, Stance stance, bool bipod, bool cover, float winded, float phase)
{
    stance = Rested(stance, cover);
    if (bipod && stance == Stance::Prone)
    {
        return {0, 0};
    }
    float weight = Get(handling).breath;
    float amplitude = BreathAmplitude;
    switch (stance)
    {
        case Stance::Standing:
            amplitude *= weight;
            break;
        case Stance::Kneeling:
            amplitude *= KneelingBreath * (1 + (weight - 1) * KneelingWeightSpread);
            break;
        case Stance::Prone:
            amplitude *= ProneBreath * (1 + (weight - 1) * ProneWeightSpread);
            break;
    }
    amplitude *= 1 + (WindedBreath - 1) * std::clamp(winded, 0.0f, 1.0f);
    float angle = 2 * Pi * phase;
    // A slow figure of eight: up and down with each breath, side to side twice.
    return {amplitude * std::sin(angle), amplitude * BreathTurnRatio * std::sin(2 * angle)};
}

float BreathPeriod(float soundLength, float soundFreq, float winded)
{
    if (soundLength <= 0)
    {
        soundLength = DefaultBreathLength;
    }
    if (soundFreq <= 0)
    {
        soundFreq = 1;
    }
    // Same playback rate the breathing sound uses (Man::SimulateSound).
    float rate = soundFreq * (std::clamp(winded, 0.0f, 1.0f) + 1) * 0.5f;
    return soundLength / rate;
}

float UpdateWinded(float winded, float tired, float recovery, float deltaT)
{
    float target = std::min(1.0f, tired * WindedGain);
    if (target >= winded)
    {
        return target;
    }
    return std::max(target, winded - recovery * WindedRecoveryScale * deltaT);
}

float RecoilFactor(Stance stance, bool bipod)
{
    return bipod && stance == Stance::Prone ? BipodRecoil : 1.0f;
}
} // namespace Poseidon::WeaponHandling
