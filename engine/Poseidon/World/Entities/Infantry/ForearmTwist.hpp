#pragma once

// The forearm turned along its length with the hand (12-26). The animations turn the
// hand about the arm on its own bone, 133 degrees from the forearm on a rifle's
// fore-end; the sleeve stayed as it was, and where it met a bare hand the wrist looked
// wrung. A real forearm turns along its length: its points here are turned about its
// line, none at the elbow, Part of the hand's turn at the wrist.

#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::ForearmTwist
{
using Foundation::Vector3;

// Of the hand's turn, this much at the wrist (more and the sleeve twists like a rope), for a
// hand in a glove whose cuff is over the sleeve; a bare hand or a fist more, nearly all, as a
// real forearm does (12-26: the Russians' bare wrists, with half, still looked wrung).
constexpr float Part = 0.5f, BarePart = 0.85f;
// Turns past these (radians) fade out: at half round the way it turns is a toss-up.
constexpr float FadeFrom = 2.6f, FadeTo = 3.05f;

// How far a point `at` (as modelled) is the forearm's to turn: none at the elbow, all at
// the wrist, eased; `weight` the forearm's weight on it.
inline float Share(const Vector3& at, const Vector3& elbow, const Vector3& wrist, float weight)
{
    const Vector3 arm = wrist - elbow;
    const float length = arm.SquareSize();
    if (length < 1e-8f || weight <= 0)
    {
        return 0;
    }
    const float x = std::clamp((at - elbow).DotProduct(arm) / length, 0.0f, 1.0f);
    return x * x * (3 - 2 * x) * std::min(weight, 1.0f);
}

// The hand's turn about the forearm's line (radians), from where each bone puts a line
// `across` the arm (as modelled): `axis` the forearm's line as it is now, `forearm` and
// `hand` `across` turned by each bone.
inline float Turn(const Vector3& axis, const Vector3& forearm, const Vector3& hand)
{
    const Vector3 f = forearm - axis * axis.DotProduct(forearm), h = hand - axis * axis.DotProduct(hand);
    if (f.SquareSize() < 1e-10f || h.SquareSize() < 1e-10f)
    {
        return 0;
    }
    return std::atan2(f.CrossProduct(h).DotProduct(axis), f.DotProduct(h));
}

// What of a turn the forearm takes at the wrist.
inline float AtWrist(float turn, float part = Part)
{
    const float a = std::fabs(turn);
    const float x = std::clamp((a - FadeFrom) / (FadeTo - FadeFrom), 0.0f, 1.0f);
    return turn * part * (1 - x * x * (3 - 2 * x));
}

// `v` turned by `angle` about the unit `axis`.
inline Vector3 Rotate(const Vector3& v, const Vector3& axis, float angle)
{
    const float c = std::cos(angle), s = std::sin(angle);
    return v * c + axis.CrossProduct(v) * s + axis * (axis.DotProduct(v) * (1 - c));
}

// A line across the arm (any not along it).
inline Vector3 Across(const Vector3& arm)
{
    const Vector3 a = std::fabs(arm.Y()) < 0.9f * arm.Size() ? Vector3(0, 1, 0) : Vector3(0, 0, 1);
    return a - arm * (arm.DotProduct(a) / std::max(arm.SquareSize(), 1e-12f));
}
} // namespace Poseidon::ForearmTwist
