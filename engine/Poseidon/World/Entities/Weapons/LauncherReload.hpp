#pragma once

// A grenade launcher under a rifle loaded by hand (the owner 12-13, the M203): the
// left hand takes its barrel and pushes it forward, the spent case, held at the
// breech, drops out as the barrel clears it,
// the hand goes to the vest (as the reload's animation has it) and puts a new
// round into the breech, pulls the barrel shut and goes back to it.
//
// Places are on the gun's bone, as in MagazineGrip.hpp; times are shares of the
// reload's animation.

#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>

namespace Poseidon::LauncherReload
{
using Foundation::Matrix4;
using Foundation::Vector3;

// metres the barrel slides: a round (6.5 cm) and the fingers get in behind it
// (23 cm was far too much: the owner 12-13)
constexpr float Travel = 0.15f;
constexpr float Clear = 0.05f;  // metres it has slid as it is clear of the spent case, which falls
// (or a barrel that swings out to the side to load, the AG36's, 12-24: its breech that far to
// the left at its widest, about a pivot near its muzzle; `slid` its share of Travel)
constexpr float SwingAngle = 0.55f; // radians (about 30 degrees)

// The hand on the barrel, the barrel open, the hand on the animation's way to
// the vest, from it again, behind the breech with the round, the round in, the
// hand on the barrel again, the barrel shut, the hand back where it was.
// (The vest: from MagReload's `away` to its `out`.)
struct Times
{
    float grip, open, free, out, behind, in, again, shut, done;
};
constexpr Times Of[3] = {{0.10f, 0.23f, 0.33f, 0.45f, 0.54f, 0.61f, 0.69f, 0.80f, 0.92f},
                         {0.10f, 0.23f, 0.32f, 0.42f, 0.52f, 0.60f, 0.68f, 0.79f, 0.92f},
                         {0.07f, 0.16f, 0.22f, 0.29f, 0.41f, 0.485f, 0.57f, 0.68f, 0.82f}};

// The hand under the barrel: what of it is there, from the wrist along the
// fingers and out of the palm; and its hold of a round, as Grip's.
constexpr float HoldAlong = 0.085f, HoldThick = 0.035f;
constexpr float RoundAlong = 0.115f, RoundThick = 0.030f, RoundHalf = 0.020f;
constexpr float Behind = 0.10f;  // metres behind the open breech the round comes to
constexpr float Lowered = 0.02f; // the weapon lowered for it, and drawn back at most
constexpr float MostBack = 0.16f;
constexpr float Reached = 0.98f; // of the arm's length, at its farthest

// The launcher on the gun's bone: where its barrel is held, its round's middle
// (the barrel shut), the way back along the bore and the gun's upright.
struct Place
{
    Vector3 barrel, round, back, up;
    // a barrel that swings (`swing` radians at its widest, 0: one that slides) about an
    // upright through `pivot`
    Vector3 pivot = Vector3(0, 0, 0);
    float swing = 0;
};

// A point of the barrel (as it is shut) with the barrel `slid` open: moved forward, or turned
// to the left about the pivot (the breech is behind it: towards up x back).
inline Vector3 Opened(const Place& at, const Vector3& p, float slid)
{
    if (at.swing == 0)
    {
        return p - at.back * slid;
    }
    const float a = at.swing * std::clamp(slid / Travel, 0.0f, 1.0f), c = std::cos(a), s = std::sin(a);
    const Vector3 v = p - at.pivot;
    return at.pivot + v * c + at.up.CrossProduct(v) * s + at.up * (at.up.DotProduct(v) * (1 - c));
}
// The way back along its bore, open so.
inline Vector3 OpenedBack(const Place& at, float slid)
{
    return (Opened(at, at.pivot + at.back, slid) - Opened(at, at.pivot, slid)).Normalized();
}

// How far forward the barrel is (metres).
inline float Slid(const Times& at, float t)
{
    using MagazineGripping::BoltCatch::Smooth;
    return Travel * Smooth(at.grip + 0.01f, at.open, t) * (1 - Smooth(at.again + 0.01f, at.shut, t));
}

// Whether the spent case has fallen out, the barrel sliding off it (the
// extractor holds it at the breech until then).
inline bool CaseOut(const Times& at, float t)
{
    return t >= at.open || Slid(at, t) >= Clear;
}

// The left arm: the hand as it holds the front of the rifle (`rest`) and as it
// puts a magazine in (`hold`), and the wrist in the hand's own frame.
struct Arm
{
    Matrix4 rest, hold;
    Vector3 wrist;
};

// The hand under the barrel, `slid` metres forward: turned as it holds the rifle.
// (which way the fingers point: from the wrist, as Grip tells it)
inline Matrix4 OnBarrel(const Arm& arm, const Place& at, float slid)
{
    Matrix4 hand = arm.rest;
    const Vector3 fingers = hand.DirectionAside() * (arm.wrist.X() < 0 ? -1.0f : 1.0f), palm = -hand.DirectionUp();
    hand.SetPosition(Opened(at, at.barrel, slid) - fingers * HoldAlong - palm * HoldThick - hand.Rotate(arm.wrist));
    return hand;
}

// The hand with the round, `behind` metres behind its place in the open barrel.
inline Matrix4 OnRound(const Arm& arm, const Place& at, float behind)
{
    return MagazineGripping::Grip(arm.hold, arm.wrist, at.up,
                                  Opened(at, at.round, Travel) + OpenedBack(at, Travel) * behind, RoundHalf,
                                  RoundAlong, RoundThick);
}

// Between two hands, the wrist on the line between its two places, `out` metres
// off it half way (a way round the weapon).
inline Matrix4 Between(const Matrix4& a, const Matrix4& b, const Vector3& wrist, float share, const Vector3& out)
{
    const Vector3 to = a.FastTransform(wrist) * (1 - share) + b.FastTransform(wrist) * share +
                       out * (4 * share * (1 - share));
    const Vector3 up = a.DirectionUp() * (1 - share) + b.DirectionUp() * share;
    const Vector3 dir = a.Direction() * (1 - share) + b.Direction() * share;
    Matrix4 hand = a;
    hand.SetUpAndDirection(up.Normalized(), dir.Normalized());
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(to - hand.Rotate(wrist));
    return hand;
}

// The left hand at `t`, over the animation's (`animated`, on the gun's bone too).
inline Matrix4 Hand(const Arm& arm, const Place& at, const Times& when, const Matrix4& animated, float t)
{
    using MagazineGripping::BoltCatch::Smooth;
    const Vector3 left = at.up.CrossProduct(at.back);
    auto way = [&](const Matrix4& a, const Matrix4& b, float from, float to, float out)
    { return Between(a, b, arm.wrist, Smooth(from, to, t), left * out); };
    if (t < when.grip)
    {
        return way(animated, OnBarrel(arm, at, 0), 0, when.grip, 0.02f);
    }
    if (t < when.open)
    {
        return OnBarrel(arm, at, Slid(when, t));
    }
    if (t < when.free)
    {
        return way(OnBarrel(arm, at, Travel), animated, when.open, when.free, 0.05f);
    }
    if (t < when.out)
    {
        return animated;
    }
    if (t < when.behind)
    {
        return way(animated, OnRound(arm, at, Behind), when.out, when.behind, 0.08f);
    }
    if (t < when.in)
    {
        return way(OnRound(arm, at, Behind), OnRound(arm, at, 0), when.behind, when.in, 0);
    }
    if (t < when.again)
    {
        return way(OnRound(arm, at, 0), OnBarrel(arm, at, Travel), when.in, when.again, 0.06f);
    }
    if (t < when.shut)
    {
        return OnBarrel(arm, at, Slid(when, t));
    }
    return way(OnBarrel(arm, at, 0), animated, when.shut, when.done, 0.02f);
}

// Or one loaded from its muzzle (the GP-25, the owner 12-26): the round from the vest to just
// ahead of the muzzle (`at.round` its middle there, `at.back` the bore), pushed in, and the hand
// back. A VOG-25 goes all the way in: this far behind the muzzle at the last.
constexpr float MuzzleAhead = 0.06f, MuzzleIn = 0.025f;
inline Matrix4 OnMuzzle(const Arm& arm, const Place& at, float behind)
{
    return MagazineGripping::Grip(arm.hold, arm.wrist, at.up, at.round + at.back * behind, RoundHalf, RoundAlong,
                                  RoundThick);
}
inline Matrix4 MuzzleHand(const Arm& arm, const Place& at, const Times& when, const Matrix4& animated, float t)
{
    using MagazineGripping::BoltCatch::Smooth;
    const Vector3 left = at.up.CrossProduct(at.back);
    auto way = [&](const Matrix4& a, const Matrix4& b, float from, float to, float out)
    { return Between(a, b, arm.wrist, Smooth(from, to, t), left * out); };
    if (t < when.out)
    {
        return animated;
    }
    if (t < when.behind)
    {
        return way(animated, OnMuzzle(arm, at, -MuzzleAhead), when.out, when.behind, 0.08f);
    }
    if (t < when.in)
    {
        return way(OnMuzzle(arm, at, -MuzzleAhead), OnMuzzle(arm, at, MuzzleIn), when.behind, when.in, 0);
    }
    return way(OnMuzzle(arm, at, MuzzleIn), animated, when.in, when.again, 0.06f);
}

// The weapon drawn back and lowered for it as far as the arm needs to have the round at the
// muzzle (12-26: out of reach, the hand stopped at the launcher's rear).
inline Vector3 MuzzleDrawn(const Arm& arm, const Place& at, const Times& when, const Vector3& shoulder, float reach,
                           float t)
{
    using MagazineGripping::BoltCatch::Smooth;
    const Vector3 from = shoulder - OnMuzzle(arm, at, -MuzzleAhead).FastTransform(arm.wrist);
    const float along = from.DotProduct(at.back), over = from.DotProduct(at.up) + Lowered;
    const float side = from.DotProduct(at.up.CrossProduct(at.back));
    const float left = Reached * Reached * reach * reach - over * over - side * side;
    const float back = std::clamp(along - std::sqrt(std::max(left, 0.0f)), 0.0f, 2 * MostBack);
    const float share = Smooth(when.free, when.behind, t) * (1 - Smooth(when.in + 0.03f, when.again + 0.05f, t));
    return (at.back * back - at.up * Lowered) * share;
}

// How the weapon is moved for it: lowered, and drawn back as far as the arm
// (`reach` long, its shoulder at `shoulder`) needs to have the barrel all the
// way forward, the stock under his right arm.
inline Vector3 Drawn(const Arm& arm, const Place& at, const Times& when, const Vector3& shoulder, float reach, float t)
{
    using MagazineGripping::BoltCatch::Smooth;
    const Vector3 from = shoulder - OnBarrel(arm, at, Travel).FastTransform(arm.wrist);
    const float along = from.DotProduct(at.back), over = from.DotProduct(at.up) + Lowered;
    const float side = from.DotProduct(at.up.CrossProduct(at.back));
    const float left = Reached * Reached * reach * reach - over * over - side * side;
    const float back = std::clamp(along - std::sqrt(std::max(left, 0.0f)), 0.0f, MostBack);
    const float share = Smooth(0, when.open - 0.02f, t) * (1 - Smooth(when.again + 0.03f, when.done, t));
    return (at.back * back - at.up * Lowered) * share;
}
} // namespace Poseidon::LauncherReload
