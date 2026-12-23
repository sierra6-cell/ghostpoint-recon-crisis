#pragma once

// How likely a weapon is to stop on a shot. Each weapon has the rounds it fires on
// average between stoppages when clean and cool (WeaponType::_stoppageRounds, from its
// real record or reputation). In use that number shrinks:
// - fouling: the rounds through his weapons this mission, twice as likely after
//   FoulRounds of them;
// - heat: the barrel's (EntityAI::BarrelHeat, 0..1), up to 1 + HeatRise times as likely
//   when hot through;
// - rate: shots closer together than RapidGap (fired automatic) are RapidRise times as
//   likely to stop;
// - the campaign: supplies cut off from the mission's area and its men's morale
//   (Campaign::StoppageFactor).

#include <algorithm>
#include <cmath>

namespace Poseidon::StoppageChance
{
constexpr float FoulRounds = 600;
constexpr float HeatRise = 3;
constexpr float RapidGap = 0.2f, RapidRise = 1.5f;

// A gas-regulated gun's (the M249's and the Minimi's: WeaponModeType::_gasEnergy, its
// setting's gas against the normal setting's): its wear (Wear's fouling and heat and the
// campaign's factor, not its rate) slows the action, the rate falling as Slowed has it,
// and a slow action is the one that stops: on the normal setting as likely as Wear has
// it. The adverse setting's gas brings a worn gun back up to its rate and stops it less;
// on a clean one it batters it, a little more likely to stop.
constexpr float SlowPower = 0.35f;
inline float Slowed(float wear)
{
    return std::pow(std::max(wear, 1.0f), -SlowPower);
}
inline float GasFactor(float wear, float gas)
{
    if (wear < 1)
    {
        return wear * std::max(gas, 1.0f);
    }
    const float drive = gas * Slowed(wear);
    return drive <= 1 ? std::pow(drive, -1 / SlowPower) : drive;
}

// The fouling, heat and rate factors together.
inline float Wear(int roundsThrough, float heat, float gap)
{
    const float h = std::clamp(heat, 0.0f, 1.0f);
    return (1 + std::max(0, roundsThrough) / FoulRounds) * (1 + HeatRise * h * h) * (gap < RapidGap ? RapidRise : 1.0f);
}

// The chance (0..1) that one shot of `burst` rounds stops a weapon whose rounds
// between stoppages are `rounds`; `campaign` the campaign's factor (1 outside it).
inline float PerShot(float rounds, int burst, int roundsThrough, float heat, float gap, float campaign)
{
    if (rounds <= 0)
    {
        return 0;
    }
    return std::clamp(std::max(1, burst) / rounds * Wear(roundsThrough, heat, gap) * std::max(campaign, 0.0f), 0.0f,
                      0.5f);
}
// A gas-regulated gun's chance: `wear` its fouling, heat and the campaign's (GasFactor).
inline float PerShotGas(float rounds, int burst, float wear, float gap, float gas)
{
    if (rounds <= 0)
    {
        return 0;
    }
    return std::clamp(std::max(1, burst) / rounds * GasFactor(wear, gas) * (gap < RapidGap ? RapidRise : 1.0f), 0.0f,
                      0.5f);
}
} // namespace Poseidon::StoppageChance
