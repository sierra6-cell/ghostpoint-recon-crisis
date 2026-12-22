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

namespace Poseidon::StoppageChance
{
constexpr float FoulRounds = 600;
constexpr float HeatRise = 3;
constexpr float RapidGap = 0.2f, RapidRise = 1.5f;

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
} // namespace Poseidon::StoppageChance
