#pragma once

#include <algorithm>
#include <cmath>

// A gun barrel's temperature (the owner 12-19, for the heat haze over it): each
// round warms it by its calibre and how heavy the barrel is; it cools toward
// the air's temperature, faster in rain or snow. Each weapon its own: the one
// that fired stays hot when he changes to his pistol. Pure: unit-tested.
namespace Poseidon::BarrelTemperature
{
enum class Barrel
{
    Rifle,       // a rifle's or SMG's light barrel: warms quickly
    MachineGun,  // a belt or drum gun's heavy one (or a vehicle's machine gun)
    AutoCannon,  // 20-40 mm
    TankGun,     // a main gun
    Launcher     // a soldier's rocket launcher's tube: the motor's gas through it, hot for a few seconds
};

// how much warmer one round leaves it (C); `hit` the round's (its calibre and
// charge, roughly)
inline float PerRound(float hit, Barrel barrel)
{
    hit = std::max(hit, 0.0f);
    switch (barrel)
    {
        case Barrel::Rifle:
            return std::min(0.45f * hit, 6.0f); // (5.56 mm about 3.5, 7.62 about 5)
        case Barrel::MachineGun:
            return std::min(0.15f * hit, 4.0f); // (7.62 mm about 1.6, 12.7 mm about 3)
        case Barrel::AutoCannon:
            return std::clamp(0.08f * hit, 2.0f, 8.0f);
        case Barrel::TankGun:
            return std::clamp(0.05f * hit, 10.0f, 30.0f);
        case Barrel::Launcher:
            return 260.0f; // (one round: shimmering in full, the owner 12-19)
    }
    return 0;
}

// how slowly it cools (s: the time it takes to lose about two thirds of its
// heat over the air's); wet weather quicker
inline float CoolingTime(Barrel barrel, float precipitation)
{
    // (a launcher's thin tube: the hot gas gone in a few seconds)
    float tau = barrel == Barrel::Launcher ? 4.0f
                : barrel == Barrel::Rifle  ? 300.0f
                : barrel == Barrel::TankGun ? 900.0f
                                            : 480.0f;
    return tau / (1.0f + 0.8f * std::clamp(precipitation, 0.0f, 1.0f));
}

// its temperature `dt` seconds after it was `temp` (C), the air at `air`
inline float Cooled(float temp, float air, float dt, float tau)
{
    if (dt <= 0 || tau <= 0)
    {
        return temp;
    }
    return air + (temp - air) * std::exp(-dt / tau);
}

// a barrel never gets hotter than this (it would be glowing, and failing)
inline float Hottest()
{
    return 700.0f;
}

// how much the air over it shimmers 0..1: from about 60 C over the air's,
// full by 250 C over
inline float Shimmer(float temp, float air)
{
    return std::clamp((temp - air - 60.0f) / 190.0f, 0.0f, 1.0f);
}
} // namespace Poseidon::BarrelTemperature
