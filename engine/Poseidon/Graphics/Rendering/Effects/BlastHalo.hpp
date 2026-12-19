#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// A big blast's pressure wave (a heavy shell, a vehicle blowing up): a soft whitish
// halo spreading out from it, gone in under a second. Where the blasts are and how
// far each has spread; EngineGL33_BlastHalo.cpp draws them.
namespace Poseidon::BlastHalo
{
struct Halo
{
    float pos[3] = {0, 0, 0};
    float radius = 0;  // at the end of its run (m)
    float seconds = 1; // how long that takes
    float start = 0;   // world time
};

// What is drawn of one now.
struct Spot
{
    float pos[3] = {0, 0, 0};
    float radius = 0; // now
    float alpha = 0;  // its ring's
    float width = 0;  // the ring's, of its radius
};

constexpr int Most = 12;            // at once, a barrage's oldest dropped
constexpr float DayAlpha = 0.16f;   // its ring by day, as it starts
constexpr float NightAlpha = 0.04f; // by night nothing lights it but the flash
constexpr float FarthestSeen = 1500.0f;

// Its radius `age` 0..1 through its run: fast at first, slowing.
inline float Radius(float most, float age)
{
    const float left = 1 - std::clamp(age, 0.0f, 1.0f);
    return most * (1 - left * left);
}

// What shows of it as it spreads and thins: none at the end.
inline float Fade(float age)
{
    const float left = 1 - std::clamp(age, 0.0f, 1.0f);
    return left * std::sqrt(left);
}

// Less as the eye nears it, none inside: it passes over him, no disc before his face.
inline float Outside(float distance, float radius)
{
    if (radius <= 0)
    {
        return 0;
    }
    return std::clamp((distance / radius - 1.1f) / 0.5f, 0.0f, 1.0f);
}

// What there is to draw of `halos` at `now` from `eye`, the finished ones (and any
// from later on: an earlier save loaded) taken off the list. `night` 0..1.
std::vector<Spot> Draw(std::vector<Halo>& halos, const float eye[3], float now, float night);

// A blast at `pos`, its halo out to `radius` in `seconds`.
void Add(const float pos[3], float radius, float seconds, float now);
// The game's own list drawn (`Draw`).
std::vector<Spot> Take(const float eye[3], float now, float night);
// GHOSTPOINT_NO_BLAST_HALO set: none.
bool Enabled();
} // namespace Poseidon::BlastHalo
