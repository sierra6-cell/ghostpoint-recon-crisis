#pragma once

// How the AI fires a light machine gun with a rifle's magazine (the RPK): short
// bursts, fewer rounds and longer pauses the farther off, the aim brought back
// between them. (The belt guns' are as long as the aim holds.)

#include <algorithm>

namespace Poseidon::BurstFire
{
constexpr int Least = 3, Most = 6;
constexpr float Far = 400;    // metres: beyond it single rounds, as a rifle's
constexpr float Broken = 1;   // seconds without a round: the burst is over

struct State
{
    int left = 0;    // rounds still to come in this burst
    float pause = 0; // seconds after the last round before the next burst
};

// Rounds of a burst at `range` metres; `random` 0..1.
inline int Rounds(float range, float random)
{
    const float most = Most - (Most - Least) * std::clamp(range / Far, 0.0f, 1.0f);
    return std::clamp(Least + static_cast<int>(random * (most - Least + 1)), Least, Most);
}

inline float Pause(float range, float random)
{
    return (0.5f + 0.006f * std::max(range, 0.0f)) * (0.8f + 0.4f * random);
}

// Whether the next round may go, `sinceShot` seconds after the last one (the
// weapon's own rate and his aim are looked at besides).
inline bool Ready(const State& state, float sinceShot)
{
    return state.left > 0 || sinceShot >= state.pause;
}

// A round fired, `sinceShot` seconds after the one before it.
inline void Fired(State& state, float sinceShot, float range, float random, float random2)
{
    if (state.left <= 0 || sinceShot > Broken)
    {
        state.left = Rounds(range, random);
        state.pause = Pause(range, random2);
    }
    state.left--;
}
} // namespace Poseidon::BurstFire
