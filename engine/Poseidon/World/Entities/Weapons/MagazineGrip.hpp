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

// The MP5's cocking handle, its magazine empty (Yev 12-13): before the old one
// comes out the left hand draws the handle back and turns it up into its notch;
// the new one in, it slaps it down out of there and the bolt goes home (the HK
// slap, in BoltCatch's time). Seconds from the reload's start until the hand has
// the handle, has it back, has it up in the notch (shown there from Swap on),
// and is back; the rest of the reload waits until Held.
namespace CockingHandle
{
constexpr float Grab = 0.30f, Pull = 0.34f, Back = 0.52f, Swap = 0.59f, Up = 0.66f, Held = 0.70f, Time = 0.95f;
constexpr float Sound = 0.36f;
// the fingers' hold of it, as Grip's
constexpr float Along = 0.115f, Thick = 0.042f;
// the slap: the hand's lower edge comes down on it from Rise over it, Low past it
constexpr float SlapAlong = 0.105f, SlapThick = 0.030f, Edge = 0.040f, Rise = 0.09f, Low = 0.03f, Out = 0.042f;

struct Place
{
    Vector3 front, rear, back; // the handle forward and in its notch; the way back along the bore
};

// How far back it is (metres), still turned down.
inline float Drawn(const Place& at, float since)
{
    return (at.rear - at.front).DotProduct(at.back) * BoltCatch::Smooth(Pull, Back, since);
}

inline float Weight(float since)
{
    return BoltCatch::Smooth(0, Grab, since) * (1 - BoltCatch::Smooth(Held, Time, since));
}

inline Matrix4 Draw(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Place& at, float since)
{
    const float lift = BoltCatch::Smooth(Back, Up, since), there = Weight(since);
    const Vector3 drawn = at.front + at.back * Drawn(at, since);
    const Vector3 left = up.CrossProduct(at.back);
    const Vector3 to = drawn * (1 - lift) + at.rear * lift + left * (0.16f * there * (1 - there));
    return Grip(hold, wrist, up, to, 0, Along, Thick);
}

inline Matrix4 Slap(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Matrix4& grip, const Place& at,
                    float since)
{
    using namespace BoltCatch;
    const Vector3 left = up.CrossProduct(at.back);
    const float over = Smooth(0, Beside, since), down = Smooth(Beside, BoltCatch::Slap + 0.04f, since);
    const Vector3 to = at.rear + left * Out + up * (Edge + Rise * (1 - down) - Low * down);
    Matrix4 hand = Grip(hold, wrist, up, to, 0, SlapAlong, SlapThick);
    // (out round the magazine and the receiver on its way up)
    hand.SetPosition(grip.Position() * (1 - over) + hand.Position() * over + left * (0.2f * over * (1 - over)));
    return hand;
}
} // namespace CockingHandle

// The bolt racked by its handle after an empty magazine's change (Yev 12-12: the
// Kalashnikovs', SVD's, VSS's, M82's and M14's): seconds from the new magazine's
// being in until the right hand has the handle, begins to pull, has it back, lets
// it go, is off, and has the pistol grip again.
namespace BoltHandle
{
constexpr float Grab = 0.32f, Pull = 0.38f, Back = 0.52f, Release = 0.56f, Time = 0.92f;
constexpr float Sound = 0.40f;   // (the pull's; the bolt goes home in it at the release)
constexpr float Home = 0.04f;    // the bolt forward again, after the release
constexpr float Travel = 0.09f;  // metres it comes back
constexpr float Clear = 0.07f;   // metres the hand is out to the side on its way
constexpr float Until = 0.93f;   // of the gesture: it waits there for him to be done
constexpr float Fist = 0.128f;   // the middle of the hand on the pistol grip, behind the model's origin
constexpr float PastTip = 0.010f; // the hand's middle, to the right of the handle's tip

// How far back the handle is.
inline float Pulled(float since)
{
    return since < Release ? Travel * BoltCatch::Smooth(Pull, Back, since)
                           : Travel * std::clamp(1 - (since - Release) / Home, 0.0f, 1.0f);
}

// The right hand, in the weapon model's frame, from `rest` (as it has the pistol
// grip) to the handle, whose tip is at `tip`: rolled over, palm down, the fingers
// in front of it, back with it, and down to the grip again. `back`: the model's
// way back along the bore. (Right is told from it, not from the model's +z: the
// engine turns some models half round.)
inline Matrix4 Hand(const Matrix4& rest, const Vector3& tip, const Vector3& back, float since)
{
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    const float there = BoltCatch::Smooth(0, Grab, since) * (1 - BoltCatch::Smooth(Release, Time, since));
    const float roll = there * 3.14159265f / 2, c = std::cos(roll), s = std::sin(roll);
    auto turn = [&](const Vector3& v)
    {
        const float x = v.DotProduct(back), y = v.DotProduct(up), z = v.DotProduct(right);
        return back * x + up * (y * c + z * s) + right * (z * c - y * s);
    };
    const Vector3 fist = back * Fist;
    const Vector3 at = tip + right * PastTip + back * (Travel * BoltCatch::Smooth(Pull, Back, since));
    const Vector3 to = fist * (1 - there) + at * there + right * (Clear * 4 * there * (1 - there));
    Matrix4 hand = rest;
    hand.SetDirectionAside(turn(rest.DirectionAside()));
    hand.SetDirectionUp(turn(rest.DirectionUp()));
    hand.SetDirection(turn(rest.Direction()));
    hand.SetPosition(turn(rest.Position() - fist) + to);
    return hand;
}
} // namespace BoltHandle
} // namespace Poseidon::MagazineGripping
