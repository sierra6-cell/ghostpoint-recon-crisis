#pragma once

#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

// The left hand under a rifle's fore-end (Man::LeftArmPalmRest): where the underside of the
// parts it is fitted with is, under the hand, and how far the hand goes up or down to it. In
// the weapon model's axes: `back` the way back along the bore, up +y, right = back x up.
namespace Poseidon::PalmRest
{
// The palm, from the wrist: along the fingers and out of the palm (the middle of the palm, on
// its skin).
constexpr float PalmAlong = 0.07f, PalmOut = 0.02f;
// The palm that far under the underside: the glove's thickness, its cup on it (12-26: seen in the game,
// 2.2 cm, as it had been, left a gap under every rifle; the G36's deep sides hid it).
constexpr float Gap = 0.012f;
// Under a launcher no further than this below the rifle's own underside: under an M203's tube
// (5.5 cm down), round a deep one (the AG36, 13 cm), not under it.
constexpr float LauncherMost = 0.045f;
// Never more than this up or down.
constexpr float Most = 0.05f;
// What of the model counts under the hand: this far either side of the bore, and the stations
// this far apart.
constexpr float Band = 0.012f, Step = 0.005f;
constexpr float None = std::numeric_limits<float>::infinity();

// The lowest of the polygons (each a ring of points) where the plane across the bore at
// `along` (back from the origin) cuts them, within Band of the bore's line `side` metres to
// the right of the origin; None if nothing is there.
inline float Underside(const std::vector<std::vector<Vector3>>& polygons, const Vector3& back, float side, float along)
{
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    float lowest = None;
    for (const auto& ring : polygons)
    {
        // (where the plane cuts it: a line across a flat one, as far as it is within the band)
        const size_t n = ring.size();
        Vector3 cut[2];
        int cuts = 0;
        for (size_t i = 0; i < n && cuts < 2; i++)
        {
            const Vector3& a = ring[i];
            const Vector3& b = ring[(i + 1) % n];
            const float da = a.DotProduct(back) - along, db = b.DotProduct(back) - along;
            if (da * db > 0 || da == db || (db == 0 && cuts > 0))
            {
                continue;
            }
            cut[cuts++] = a + (b - a) * (da / (da - db));
        }
        if (cuts == 0)
        {
            continue;
        }
        if (cuts == 1)
        {
            cut[1] = cut[0];
        }
        const float sa = cut[0].DotProduct(right) - side, sb = cut[1].DotProduct(right) - side;
        float t0 = 0, t1 = 1;
        if (std::abs(sb - sa) > 1e-6f)
        {
            const float ta = (-Band - sa) / (sb - sa), tb = (Band - sa) / (sb - sa);
            t0 = std::max(0.0f, std::min(ta, tb));
            t1 = std::min(1.0f, std::max(ta, tb));
        }
        else if (std::abs(sa) > Band)
        {
            continue;
        }
        if (t0 > t1)
        {
            continue;
        }
        for (const float t : {t0, t1})
        {
            lowest = std::min(lowest, (cut[0] + (cut[1] - cut[0]) * t).DotProduct(up));
        }
    }
    return lowest;
}

// A profile of it along the bore, from `from` back to `to` every Step.
struct Profile
{
    float from = 0;
    std::vector<float> under; // (None where nothing is)
    float At(float along) const
    {
        if (under.empty())
        {
            return None;
        }
        const int i = static_cast<int>(std::lround((along - from) / Step));
        return i < 0 || i >= static_cast<int>(under.size()) ? None : under[i];
    }
};
inline Profile Make(const std::vector<std::vector<Vector3>>& polygons, const Vector3& back, float side, float from,
                    float to)
{
    Profile p;
    p.from = from;
    for (float along = from; along <= to + 1e-4f; along += Step)
    {
        p.under.push_back(Underside(polygons, back, side, along));
    }
    return p;
}

// A glove modelled open (the US gloves, those with a cuff) has its palm lower than a fist's and
// out to the side of the bore: it goes up and in by this much more (12-26, the C8 seen in the
// game and the gloves posed on it offline).
constexpr float GloveUp = 0.02f, GloveIn = 0.015f;
// And lower, as seen in the game (the owner 12-26): a fist or a bare hand (the Russians' AKs, SVD,
// 9A-91) a little; under a launcher (the M203, the GP-25) a little more; and under the 9x39 rifles'
// fore-end over their suppressor (AS Val, VSS) more again.
constexpr float BareLower = 0.005f, LauncherLower = 0.008f, SilencedLower = 0.012f;
// Further out to the left round the M4's and M16A4's fuller heat shield, whose top the thumb went
// into (the C7s' and C8s' are right as they are).
constexpr float ShieldOut = 0.01f;
inline Vector3 GloveMove(const Vector3& palm, const Vector3& back, float side)
{
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    return up * GloveUp + right * std::clamp(side - palm.DotProduct(right), -GloveIn, GloveIn);
}

// How far up the hand goes (down below 0), its palm `palm` (height) at a place with the rifle's
// own underside `bare` and the one of all it is fitted with `fitted` over it.
inline float Lift(float palm, float bare, float fitted)
{
    if (bare == None && fitted == None)
    {
        return 0;
    }
    const float under = bare == None ? fitted : fitted == None ? bare : std::max(fitted, bare - LauncherMost);
    return std::clamp(under - Gap - palm, -Most, Most);
}
} // namespace Poseidon::PalmRest
