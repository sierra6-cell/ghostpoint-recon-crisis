#pragma once

// A soldier hurt in the leg: he limps on (Ghost Recon's wounded walks, the gr
// mod's GRLimp<move> states) instead of having to crawl, and only both legs
// badly hurt put him down. The legs are one hit zone; which of them was hit is
// kept here.

#include <algorithm>
#include <cstring>
#include <string>

namespace Poseidon::LegWounds
{
// How hurt the legs are (their hit zone, 0..1) for him to limp.
constexpr float LimpFrom = 0.5f;
// How hurt a leg is when it no longer carries him (the stock game's crawling).
constexpr float Broken = 0.9f;

struct Legs
{
    float side[2] = {0, 0}; // left, right
    float pending = 0;      // a hit whose side is not known yet

    // Before a hit: `legs` is the hit zone as it is. Less than a leg's own means
    // he was patched up since: start again.
    void Before(float legs)
    {
        pending = 0;
        if (legs + 0.01f < std::min(1.0f, std::max(side[0], side[1])))
        {
            side[0] = side[1] = 0;
        }
    }
    void Hit(bool right, float damage) { side[right] = std::min(1.0f, side[right] + damage); }
    void HitBoth(float damage)
    {
        Hit(false, damage);
        Hit(true, damage);
    }
    void Settle(bool right)
    {
        Hit(right, pending);
        pending = 0;
    }
    bool BothBroken() const { return side[0] >= Broken && side[1] >= Broken; }
};

// Whether the legs still carry him, limping or not: `limps`, his moves have limps.
inline bool CanStand(float legs, const Legs& each, bool limps)
{
    return legs < Broken || (limps && !each.BothBroken());
}

// The limp for a move on foot ("CombatRunF" -> "GRLimpCombatRunF", a sprint as
// the run); empty for any other move (standing, lying, a limp already).
inline std::string LimpOf(const char* move)
{
    for (const char* stance : {"Combat", "Crouch", "HandGunStand", "HandGunCrouch", "WeaponStand", "Stand", "Civil"})
    {
        const size_t n = std::strlen(stance);
        if (std::strncmp(move, stance, n) != 0)
        {
            continue;
        }
        for (const char* gait : {"Walk", "Run", "Sprint"})
        {
            const size_t g = std::strlen(gait);
            if (std::strncmp(move + n, gait, g) != 0)
            {
                continue;
            }
            const std::string dir = move + n + g;
            for (const char* d : {"F", "LF", "RF", "L", "R", "LB", "RB", "B"})
            {
                if (dir == d)
                {
                    return std::string("GRLimp") + stance + (gait[0] == 'S' ? "Run" : gait) + dir;
                }
            }
        }
    }
    return std::string();
}
} // namespace Poseidon::LegWounds
