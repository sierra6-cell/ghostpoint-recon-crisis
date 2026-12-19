#pragma once

#include <algorithm>

// Dry weather with some wind: its gusts (AirMoves) lift dust off bare ground, or the
// loose snow where it lies, in a low veil that drifts some way downwind and thins out.
namespace Poseidon::WindDust
{
constexpr float From = 3.0f, Full = 8.5f; // m/s, in a gust: the first is lifted; as much as ever
constexpr float DryAfter = 900.0f;         // s after the rain before the ground gives any

// How much a wind of `speed` m/s lifts, 0 to 1: `rain` falling now (0 to 1), `sinceRain`
// seconds after the last, `snow` lying (0 to 1; loose while it is cold), `wet` the ground
// from the thaw (0 to 1).
inline float Lifted(float speed, float rain, float sinceRain, float snow, float wet)
{
    if (rain > 0.02f)
    {
        return 0;
    }
    const float dry = snow > 0.3f ? 1.0f : std::clamp(sinceRain / DryAfter, 0.0f, 1.0f);
    return std::clamp((speed - From) / (Full - From), 0.0f, 1.0f) * dry * (1 - std::clamp(wet * 2, 0.0f, 1.0f));
}

// Once a frame: round the camera.
void Simulate(float deltaT);
} // namespace Poseidon::WindDust
