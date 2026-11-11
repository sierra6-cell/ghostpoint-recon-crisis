#include <Poseidon/AI/UnderFireModel.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::UnderFire
{
namespace
{
float Lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

float Clamp01(float v)
{
    return std::clamp(v, 0.0f, 1.0f);
}
} // namespace

float Suppression(const Stress& s, float now)
{
    const float dt = now - s.time;
    if (dt <= 0)
    {
        return s.level;
    }
    return s.level * std::exp2(-dt / StressHalfLife);
}

float NearMissAmount(float passDistance, float courage)
{
    if (passDistance >= NearMissRadius)
    {
        return 0;
    }
    const float closeness = 1 - std::max(passDistance, 0.0f) / NearMissRadius; // 1 right past the head
    // the brave feel it a little less (down to 70%)
    return NearMissStress * closeness * closeness * Lerp(1.0f, 0.7f, Clamp01(courage));
}

void AddStress(Stress& s, float amount, float now, bool nearMiss)
{
    s.level = std::min(1.0f, Suppression(s, now) + std::max(amount, 0.0f));
    s.time = now;
    if (nearMiss)
    {
        s.lastNearMiss = now;
    }
}

float CaliberScale(float hit)
{
    return std::clamp(std::sqrt(std::max(hit, 0.0f) / 9.0f), 0.7f, 2.2f);
}

float FlinchStrength(float passDistance, float caliber)
{
    if (passDistance >= FlinchRadius)
    {
        return 0;
    }
    const float closeness = 1 - std::max(passDistance, 0.0f) / FlinchRadius;
    return closeness * caliber;
}

float AttentionFactor(float attention, float cosToFire)
{
    attention = Clamp01(attention);
    return cosToFire >= AttentionCone ? 1.0f + AttentionToward * attention : 1.0f - AttentionAway * attention;
}

float AimSpread(float suppression, float ability)
{
    return 1.0f + SuppressedSpread * Clamp01(suppression) * (1.0f - 0.5f * Clamp01(ability));
}

Vec EstimateOrigin(Vec pass, Vec flight, float range, float skill, float r1, float r2, float r3)
{
    skill = Clamp01(skill);
    const float len = std::sqrt(flight.x * flight.x + flight.y * flight.y + flight.z * flight.z);
    if (len < 1e-6f)
    {
        return pass;
    }
    // back towards the gun, flat (the caller puts it on the ground)
    float bx = -flight.x / len, bz = -flight.z / len;
    const float flat = std::sqrt(bx * bx + bz * bz);
    if (flat < 1e-6f)
    {
        return pass; // fired straight down or up: no direction to speak of
    }
    bx /= flat;
    bz /= flat;

    const float rangeError = Lerp(0.5f, 0.15f, skill);
    const float distance = std::max(range * (1 + rangeError * (2 * r1 - 1)), 1.0f);

    const float sideError = Lerp(10.0f, 3.0f, skill) * 3.14159265f / 180.0f;
    const float angle = sideError * (2 * r2 - 1);
    const float c = std::cos(angle), s = std::sin(angle);
    const float dx = bx * c - bz * s;
    const float dz = bx * s + bz * c;

    Vec out;
    out.x = pass.x + dx * distance;
    out.z = pass.z + dz * distance;
    // a little height error; the caller settles it on the ground anyway
    out.y = pass.y + (2 * r3 - 1) * 0.5f;
    return out;
}

float ReturnFireTolerance(float range)
{
    return std::clamp(range * 0.2f, 15.0f, 60.0f);
}

Stance DownStance(Cover c)
{
    switch (c)
    {
        case Cover::Kneel:
            return Stance::Kneel;
        case Cover::Prone:
        case Cover::None:
            return Stance::Prone;
    }
    return Stance::Prone;
}

Stance UpStance(Cover c)
{
    switch (c)
    {
        case Cover::Kneel:
            return Stance::Up; // over the wall
        case Cover::Prone:
            return Stance::Kneel; // over the bank
        case Cover::None:
            return Stance::Prone; // in the open: fire lying down
    }
    return Stance::Prone;
}

float CoverScore(Cover c, float distance, float closer)
{
    if (c == Cover::None || closer > 8.0f || distance > CoverSearchRadius)
    {
        return -1;
    }
    float score = distance + std::max(closer, 0.0f) * 2;
    if (c == Cover::Prone)
    {
        score += 6; // a wall beats a fold in the ground
    }
    return score;
}

float DownTime(float suppression, float r)
{
    return 1.5f + 4.0f * Clamp01(suppression) + 1.5f * r;
}

float UpTime(float suppression, float r)
{
    return (3.0f + 3.0f * r) * (1 - 0.5f * Clamp01(suppression));
}

Phase NextPhase(const Reaction& r, float suppression, float sinceNearMiss, float now, bool arrived, bool hasCover)
{
    const bool quiet = sinceNearMiss > CalmAfter && suppression < 0.05f;
    switch (r.phase)
    {
        case Phase::Calm:
            if (suppression >= ReactAt)
            {
                return hasCover ? Phase::ToCover : Phase::Down;
            }
            return Phase::Calm;
        case Phase::ToCover:
            if (arrived || now >= r.phaseUntil)
            {
                return Phase::Down;
            }
            return Phase::ToCover;
        case Phase::Down:
            if (quiet)
            {
                return Phase::Calm;
            }
            return now >= r.phaseUntil ? Phase::Up : Phase::Down;
        case Phase::Up:
            if (quiet)
            {
                return Phase::Calm;
            }
            // rounds snapping close while pinned: duck at once
            if (suppression >= PinnedSuppression && sinceNearMiss < 0.5f)
            {
                return Phase::Down;
            }
            return now >= r.phaseUntil ? Phase::Down : Phase::Up;
    }
    return Phase::Calm;
}

bool ShouldRetreat(const GroupPicture& g)
{
    // nothing it can fight: off, whatever else
    if (g.men >= 1 && (g.helplessVsAir || g.helplessVsArmour))
    {
        return true;
    }
    if (g.men < 2 || !g.hasThreat)
    {
        return false;
    }
    // overwhelmed: twice its number against it, or losing men twice as fast
    // as it kills
    if (g.enemies > 0 && (g.enemies >= 2 * g.men || (g.lost >= 2 && g.lost > 2 * g.enemyLost)))
    {
        return true;
    }
    // twice or more the men of those firing on it: it fights (however heavy
    // one man's fire, it does not drive off a squad)
    if (g.shooters > 0 && g.men >= 2 * g.shooters && g.enemies < g.men)
    {
        return false;
    }
    return g.wouldFlee || (g.pinned * 2 >= g.men && g.lost >= 1);
}
int SmokeThrowerCount(int men)
{
    return men <= 0 ? 0 : (men + 1) / 2;
}

RetreatMode ChooseRetreat(const GroupPicture& g, float threatDistance)
{
    const int formed = g.men + g.lost;
    const bool badlyHurt = g.lost * 2 >= formed;
    if ((g.pinned * 3 >= g.men * 2 && badlyHurt) || (g.wouldFlee && g.lost >= 1 && g.pinned * 2 >= g.men))
    {
        return RetreatMode::Panic;
    }
    if (g.men <= PeelMaxMen && threatDistance <= PeelMaxRange)
    {
        return RetreatMode::Peel;
    }
    return RetreatMode::Bound;
}
} // namespace Poseidon::UnderFire
