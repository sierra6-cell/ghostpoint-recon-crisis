#pragma once

#include <algorithm>

// How hard it rains or snows under a given sky. The rain's strength wanders, a
// spell at a time: a shower, steady rain or a downpour, up to what the clouds
// allow. (Before, it took small steps from where it was, from none: it was heavy
// about never, even under a black sky.)
namespace Poseidon
{
namespace Precipitation
{
constexpr float FromOvercast = 0.62f, FullOvercast = 0.90f;

// the most it can rain under these clouds, 0..1 (0: none)
inline float Most(float overcast)
{
    return std::clamp((overcast - FromOvercast) / (FullOvercast - FromOvercast), 0.0f, 1.0f);
}

// the next spell's strength: three in ten a shower, three steady, four heavy;
// `pick` and `within` random, 0..1
inline float Spell(float limit, float pick, float within)
{
    const float share = pick < 0.3f   ? 0.12f + 0.28f * within
                        : pick < 0.6f ? 0.40f + 0.30f * within
                                      : 0.75f + 0.25f * within;
    return limit * share;
}

// how fast it turns to it, a second (the whole way in 1.5 to 5.5 minutes)
inline float SpellSpeed(float random)
{
    return (0.3f + 0.8f * random) * 0.01f;
}

// the clouds thinning take the rain down with them, this much a second
constexpr float Clearing = 0.004f;

// how thick a downpour is drawn: 0 up to moderate rain, 1 at the heaviest
inline float Downpour(float density)
{
    return std::clamp((density - 0.4f) / 0.5f, 0.0f, 1.0f);
}

// how much thunder the rain itself brings, 0..1 (a downpour some, though the
// sky is not the blackest)
inline float Thunder(float density)
{
    return 0.3f * std::clamp((density - 0.65f) / 0.35f, 0.0f, 1.0f);
}
} // namespace Precipitation
} // namespace Poseidon
