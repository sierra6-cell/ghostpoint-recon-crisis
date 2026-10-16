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
    float accel;        // rad/s^2
    float maxSpeed;     // rad/s
    float sway;         // random sway multiplier
    float breathRested; // breathing sway, in units of BreathAmplitude, when rested
    float breathWinded; // the same after a full sprint
};

constexpr ClassTuning Tuning[] = {
    /* Light         */ {0.0f, 0.0f, 0.0f, 0.7f, 0.0f, 2.4f},
    /* Rifle         */ {3.0f, 4.0f, 3.3f, 1.0f, 1.0f, 4.0f},
    /* RifleAttached */ {5.0f, 2.5f, 2.8f, 1.2f, 1.4f, 5.0f},
    /* LightLauncher */ {6.0f, 2.1f, 2.6f, 1.35f, 1.7f, 5.6f},
    /* MachineGun    */ {8.0f, 1.5f, 2.0f, 1.8f, 2.6f, 7.5f},
    /* Launcher      */ {9.0f, 1.1f, 1.6f, 2.2f, 3.2f, 9.0f},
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
constexpr float StandingSway = 1.0f;
constexpr float KneelingSway = 0.7f;
constexpr float ProneSway = 0.45f;

// Breathing sway: amplitude of a rested rifleman standing, in radians, and how
// much stance scales it.
constexpr float BreathAmplitude = 0.0025f;
constexpr float KneelingBreath = 0.55f;
constexpr float ProneBreath = 0.3f;
// Side-to-side part of the figure-of-eight, relative to the up-and-down part.
constexpr float BreathTurnRatio = 0.45f;

// Slow, calm breathing when rested, in seconds per breath.
constexpr float RestedBreathPeriod = 4.5f;
// Length of the stock breathing loop (People\breath), used when it isn't playing.
constexpr float DefaultBreathLength = 1.16f;

// Random jitter at rest. Pistols and SMGs have none; walking still adds some.
constexpr float RestingJitterAmount = 0.005f;

// Recoil left when a bipod rests on the ground or on cover.
constexpr float BipodRecoil = 1.0f / 6;

// Infantry machine gun cone: dispersion is the largest per-axis deviation
// (rad), with shots bunched towards the middle. 0.00125 gives groups of about
// 5 MOA, typical for a GPMG on its bipod; the config's 0.0007 shoots about
// 2.5 MOA, like a rifle.
constexpr float MachineGunDispersion = 0.00125f;

// Pistol-calibre muzzle velocity: primary weapons below this are SMGs.
constexpr float SmgMaxInitSpeed = 500;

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
        bool light = traits.magazineSlots > 0 && traits.magazineSlots <= LightLauncherMaxSlots;
        return light ? HandlingClass::LightLauncher : HandlingClass::Launcher;
    }
    if (traits.handGun)
    {
        return HandlingClass::Light;
    }
    if (traits.magazineAmmo >= MachineGunMinAmmo)
    {
        return HandlingClass::MachineGun;
    }
    if (traits.initSpeed > 0 && traits.initSpeed < SmgMaxInitSpeed)
    {
        return HandlingClass::Light; // SMG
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
        // Matching the aim's speed only while still catching up: once the gun
        // is on the aim, a stale aim speed (the mouse just stopped) would carry
        // it past and make it wobble before settling.
        float lead = targetSpeed * std::min(1.0f, absError / SettleRange);
        float wanted = lead + std::copysign(closing, error);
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
    const ClassTuning& tuning = Get(handling);
    // even a short sprint leaves you noticeably out of breath
    float breathless = std::sqrt(std::clamp(winded, 0.0f, 1.0f));
    float amplitude =
        BreathAmplitude * (tuning.breathRested + (tuning.breathWinded - tuning.breathRested) * breathless);
    switch (stance)
    {
        case Stance::Standing:
            break;
        case Stance::Kneeling:
            amplitude *= KneelingBreath;
            break;
        case Stance::Prone:
            amplitude *= ProneBreath;
            break;
    }
    float angle = 2 * Pi * phase;
    // A slow figure of eight: up and down with each breath, side to side twice.
    return {amplitude * std::sin(angle), amplitude * BreathTurnRatio * std::sin(2 * angle)};
}

float RestingJitter(HandlingClass handling)
{
    return handling == HandlingClass::Light ? 0.0f : RestingJitterAmount;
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
    winded = std::clamp(winded, 0.0f, 1.0f);
    // The breathing sound's own tempo (same playback rate as Man::SimulateSound).
    float soundPeriod = soundLength / (soundFreq * (winded + 1) * 0.5f);
    // Calm and slow at rest, panting in time with the sound when winded.
    return RestedBreathPeriod + (soundPeriod - RestedBreathPeriod) * std::sqrt(winded);
}

float UpdateWinded(float winded, float tired, float recovery, float deltaT)
{
    if (tired >= winded)
    {
        return tired;
    }
    return std::max(tired, winded - recovery * WindedRecoveryScale * deltaT);
}

float MinDispersion(HandlingClass handling)
{
    return handling == HandlingClass::MachineGun ? MachineGunDispersion : 0.0f;
}

float RecoilFactor(bool bipod, Stance stance, bool cover)
{
    return bipod && Rested(stance, cover) == Stance::Prone ? BipodRecoil : 1.0f;
}
} // namespace Poseidon::WeaponHandling
