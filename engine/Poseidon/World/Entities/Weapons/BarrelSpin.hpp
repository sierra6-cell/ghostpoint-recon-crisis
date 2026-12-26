#pragma once

// A minigun's barrels: turning as it fires, slowing to a stop once it no longer does.

#include <algorithm>

namespace Poseidon
{
struct BarrelSpin
{
    // (six barrels, 60 degrees apart: no more than MostStep between two pictures, or
    // they would seem to stand still or turn backwards)
    static constexpr float Full = 26.4f;                    // radians a second
    static constexpr float SpinUp = 0.12f, SlowDown = 0.8f; // seconds
    static constexpr float Hold = 0.1f;                     // seconds after a round, until the next one is due
    static constexpr float MostStep = 0.436f, Turn = 6.2831853f;

    float angle = 0, speed = 0, driven = 0;

    void Fire() { driven = Hold; }
    bool Turning() const { return speed > 0 || driven > 0; }
    void Simulate(float deltaT)
    {
        const float on = std::min(driven, deltaT);
        driven -= on;
        speed = std::min(speed + Full / SpinUp * on, Full);
        speed = std::max(speed - Full / SlowDown * (deltaT - on), 0.0f);
        angle += std::min(speed * deltaT, MostStep);
        if (angle > Turn)
        {
            angle -= Turn;
        }
    }
};
} // namespace Poseidon
