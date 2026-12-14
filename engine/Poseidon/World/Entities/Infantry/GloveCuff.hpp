#pragma once

// A glove's cuff going with the forearm (Yev 12-14): the models have the whole
// glove on the hand's bone, its flared end, 5 cm up the forearm, swung about
// with every bend of the wrist.
//
// Not by the forearm's own weight: the animations turn the hand about the arm
// on its bone alone (130 degrees and more from the forearm on a rifle's
// fore-end), and the glove would be wrung between the two. The cuff lies along
// the forearm but is turned about it as the hand is.

#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <algorithm>
#include <cmath>

namespace Poseidon::GloveCuff
{
using Foundation::Matrix4;
using Foundation::Vector3;

constexpr float Reach = 0.06f; // metres from the wrist's joint, up the arm all cuff, down the hand none

// How much of a point of the hand's is the cuff's, `along` metres out from the
// wrist (less than 0: up the forearm).
inline float Share(float along)
{
    const float x = std::clamp((along + Reach) / (2 * Reach), 0.0f, 1.0f);
    return 1 - x * x * (3 - 2 * x);
}

// `bone` moved and turned so that the point at `from` is at `to`, and what lay
// along `was` from there lies along `is` (unit vectors).
inline Matrix4 Swing(const Matrix4& bone, const Vector3& from, const Vector3& to, const Vector3& was, const Vector3& is)
{
    const Vector3 axis = was.CrossProduct(is);
    const float c = was.DotProduct(is);
    const auto turn = [&](const Vector3& v)
    { return c < -0.999f ? v : v * c + axis.CrossProduct(v) + axis * (axis.DotProduct(v) / (1 + c)); };
    Matrix4 out = bone;
    out.SetDirectionAside(turn(bone.DirectionAside()));
    out.SetDirectionUp(turn(bone.DirectionUp()));
    out.SetDirection(turn(bone.Direction()));
    out.SetPosition(turn(bone.Position() - from) + to);
    return out;
}

// The cuff's bone, the hand and the forearm as they are: `elbow` and `wrist`
// the joints as modelled.
inline Matrix4 Bone(const Matrix4& hand, const Matrix4& forearm, const Vector3& elbow, const Vector3& wrist)
{
    const Vector3 at = hand.FastTransform(wrist), arm = wrist - elbow;
    const Vector3 was = hand.Rotate(arm), is = forearm.Rotate(arm);
    if (was.SquareSize() < 1e-8f || is.SquareSize() < 1e-8f)
    {
        return hand;
    }
    return Swing(hand, at, at, was.Normalized(), is.Normalized());
}
} // namespace Poseidon::GloveCuff
