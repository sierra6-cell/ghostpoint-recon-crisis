#pragma once

// How a weapon wears in use, and how likely it is then to stop on a shot. Each weapon has the
// rounds it fires on average between stoppages when clean and cool (WeaponType::_stoppageRounds,
// from its real record or reputation). In use that number shrinks:
// - fouling: every round leaves some (FoulPerRound), more in a hot gun, so that sustained
//   fire fouls it sooner than short bursts; twice as likely to stop after FoulRounds of it;
// - heat: each round warms it (HeatPerRound), and it cools in minutes (Cooled); up to
//   1 + HeatRise times as likely when hot through (1, the most this counts: its chamber goes
//   on past that, to where its rounds cook off: CookOff.hpp);
// - rate: shots closer together than RapidGap (fired automatic) are RapidRise times as
//   likely to stop;
// - a suppressor (SuppressorWear): its gas blown back into the action;
// - the campaign: supplies cut off from the mission's area and its men's morale
//   (Campaign::StoppageFactor).
// Each weapon has its own (EntityAI::WearOf).

#include <algorithm>
#include <cmath>

namespace Poseidon::StoppageChance
{
constexpr float FoulRounds = 600;
constexpr float HeatRise = 3;
constexpr float RapidGap = 0.2f, RapidRise = 1.5f;
constexpr float HotFoul = 0.5f;      // a hot gun's rounds foul it this much more
constexpr float CoolingTime = 60.0f; // s to lose about two thirds of its heat

// What each round adds to a weapon's heat; `hit` the round's, `rate` how quickly the weapon
// heats against the others (WeaponType::_heatRate), `gas` as below (0: not gas-regulated).
constexpr float HeatPerHit = 0.0012f, GasHeat = 0.5f;
inline float HeatPerRound(float hit, float rate, float gas = 0)
{
    return std::min(0.7f, std::max(hit, 0.0f) * HeatPerHit * rate) * (1 + GasHeat * std::max(gas - 1, 0.0f));
}
inline float Cooled(float heat, float seconds)
{
    return seconds > 0 ? heat * std::exp(-seconds / CoolingTime) : heat;
}
// How hot it is, 0..1, where stoppages and fouling are concerned.
inline float Hot(float heat)
{
    const float h = std::clamp(heat, 0.0f, 1.0f);
    return h * h;
}
// ... and to its fouling, in rounds (`rate`: WeaponType::_foulRate).
inline float FoulPerRound(float heat, float rate)
{
    return rate * (1 + HotFoul * Hot(heat));
}

// A suppressor holds the gas back and blows some of it, and its dirt, into the action: a full
// charge's a lot; a subsonic load's hardly any, though the suppressor still warms.
struct Suppressor
{
    float heat, foul;
};
constexpr float Subsonic = 340; // m/s
constexpr Suppressor FullCharge{1.75f, 2.5f}, SubsonicLoad{1.2f, 1.0f};
inline Suppressor SuppressorWear(bool suppressed, float initSpeed)
{
    return !suppressed ? Suppressor{1, 1} : initSpeed < Subsonic ? SubsonicLoad : FullCharge;
}

// A gas-regulated gun's (the M249's and the Minimi's: WeaponModeType::_gasEnergy, its
// setting's gas against the normal setting's, 1): its heat slows the action, to about 0.53
// of its rate when hot through (the owner 12-28: as it was), and the campaign's factor
// (HeatSlowed); so does its fouling, hardly in its first 200-round box, more from its
// second, down to half by GasFoulRounds (FoulSlowed), and an action slowed by dirt is the
// one that stops. The adverse setting's gas powers through the dirt for nearly twice the
// rounds; on a clean gun it batters it, more likely to stop than on the normal one.
constexpr float GasFoulRounds = 1400, SlowPower = 0.35f;
inline float FoulSlowed(float fouling, float gas)
{
    const float drag = std::max(fouling, 0.0f) / GasFoulRounds / std::max(gas, 0.1f);
    return 1 / (1 + drag * drag);
}
inline float HeatSlowed(float heat, float campaign = 1)
{
    return std::pow(std::max(RapidRise * (1 + HeatRise * Hot(heat)) * campaign, 1.0f), -SlowPower);
}
inline float GasFactor(float fouling, float gas)
{
    const float drive = gas * FoulSlowed(fouling, gas);
    return drive <= 1 ? 1 / (drive * drive * drive) : drive * drive;
}

// The heat and rate factors together.
inline float InUse(float heat, float gap)
{
    return (1 + HeatRise * Hot(heat)) * (gap < RapidGap ? RapidRise : 1.0f);
}
// The fouling, heat and rate factors together.
inline float Wear(float fouling, float heat, float gap)
{
    return (1 + std::max(0.0f, fouling) / FoulRounds) * InUse(heat, gap);
}

// The chance (0..1) that one shot of `burst` rounds stops a weapon whose rounds
// between stoppages are `rounds`; `campaign` the campaign's factor (1 outside it).
inline float Chance(float rounds, int burst, float factor, float campaign)
{
    if (rounds <= 0)
    {
        return 0;
    }
    return std::clamp(std::max(1, burst) / rounds * factor * std::max(campaign, 0.0f), 0.0f, 0.5f);
}
inline float PerShot(float rounds, int burst, float fouling, float heat, float gap, float campaign)
{
    return Chance(rounds, burst, Wear(fouling, heat, gap), campaign);
}
// A gas-regulated gun's chance.
inline float PerShotGas(float rounds, int burst, float fouling, float heat, float gap, float campaign, float gas)
{
    return Chance(rounds, burst, GasFactor(fouling, gas) * InUse(heat, gap), campaign);
}
} // namespace Poseidon::StoppageChance
