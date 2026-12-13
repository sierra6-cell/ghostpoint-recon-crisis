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
// (`along`, `thick`: what of the hand is at `magazine`, from the wrist out along
// the fingers and down out of the palm: where they close on a magazine)
inline Matrix4 Grip(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Vector3& magazine, float half,
                    float along = 0.135f, float thick = 0.042f)
{
    constexpr float Turned = -25 * 3.14159265f / 180;
    DoubleMagazine::Move turn;
    turn.turns = true;
    turn.axis = up.Normalized();
    turn.angle = Turned;
    Matrix4 hand = hold;
    hand.SetPosition(Vector3(0, 0, 0));
    hand = turn.At(1) * hand;
    const Vector3 fingers = hand.DirectionAside() * (wrist.X() < 0 ? -1.0f : 1.0f), palm = -hand.DirectionUp();
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(magazine - fingers * along - palm * (thick + half) - hand.Rotate(wrist));
    return hand;
}

// The bolt let go with the bolt catch after an empty magazine's change (Yev
// 12-12): seconds from the new magazine's being in until his hand is beside the
// catch, has struck it, and goes back to the rifle.
namespace BoltCatch
{
constexpr float Beside = 0.30f, Slap = 0.39f, Time = 0.52f;
constexpr float Clear = 0.045f; // metres off the receiver on his way to it
// the knuckles of the half closed hand strike it
constexpr float KnucklesAlong = 0.125f, KnucklesThick = 0.055f;

inline float Smooth(float from, float to, float t)
{
    const float x = std::clamp((t - from) / (to - from), 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}

// The hand `since` seconds from the magazine (as `grip` has it) on to the catch
// at `at`: up beside it clear of the receiver, then in.
inline Matrix4 Hand(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Matrix4& grip, const Vector3& at,
                    float since)
{
    const Matrix4 strike = Grip(hold, wrist, up, at, 0, KnucklesAlong, KnucklesThick);
    const float over = Smooth(0, Beside, since);
    // (the back of the hand is away from the gun)
    const float off = Clear * Smooth(0, Beside * 0.4f, since) * (1 - Smooth(Beside, Slap, since));
    Matrix4 hand = strike; // (turned alike)
    hand.SetPosition(grip.Position() * (1 - over) + strike.Position() * over + strike.DirectionUp() * off);
    return hand;
}
} // namespace BoltCatch
} // namespace Poseidon::MagazineGripping
