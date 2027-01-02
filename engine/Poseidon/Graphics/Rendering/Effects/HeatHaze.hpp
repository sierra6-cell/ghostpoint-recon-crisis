#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// Heat haze (the owner 12-18): the air over fires, blasts and hot gun barrels
// shimmering, the view behind it bent. The game says where the heat is each
// frame; the renderer bends the finished picture over each place, before the
// cockpit pass (EngineGL33::DrawHeatHaze).
//  - flames (fire cloudlets, as they are drawn): AddFlame, for this draw only
//  - hot barrels (World, once a frame): AddFrame, for the whole frame (the
//    scope's own picture of the world too)
//  - blasts: AddBlast, for a second or two after, fading; a rocket's or an
//    ATGM's motor and the trail of hot gas behind it likewise, short-lived
// GHOSTPOINT_NO_HEAT_HAZE turns it off.

namespace Poseidon::HeatHaze
{
struct Source
{
    float pos[3] = {0, 0, 0}; // world (m)
    float radius = 0;         // how wide the hot air is (m)
    float strength = 0;       // 0..1
    float rise = 1;           // how far up it reaches, in radii above the source
    float seed = 0;           // (so neighbours don't shimmer in step)
    float blur = 0;           // the view through it softened too 0..1 (a rocket's exhaust)
    float shock = -1;         // a blast's shockwave: how far through its run 0..1 (-1: hot air)
};

// A big blast's shockwave (the owner 12-19): its sphere's radius `age` 0..1 of the
// way through its run, out to `maxRadius`: fast at first, slowing.
inline float ShockRadius(float maxRadius, float age)
{
    age = std::clamp(age, 0.0f, 1.0f);
    return maxRadius * (1.0f - std::pow(1.0f - age, 2.2f));
}

// Merges sources close together (within half the larger's radius: a fire's
// many flames one wide column), then keeps the `max` that matter most from
// `cam` (strong, big, near), most first. Pure: unit-tested.
constexpr float kShockRange = 2500.0f;
inline std::vector<Source> Select(std::vector<Source> in, const float cam[3], int max, float maxRange = 400.0f)
{
    std::vector<Source> merged;
    merged.reserve(in.size());
    for (const Source& s : in)
    {
        if (s.radius <= 0 || s.strength <= 0.005f)
        {
            continue;
        }
        const float dx = s.pos[0] - cam[0], dy = s.pos[1] - cam[1], dz = s.pos[2] - cam[2];
        // (a shockwave seen from much farther: artillery bursts are rarely
        // within the hot air's range, the owner 12-19)
        const float range = s.shock >= 0 ? std::max(maxRange, kShockRange) : maxRange;
        if (dx * dx + dy * dy + dz * dz > range * range)
        {
            continue;
        }
        bool joined = false;
        for (Source& m : merged)
        {
            if (s.shock >= 0 || m.shock >= 0)
            {
                continue; // (a shockwave is its own sphere)
            }
            const float ex = s.pos[0] - m.pos[0], ey = s.pos[1] - m.pos[1], ez = s.pos[2] - m.pos[2];
            const float reach = 0.5f * std::max(s.radius, m.radius);
            if (ex * ex + ey * ey + ez * ez > reach * reach)
            {
                continue;
            }
            // (the bigger one's place, a little wider, the stronger's heat)
            const float w = s.radius * s.strength / std::max(m.radius * m.strength + s.radius * s.strength, 1e-6f);
            for (int a = 0; a < 3; a++)
            {
                m.pos[a] += (s.pos[a] - m.pos[a]) * w;
            }
            m.radius = std::max(m.radius, s.radius) + 0.15f * std::min(m.radius, s.radius);
            m.strength = std::min(1.0f, std::max(m.strength, s.strength) + 0.1f * std::min(m.strength, s.strength));
            m.rise = std::max(m.rise, s.rise);
            m.blur = std::max(m.blur, s.blur);
            joined = true;
            break;
        }
        if (!joined)
        {
            merged.push_back(s);
        }
    }
    auto weight = [&](const Source& s)
    {
        const float dx = s.pos[0] - cam[0], dy = s.pos[1] - cam[1], dz = s.pos[2] - cam[2];
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        // (how big it looks, times how hot)
        // (a shockwave first: one, big and brief, never crowded out)
        return s.strength * s.radius / std::max(d, 0.5f) + (s.shock >= 0 ? 1000.0f : 0.0f);
    };
    std::stable_sort(merged.begin(), merged.end(), [&](const Source& a, const Source& b) { return weight(a) > weight(b); });
    if (static_cast<int>(merged.size()) > max)
    {
        merged.resize(static_cast<size_t>(std::max(max, 0)));
    }
    return merged;
}

// How much the air over a stretch of barrel shimmers: `shimmer` 0..1 the
// barrel's (EntityAI::BarrelShimmerOf: its temperature); under a heat shield
// the hot air is held off the sight line (the owner 12-18). The muzzle end, in
// front of the shield, is never covered.
inline float BarrelShimmer(float shimmer, bool shielded, bool muzzleEnd)
{
    return std::clamp(shimmer, 0.0f, 1.0f) * (shielded && !muzzleEnd ? 0.3f : 1.0f);
}

// How much the air over a barrel softens the view through it too, `nearness` 0..1 its rounds
// are to cooking off (EntityAI::CookOffNearness): a little, under a fire's 0.45.
constexpr float kCookOffBlur = 0.4f;
inline float CookOffBlur(float nearness)
{
    return kCookOffBlur * std::clamp(nearness, 0.0f, 1.0f);
}

// the registry the game fills and the renderer takes from (HeatHaze.cpp)
void AddFlame(const float pos[3], float radius, float strength);
// (`blur` softens the view through it: a gun near to cooking its rounds off, CookOff)
void AddFrame(const float pos[3], float radius, float strength, float rise, float blur = 0);
// (a blast's, or a rocket motor's exhaust behind it: `blur` softens the view
// through it, `rise` how far up it reaches)
void AddBlast(const float pos[3], float radius, float strength, float seconds, float now, float blur = 0,
              float rise = 1.5f);
// a big blast's shockwave: a sphere swelling out to `maxRadius` over
// `seconds`, a faint whitish halo at its front, the view bent a little there
// and softened inside it
void AddShock(const float pos[3], float maxRadius, float seconds, float now, float strength = 1);
// a new frame: the last frame's barrels dropped, spent blasts too
void BeginFrame(float now);
// what to draw now (Select), the flames given since the last call dropped
std::vector<Source> Take(const float cam[3], float now, int max);
bool Enabled();
} // namespace Poseidon::HeatHaze
