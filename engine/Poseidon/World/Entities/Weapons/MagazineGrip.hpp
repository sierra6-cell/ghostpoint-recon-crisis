#pragma once

// Where the left hand goes to hold a magazine, worked out from the arm and the
// magazine alone.

#include <Poseidon/World/Entities/Weapons/DoubleMagazine.hpp>

namespace Poseidon::MagazineGripping
{
using Foundation::Matrix4;
using Foundation::Vector3;

// The hand (turned as `hold`, its wrist at `wrist`, as in the reload) on a
// magazine whose middle is at `magazine` and whose side is `half` from there;
// `up` the gun's upright.
//
// In the reload the fingers come in 30 degrees across the gun; turned back about
// its upright they lie along the magazine, closing at its front edge, the palm
// (under the hand with the arm out to the side, as the model is made) to its
// side.
//
// Which way the fingers point is taken from the wrist, out along the arm from
// the body's middle, never from the model's +x: the engine turns animations half
// round as it loads them, and +x is then back up the arm. (The hand was put as
// far ahead of the magazine as it should have been behind: Yev, 12-12.)
inline Matrix4 Grip(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Vector3& magazine, float half)
{
    constexpr float Turned = -25 * 3.14159265f / 180, FingersAlong = 0.135f, PalmThick = 0.042f;
    DoubleMagazine::Move turn;
    turn.turns = true;
    turn.axis = up.Normalized();
    turn.angle = Turned;
    Matrix4 hand = hold;
    hand.SetPosition(Vector3(0, 0, 0));
    hand = turn.At(1) * hand;
    const Vector3 fingers = hand.DirectionAside() * (wrist.X() < 0 ? -1.0f : 1.0f), palm = -hand.DirectionUp();
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(magazine - fingers * FingersAlong - palm * (PalmThick + half) - hand.Rotate(wrist));
    return hand;
}
} // namespace Poseidon::MagazineGripping
