#pragma once

#include <algorithm>

// The lamp in a sight that lights its reticle: on by itself as it gets dark.
namespace Poseidon::ReticleLight
{
// amber-red, as the Soviet sights' lamps
constexpr float Red = 1.0f, Green = 0.36f, Blue = 0.1f;

// How brightly it is lit (0 to 1), by how dark it is (LightSun::NightEffect: 0 by
// day, 1 with the sun down).
inline float Lit(float night)
{
    constexpr float From = 0.15f, To = 0.5f;
    return std::clamp((night - From) / (To - From), 0.0f, 1.0f);
}
} // namespace Poseidon::ReticleLight
