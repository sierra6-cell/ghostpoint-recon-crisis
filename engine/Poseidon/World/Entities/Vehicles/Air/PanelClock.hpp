#pragma once

// The clock on a cockpit's panel: how far round its hands are, clockwise from twelve.

#include <array>
#include <cmath>

namespace Poseidon
{
// The hour's, the minute's and the second's (which goes a second at a time), radians,
// at that part of the day (0 to 1, midnight to midnight)
inline std::array<float, 3> PanelClockHands(float timeOfDay)
{
    constexpr double Turn = 6.283185307179586;
    const double second = std::floor((timeOfDay - std::floor(timeOfDay)) * 86400.0 + 0.01);
    const auto round = [&](double period) { return static_cast<float>(std::fmod(second, period) / period * Turn); };
    return {round(43200), round(3600), round(60)};
}
} // namespace Poseidon
