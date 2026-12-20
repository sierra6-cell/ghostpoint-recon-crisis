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
};

namespace Standing
{
constexpr int Across = 4, Up = 14; // the pieces it is drawn in
constexpr float CloseFrom = 0.8f, CloseOver = 5.0f; // m: thinning away as the camera comes into it

// where its middle line is `up` m over the foot
inline Vector3 Middle(const StandingSheet& s, float up)
{
    const float bend = 0.35f + 0.65f * std::min(std::max(up, 0.0f) / std::max(s.reach, 0.1f), 1.0f);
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
    const float flat = Vector3(eye.X() - middle.X(), 0, eye.Z() - middle.Z()).Size();
    const float above = std::atan2(eye.Y() - middle.Y(), std::max(flat, 0.01f));
    const float over = std::clamp(above - 0.6f, 0.0f, 0.9f);
    return {Vector3(-to.Z(), 0, to.X()), to * -std::tan(over)}; // (its width from the left as the camera sees it)
}

// a point of it: u 0..1 across, v 0..1 from its top down, as its picture
inline Vector3 Point(const StandingSheet& s, const Facing& f, float u, float v)
{
    const float up = s.from + s.tall * (1 - v);
    return Middle(s, up) + f.back * up + f.side * ((u - 0.5f) * s.wide);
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
