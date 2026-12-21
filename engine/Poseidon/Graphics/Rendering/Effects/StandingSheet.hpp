#pragma once

#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <algorithm>
#include <cmath>

// A sheet of smoke standing in the world on its foot, as a wreck's column: an upright
// strip turned about its own middle line toward the camera, bent by the wind as it goes up,
// each corner of it where it is in the world. As a billboard, one square facing the screen
// with its middle some ten metres up, it swung about its foot as the camera turned or came
// near, and was gone as soon as that middle was behind the camera.

namespace Poseidon
{
struct StandingSheet
{
    Vector3 foot = VZero;  // (of the column, not of this sheet)
    float from = 0;        // m above that: this sheet's own bottom
    float tall = 1, wide = 1;
    Vector3 drift = VZero; // m sideways for each metre up, high up (the wind)
    float reach = 1;       // m: how high that takes to bend it fully
    float alpha = 1;       // x the puff's own
    float phase = 0;       // where its flipbook is, 0..1
    // (one of the puffs the column is built of)
    float turn = 0;        // rad: turned that far from facing the camera, about its middle line
    Vector3 offset = VZero; // m: its middle line off the column's, level
    float column = 0;      // m: the height the whole column is gone at (0: not lit or faded as one)
    float glow = 0;        // 0..1: fire light on its foot at night
    float vFrom = 0, vTo = 1; // the part of its picture it shows, from its top down
    float billow = 0;      // how far its smoke rolls about in it, x its width
    float churn = 0;       // rad: how far round that is
};

namespace Standing
{
constexpr int Across = 6, Up = 14; // the pieces it is drawn in
constexpr int MaxSheets = 8;       // a column's sheets at most
constexpr float CloseFrom = 0.8f, CloseOver = 5.0f; // m: thinning away as the camera comes into it

// where its middle line is `up` m over the foot
inline Vector3 Middle(const StandingSheet& s, float up)
{
    // (its foot on the wreck; leaning more the higher it goes, the wind stronger up there)
    const float h = std::min(std::max(up, 0.0f) / std::max(s.reach, 0.1f), 1.0f);
    const float bend = 0.15f + 0.85f * h * (2 - h);
    return s.foot + VUp * up + s.drift * (up * bend);
}

// How it faces a camera at `eye`: `side` along its width, `back` how far its top lies over
// away from the camera for each metre up (seen from well above it would be edge on).
struct Facing
{
    Vector3 side, back;
};
inline Facing Face(const StandingSheet& s, Vector3Par eye)
{
    const Vector3 middle = Middle(s, s.from + 0.5f * s.tall);
    // (about its middle line at the eye's own height, so it turns smoothly up close)
    const Vector3 at = Middle(s, std::clamp(eye.Y() - s.foot.Y(), s.from, s.from + s.tall));
    Vector3 to(eye.X() - at.X(), 0, eye.Z() - at.Z());
    const float away = to.Size();
    to = away > 0.05f ? to * (1 / away) : Vector3(0, 0, 1);
    if (s.turn != 0)
    {
        const float c = std::cos(s.turn), n = std::sin(s.turn);
        to = Vector3(to.X() * c - to.Z() * n, 0, to.X() * n + to.Z() * c);
    }
    const float flat = Vector3(eye.X() - middle.X(), 0, eye.Z() - middle.Z()).Size();
    const float above = std::atan2(eye.Y() - middle.Y(), std::max(flat, 0.01f));
    const float over = std::clamp(above - 0.6f, 0.0f, 0.9f);
    return {Vector3(-to.Z(), 0, to.X()), to * -std::tan(over)}; // (its width from the left as the camera sees it)
}

// a point of it: u 0..1 across, v 0..1 from its top down, as its picture
inline Vector3 Point(const StandingSheet& s, const Facing& f, float u, float v)
{
    const float up = s.from + s.tall * (1 - v);
    return Middle(s, up) + s.offset + f.back * up + f.side * ((u - 0.5f) * s.wide);
}

// How a column's smoke looks at a point of a sheet (u across, `up` m over the foot), lit by
// the sun: `toSun` level, `day` 1 by day; the sooty dark foot greying higher up, the side
// toward the sun lighter, the far side darker; and at night the fire's glow on its foot.
struct Tone
{
    float shade = 1; // x its colour
    float grey = 0;  // 0..1: toward the grey of smoke higher up
    float glow = 0;  // fire light added
};
inline Tone ToneAt(const StandingSheet& s, const Facing& f, float u, float up, Vector3Par toSun, float day)
{
    Tone t;
    if (s.column <= 0)
    {
        return t;
    }
    const float h = std::clamp(up / s.column, 0.0f, 1.0f);
    t.grey = h * h * (3 - 2 * h);
    // (the sheet's side toward the sun: across it, and how much of the lit side the camera sees)
    const float side = f.side.X() * toSun.X() + f.side.Z() * toSun.Z();
    const Vector3 seen(f.side.Z(), 0, -f.side.X()); // (from the sheet toward the camera)
    const float lit = seen.X() * toSun.X() + seen.Z() * toSun.Z();
    t.shade = 1 + day * (0.45f * side * (u - 0.5f) * 2 + 0.25f * lit - 0.25f * (1 - h));
    t.shade = std::max(t.shade, 0.35f);
    const float foot = std::clamp(1 - up / std::max(0.22f * s.column, 0.5f), 0.0f, 1.0f);
    t.glow = s.glow * (1 - day) * foot * foot;
    return t;
}

// Whether a piece on the screen (y down) goes round clockwise, the side that is drawn: one
// seen from behind (a column bent over the camera) has to be turned round.
template <class Corner, class At>
bool Clockwise(const Corner* corners, int n, At at)
{
    float area = 0;
    for (int i = 0; i < n; i++)
    {
        const Vector3 a = at(corners[i]), b = at(corners[(i + 1) % n]);
        area += a.X() * b.Y() - b.X() * a.Y();
    }
    return area >= 0;
}

// Where in its picture a point of it is taken from (u, v 0..1 as drawn), its smoke rolling:
// every bit of it goes round a small circle, up the middle and down at the sides, the next a
// little later, so its edges curl and turn over; still along the sheet's own edges.
struct Taken
{
    float u, v;
};
inline Taken Rolled(const StandingSheet& s, float u, float v)
{
    Taken t{u, s.vFrom + (s.vTo - s.vFrom) * v};
    if (s.billow <= 0)
    {
        return t;
    }
    const float side = std::sin(6.2831853f * u); // (the two sides the opposite way round)
    const float still = std::min(1.0f, 5 * u) * std::min(1.0f, 5 * (1 - u)) * std::min(1.0f, 5 * v) * std::min(1.0f, 5 * (1 - v));
    const float shape = s.tall / std::max(s.wide, 0.1f);
    const float a = s.churn + 7.0f * v * shape, b = 1.7f * s.churn + 13.0f * v * shape + 5.0f * u;
    const float by = s.billow * still;
    t.u += by * side * (std::cos(a) + 0.45f * std::cos(b));
    t.v += by * (std::sin(a) + 0.45f * std::sin(b)) * (s.vTo - s.vFrom) / std::max(shape, 0.1f);
    t.u = std::clamp(t.u, 0.0f, 1.0f), t.v = std::clamp(t.v, 0.0f, 1.0f);
    return t;
}

// A column's thickness at a point of a sheet `up` m over its foot, `v` down it, `ground` m
// over the ground there: soft at each sheet's own top and foot where the next overlaps it;
// all of them thinning away over the same last stretch; and coming in softly over the ground
// and what lies on it, no hard line where the sheet cuts into them.
constexpr float GroundSoft = 3.2f; // m
inline float ColumnFade(const StandingSheet& s, float v, float up, float ground)
{
    if (s.column <= 0)
    {
        return 1;
    }
    const auto smooth = [](float t) { return t = std::clamp(t, 0.0f, 1.0f), t * t * (3 - 2 * t); };
    if (s.billow <= 0) // (one sheet alone: a jet of fire)
    {
        return std::min(1.0f, 4 * v) * std::min(1.0f, 5 * (1 - v));
    }
    const float ends = std::min(1.0f, 4 * v) * (s.from > 0 ? std::min(1.0f, 5 * (1 - v)) : 1.0f);
    const float top = 1 - smooth((up / s.column - 0.55f) / 0.45f);
    return ends * top * (0.12f + 0.88f * smooth(ground / GroundSoft)) * smooth(ground / 0.5f + 0.5f);
}

inline float CloseFade(float distance)
{
    const float t = std::clamp((distance - CloseFrom) / CloseOver, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// A convex piece cut off where it is nearer than `nearest` (view space z); `corners` has
// room for one more; returns how many are left.
template <class Corner, class Depth, class Mix>
int CutNear(Corner* corners, int n, float nearest, Depth depth, Mix mix)
{
    Corner out[10];
    int count = 0;
    for (int i = 0; i < n; i++)
    {
        const Corner& a = corners[i];
        const Corner& b = corners[(i + 1) % n];
        const float da = depth(a) - nearest, db = depth(b) - nearest;
        if (da >= 0)
        {
            out[count++] = a;
        }
        if ((da >= 0) != (db >= 0))
        {
            out[count++] = mix(a, b, da / (da - db));
        }
    }
    for (int i = 0; i < count; i++)
    {
        corners[i] = out[i];
    }
    return count;
}
} // namespace Standing
} // namespace Poseidon
